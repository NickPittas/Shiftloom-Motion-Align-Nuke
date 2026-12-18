// Reuse the Frame Repair adapter's world conversions, layer leases and runtime
// lookup.
#include "framerepair/Retime.h"
#include <iomanip>
#include <locale>
#include <mutex>
#include <sstream>
namespace {
constexpr char retimeName[] = "Shiftloom RIFE Retimer";  // match name: kept so saved projects load
constexpr char retimeDisplayName[] = "Shiftloom Retimer";
struct RetimeData {
  double t;
  double at = 0; // Source frame being interpolated, for the status file
  fr::Model model;
  std::string info; // mode/a/b/t and checkout rects, for the failure log
  bool empty = false; // pre-render declared an empty result: render writes nothing
};
// One line per failed checkout, appended (UTC timestamped) to
// %LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-ae.log. Never throws.
void retimeLog(const std::string &msg) {
  try {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char stamp[40];
    std::snprintf(stamp, sizeof stamp, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ ",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                  st.wSecond, st.wMilliseconds);
    static std::mutex logMutex;
    const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
    if (local && *local) {
      const auto file = std::filesystem::path(std::wstring(local)) /
                        "ShiftloomPlugins" / "logs" / "retimer-ae.log";
      std::lock_guard<std::mutex> lock(logMutex);
      std::error_code ec;
      std::filesystem::create_directories(file.parent_path(), ec);
      std::ofstream out(file, std::ios::app | std::ios::binary);
      if (out)
        out << stamp << "[Shiftloom Retimer] " << msg << "\n";
    }
  } catch (...) {
  }
}
// One line, overwritten, in %LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-status.txt: "busy <engine> <frame>" while any render
// computes an interpolated frame, "idle" otherwise (the dock shows it as a progress line). Never throws; the mutex is held only
// for the file write, never across a host callback or the worker call.
std::mutex retimeStatusMutex;
int retimeStatusActive = 0;
void retimeStatusWrite(const std::string &line) {
  try {
    const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
    if (!local || !*local)
      return;
    const auto file = std::filesystem::path(std::wstring(local)) /
                      "ShiftloomPlugins" / "logs" / "retimer-status.txt";
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::trunc | std::ios::binary);
    if (out)
      out << line << "\n";
  } catch (...) {
  }
}
struct RetimeBusy {
  RetimeBusy(const char *engine, double frame) {
    try {
      char text[96];
      std::snprintf(text, sizeof text, "busy %s %.2f", engine, frame);
      std::lock_guard<std::mutex> lock(retimeStatusMutex);
      ++retimeStatusActive;
      retimeStatusWrite(text);
    } catch (...) {
    }
  }
  ~RetimeBusy() {
    try {
      std::lock_guard<std::mutex> lock(retimeStatusMutex);
      if (retimeStatusActive > 0 && --retimeStatusActive == 0)
        retimeStatusWrite("idle");
    } catch (...) {
    }
  }
  RetimeBusy(const RetimeBusy &) = delete;
  RetimeBusy &operator=(const RetimeBusy &) = delete;
};
std::string rectText(const PF_LRect &r) {
  return "(" + std::to_string(r.left) + "," + std::to_string(r.top) + "," +
         std::to_string(r.right) + "," + std::to_string(r.bottom) + ")";
}
PF_Err retimeParams(PF_InData *in, PF_OutData *out) {
  PF_ParamDef mode{};
  mode.param_type = PF_Param_POPUP;
  mode.uu.id = 1;
  std::snprintf(mode.PF_DEF_NAME, sizeof mode.PF_DEF_NAME, "Mode");
  mode.u.pd.num_choices = 4;
  mode.u.pd.dephault = mode.u.pd.value = 1;
  mode.u.pd.u.namesptr = "Speed|Source frame|Repair|FPS";
  mode.flags = PF_ParamFlag_CANNOT_TIME_VARY | PF_ParamFlag_SUPERVISE;
  addParamOrThrow(in, mode);
  auto slider = [&](int id, const char *label, double v, double lo, double hi) {
    PF_ParamDef d{};
    d.param_type = PF_Param_FLOAT_SLIDER;
    d.uu.id = id;
    std::snprintf(d.PF_DEF_NAME, sizeof d.PF_DEF_NAME, "%s", label);
    auto &f = d.u.fs_d;
    f.valid_min = -1000000;
    f.valid_max = 1000000;
    f.slider_min = lo;
    f.slider_max = hi;
    f.value = f.dephault = v;
    f.precision = 3;
    addParamOrThrow(in, d);
  };
  slider(2, "Speed (%)", 100, -400, 400);
  slider(3, "Source frame", 0, 0, 500);
  slider(4, "Source fps (0 = comp)", 0, 0, 120);
  slider(5, "Good frame before", 0, 0, 500);
  slider(6, "Good frame after", 0, 0, 500);
  slider(7, "Interpolation % (-1 Auto)", -1, -1, 100);
  PF_ParamDef model{};
  model.param_type = PF_Param_POPUP;
  model.uu.id = 8;
  std::snprintf(model.PF_DEF_NAME, sizeof model.PF_DEF_NAME, "Interpolator");
  model.u.pd.num_choices = 3;
  model.u.pd.dephault = model.u.pd.value = 1;
  model.u.pd.u.namesptr = "RIFE|GIMM-VFI|BiM-VFI";
  model.flags = PF_ParamFlag_CANNOT_TIME_VARY;
  addParamOrThrow(in, model);
  // FPS (id 9) and Applied FPS (id 10, hidden: the FPS the layer's length currently stands for, 0 = FPS mode not in use).
  auto fpsSlider = [&](int id, const char *label, double hi, bool hidden) {
    PF_ParamDef d{};
    d.param_type = PF_Param_FLOAT_SLIDER;
    d.uu.id = id;
    std::snprintf(d.PF_DEF_NAME, sizeof d.PF_DEF_NAME, "%s", label);
    auto &f = d.u.fs_d;
    f.valid_min = 0;
    f.valid_max = 1000;
    f.slider_min = 0;
    f.slider_max = hi;
    f.value = f.dephault = 0;
    f.precision = 3;
    d.flags = PF_ParamFlag_CANNOT_TIME_VARY;
    if (hidden) d.ui_flags = PF_PUI_INVISIBLE;
    else d.flags |= PF_ParamFlag_SUPERVISE;
    addParamOrThrow(in, d);
  };
  fpsSlider(9, "FPS", 240, false);
  fpsSlider(10, "Applied FPS", 240, true);
  out->num_params = 11;
  return PF_Err_NONE;
}
PF_Err retimePre(PF_InData *in, PF_PreRenderExtra *x) {
  auto get = [&](int id) {
    PF_ParamDef d{};
    ck(PF_CHECKOUT_PARAM(in, id, in->current_time, in->time_step,
                         in->time_scale, &d),
       "Retime parameter");
    double v = id == 1 || id == 8 ? double(d.u.pd.value) : double(d.u.fs_d.value);
    ck(PF_CHECKIN_PARAM(in, &d), "Retime check-in");
    return v;
  };
  const int mode = int(get(1));
  double fps = get(4);
  if (!fps && in->time_step)
    fps = double(in->time_scale) / std::abs(double(in->time_step));
  if (!(fps > 0 && fps <= 1000 && in->time_scale))
    refuse("Check Source fps.");
  const double now = double(in->current_time) * fps / in->time_scale;
  double at = mode == 1 ? now * get(2) / 100 : mode == 2 ? get(3) : now;
  if (mode == 4) {
    const double f = get(9); // FPS: the clip plays as if shot at f; 0 = its own rate
    at = f > 0 ? now * fps / f : now;
  }
  // Source frame and FPS: the line between two keys lands a hair off a whole frame. Such a frame stays the untouched original.
  if (std::abs(at - std::round(at)) < (mode == 2 || mode == 4 ? 1e-3 : 1e-7))
    at = std::round(at);
  double a = std::floor(at), b = std::ceil(at);
  if (mode == 3) {
    double left = get(5), right = get(6);
    a = b = std::floor(at);
    if (a > left && a < right) {
      at = a;
      a = left;
      b = right;
      const double percent = get(7);
      if (percent >= 100) a = at = b;
      else if (percent >= 0) at = a + (b - a) * (percent / 100);
    }
  }
  auto data = std::make_unique<RetimeData>();
  const int choice = int(get(8));
  data->model = choice == 2   ? fr::Model::Gimm
                : choice == 3 ? fr::Model::Bim
                              : fr::Model::Rife;
  data->t = b > a ? (at - a) / (b - a) : 0;
  data->at = at;
  data->info = "mode=" + std::to_string(mode) + " at=" + std::to_string(at) +
               " a=" + std::to_string(a) + " b=" + std::to_string(b) +
               " t=" + std::to_string(data->t) +
               " fps=" + std::to_string(fps);
  auto intersect = [](PF_LRect a, PF_LRect b) {
    PF_LRect r{std::max(a.left, b.left), std::max(a.top, b.top),
               std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
    return r.right > r.left && r.bottom > r.top ? r : PF_LRect{};
  };
  PF_LRect available{}, maximum{};
  for (int k = 0; k < (data->t > 0 ? 2 : 1); k++) {
    double frame = k ? b : a;
    if (!(frame >= -1000000 && frame <= 1000000))
      refuse("Invalid source time");
    Q rate{};
    if (!exactRate(fps, rate))
      rate = qMake(std::llround(fps * 1000000), 1000000);
    auto fd = qDiv(Q{1, 1}, rate);
    const auto time = makeCoTime(qMul(Q{std::int64_t(frame), 1}, fd), fd);
    // The host's own requested rectangle: a request for the whole layer when AE asked for less (or for a cropped layer) is
    // answered with a host error.
    PF_RenderRequest req = x->input->output_request;
    req.preserve_rgb_of_zero_alpha = TRUE;
    PF_CheckoutResult r{};
    auto e = x->cb->checkout_layer(in->effect_ref, 0, k + 1, &req, time.time,
                                   time.step, time.scale, &r);
    data->info += " | layer" + std::to_string(k + 1) +
                  " frame=" + std::to_string(frame) +
                  " time=" + std::to_string(time.time) + "/" +
                  std::to_string(time.scale) + " step=" +
                  std::to_string(time.step) + " req=" + rectText(req.rect) +
                  " result=" + rectText(r.result_rect) +
                  " max=" + rectText(r.max_result_rect);
    if (e) {
      if (e != PF_Interrupt_CANCEL)
        retimeLog("pre-render checkout_layer failed: param id " +
                std::to_string(k + 1) + " host error " +
                std::to_string(int(e)) + " | " + data->info);
      return e;
    }
    if (r.result_rect.right <= r.result_rect.left ||
        r.result_rect.bottom <= r.result_rect.top) {
      // Nothing to render at this time: an empty result, not an error.
      retimeLog("pre-render empty result_rect: param id " +
                std::to_string(k + 1) + " | " + data->info);
      x->output->result_rect = PF_LRect{};
      x->output->max_result_rect = r.max_result_rect;
      x->output->solid = FALSE;
      data->empty = true;
      x->output->pre_render_data = data.release();
      x->output->delete_pre_render_data_func = [](void *p) {
        delete static_cast<RetimeData *>(p);
      };
      return PF_Err_NONE;
    }
    // AE returns the actual downsampled layer bounds, including any crop.
    available = k ? intersect(available, r.result_rect) : r.result_rect;
    maximum = k ? intersect(maximum, r.max_result_rect) : r.max_result_rect;
  }
  x->output->result_rect = intersect(available, x->input->output_request.rect);
  x->output->max_result_rect = maximum;
  x->output->solid = FALSE;
  if (x->output->result_rect.right <= x->output->result_rect.left ||
      x->output->result_rect.bottom <= x->output->result_rect.top)
    data->empty = true;
  x->output->pre_render_data = data.release();
  x->output->delete_pre_render_data_func = [](void *p) {
    delete static_cast<RetimeData *>(p);
  };
  return PF_Err_NONE;
}
PF_Err retimeRender(PF_InData *in, PF_SmartRenderExtra *x) {
  auto *data = static_cast<RetimeData *>(x->input->pre_render_data);
  if (data && data->empty)
    return PF_Err_NONE; // pre-render declared an empty result
  SuiteRef<PF_WorldSuite2> ws(in->pica_basicP, kPFWorldSuite,
                              kPFWorldSuiteVersion2);
  if (!data || !ws)
    refuse("Missing RIFE render context");
  LayerPix a(in, x->cb, 1), b(in, x->cb, 2);
  // Host errors go back to After Effects unchanged (no message, no blank
  // frame), so AE can retry the render itself.
  auto grab = [&](LayerPix &p) {
    const PF_Err ce = x->cb->checkout_layer_pixels(in->effect_ref, p.id, &p.w);
    p.held = ce == PF_Err_NONE;
    if (ce && ce != PF_Interrupt_CANCEL)
      retimeLog("render checkout_layer_pixels failed: param id " +
                std::to_string(p.id) + " host error " +
                std::to_string(int(ce)) + " | " + data->info);
    return ce;
  };
  if (const PF_Err ce = grab(a))
    return ce;
  auto image = worldToImage(*a.w, worldFormat(ws.get(), a.w));
  if (data->t > 0) {
    if (const PF_Err ce = grab(b))
      return ce;
    if (!b.w || b.w->origin_x != a.w->origin_x ||
        b.w->origin_y != a.w->origin_y)
      refuse("RIFE input origins differ.");
    RetimeBusy busy(data->model == fr::Model::Gimm  ? "GIMM-VFI"
                    : data->model == fr::Model::Bim ? "BiM-VFI"
                                                    : "RIFE",
                    data->at);
    image = fr::RifeSession::retimePreview(std::move(image),
                       worldToImage(*b.w, worldFormat(ws.get(), b.w)), data->t,
                       rifeWorkerPath(),
                       [in] { return PF_ABORT(in) != PF_Err_NONE; }, data->model);
  }
  PF_EffectWorld *dst = nullptr;
  ck(x->cb->checkout_output(in->effect_ref, &dst), "RIFE output");
  if (!dst)
    refuse("Missing RIFE output");
  const auto format = worldFormat(ws.get(), dst);
  const auto dx = std::int64_t(dst->origin_x) - a.w->origin_x;
  const auto dy = std::int64_t(dst->origin_y) - a.w->origin_y;
  const auto left = std::max<std::int64_t>(0, -dx);
  const auto top = std::max<std::int64_t>(0, -dy);
  const auto right = std::min<std::int64_t>(dst->width, image.width - dx);
  const auto bottom = std::min<std::int64_t>(dst->height, image.height - dy);
  // A checkout can include transparent padding outside the donor buffer.
  // Clear only actual pixels, never AE's row alignment bytes.
  const auto bytes = format.depth / 2;
  auto *base = reinterpret_cast<char *>(dst->data);
  if (left || top || right < dst->width || bottom < dst->height) {
    for (A_long y = 0; y < dst->height; ++y)
      std::memset(base + std::ptrdiff_t(y) * dst->rowbytes, 0, std::size_t(dst->width) * bytes);
  }
  if (right > left && bottom > top) {
    PF_EffectWorld region = *dst;
    region.data = reinterpret_cast<decltype(dst->data)>(base + top * dst->rowbytes + left * bytes);
    region.width = static_cast<A_long>(right - left);
    region.height = static_cast<A_long>(bottom - top);
    writeImage(&region, format, image, static_cast<std::uint32_t>(dx + left),
               static_cast<std::uint32_t>(dy + top));
  }
  return PF_Err_NONE;
}
// FPS mode, edited in Effect Controls (Mode or FPS): changes the layer's length through a script and writes the effect's own
// values. The JS twin of conformFPS lives in after_effects/cep/host/bridge.jsx; keep both word for word.
PF_Err retimeUserChanged(PF_InData *in, PF_OutData *out, PF_ParamDef *params[],
                         void *extra) {
  auto *x = static_cast<PF_UserChangedParamExtra *>(extra);
  if (!x)
    return PF_Err_BAD_CALLBACK_PARAM;
  const int id = x->param_index;
  const int mode = int(params[1]->u.pd.value);
  const double used = params[10]->u.fs_d.value;
  double F = params[9]->u.fs_d.value;
  const bool enter = id == 9 || (id == 1 && mode == 4);
  if (!enter && !(id == 1 && used > 0))
    return PF_Err_NONE;
  if (enter && mode == 4 && used > 0 && F > 0 && std::abs(used - F) < 1e-9)
    return PF_Err_NONE;
  if (!enter)
    F = 0; // leaving FPS mode: the clip gets its own length back
  try {
    Suites s(in->pica_basicP);
    SuiteRef<AEGP_MemorySuite1> memory(in->pica_basicP, kAEGPMemorySuite,
                                       kAEGPMemorySuiteVersion1);
    if (!s.pfi || !s.layer || !s.util || !memory)
      refuse("Missing AE scripting services");
    AEGP_LayerH layer = nullptr;
    ck(s.pfi->AEGP_GetEffectLayer(in->effect_ref, &layer), "AEGP_GetEffectLayer");
    AEGP_LayerIDVal lid = 0;
    ck(s.layer->AEGP_GetLayerID(layer, &lid), "AEGP_GetLayerID");
    std::ostringstream js;
    js.imbue(std::locale::classic());
    js << std::setprecision(17) << "(function(){var l=app.project.layerByID(" << lid << "),used=" << used
       << ",F=" << F << R"JS(;
if(!l)return "E:Layer not found.";
function conformFPS(l,used,F){
    var c=l.containingComp,fd=c.frameDuration,src=l.source;
    if(!src||!src.hasVideo||!(src.frameDuration>0)||(src.mainSource&&src.mainSource.isStill))throw Error("FPS needs a video clip.");
    if(l.stretch!==100)throw Error("Set the layer's Stretch to 100% first.");
    if(l.timeRemapEnabled&&!(used>0))throw Error("Turn Time Remapping off first.");
    var n=1/src.frameDuration,k0=used>0?used/n:1,k1=F>0?F/n:1;
    var from=l.inPoint,a=(from-l.startTime)/k0,len=(l.outPoint-from)/k0,on=Math.abs(k1-1)>1e-9;
    // On only so that AE lets the layer run past the end of its footage; AE's two default keys keep every frame at its own time.
    if(l.timeRemapEnabled!==on)l.timeRemapEnabled=on;
    l.startTime=from-a*k1;
    if(l.inPoint>from)l.inPoint=from;
    l.outPoint=from+Math.max(1,Math.round(len*k1/fd))*fd;
    // AE moves the out point when the in point is set to the value it already has.
    if(Math.abs(l.inPoint-from)>1e-6)l.inPoint=from;
    return n;
}
app.beginUndoGroup("Shiftloom FPS");
try{return "N:"+conformFPS(l,used,F);}catch(e){return "E:"+e.message;}finally{app.endUndoGroup();}
})())JS";
    AEGP_MemHandle res = nullptr, err = nullptr;
    const A_Err code = s.util->AEGP_ExecuteScript(g_pluginId, js.str().c_str(),
                                                  FALSE, &res, &err);
    std::string text;
    if (res) {
      void *p = nullptr;
      AEGP_MemSize size = 0;
      if (memory->AEGP_GetMemHandleSize(res, &size) == A_Err_NONE && size &&
          memory->AEGP_LockMemHandle(res, &p) == A_Err_NONE && p) {
        text.assign(static_cast<const char *>(p), size);
        memory->AEGP_UnlockMemHandle(res);
        text.resize(std::strlen(text.c_str()));
      }
      memory->AEGP_FreeMemHandle(res);
    }
    if (err)
      memory->AEGP_FreeMemHandle(err);
    if (code != A_Err_NONE || text.compare(0, 2, "N:") != 0)
      refuse(text.compare(0, 2, "E:") == 0 ? text.substr(2)
                                           : "AE could not change the layer's length.");
    const double n = std::atof(text.c_str() + 2); // "N:" + the clip's own rate
    if (!(n > 0))
      refuse("AE could not change the layer's length.");
    params[10]->u.fs_d.value = enter ? (F > 0 ? F : n) : 0;
    params[10]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
    if (enter) {
      params[1]->u.pd.value = 4;
      params[1]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
      params[4]->u.fs_d.value = n;
      params[4]->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
    }
    out->out_flags |= PF_OutFlag_FORCE_RERENDER;
  } catch (const std::exception &e) {
    setMessage(out, std::string("Shiftloom Retimer: ") + e.what());
  }
  return PF_Err_NONE;
}
} // namespace
SHIFTLOOM_FR_AE_EXPORT PF_Err PluginDataEntryFunction2(
    PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr,
    SPBasicSuite *, const char *, const char *) {
  PF_Err result = PF_Err_INVALID_CALLBACK;
  PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, retimeDisplayName,
                          retimeName, ae::kCategory, AE_RESERVED_INFO,
                          "EffectMain", "https://shiftloom.invalid/retime");
  return result;
}
SHIFTLOOM_FR_AE_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData *in,
                                         PF_OutData *out, PF_ParamDef *params[],
                                         PF_LayerDef *, void *extra) {
  try {
    switch (cmd) {
    case PF_Cmd_SEQUENCE_SETUP:
    case PF_Cmd_SEQUENCE_RESETUP:
      fr::RifeSession::warmRetime(rifeWorkerPath());
      break;
    case PF_Cmd_GLOBAL_SETDOWN:
      fr::RifeSession::stopRetime();
      break;
    case PF_Cmd_GLOBAL_SETUP:
      {
        std::lock_guard<std::mutex> lock(retimeStatusMutex);
        retimeStatusActive = 0;
        retimeStatusWrite("idle");
      }
      {
        SuiteRef<AEGP_UtilitySuite6> util(in->pica_basicP, kAEGPUtilitySuite,
                                          kAEGPUtilitySuiteVersion6);
        AEGP_PluginID id = 0;
        if (!util || util->AEGP_RegisterWithAEGP(nullptr, retimeDisplayName, &id) != A_Err_NONE) {
          setMessage(out, "Shiftloom Retimer: could not register with the AEGP layer.");
          return PF_Err_INTERNAL_STRUCT_DAMAGED;
        }
        g_pluginId = id;
      }
      out->my_version = ae::kEffectVersion;
      out->out_flags = 0x02000006;
      out->out_flags2 = 0x08021400;
      break;
    case PF_Cmd_PARAMS_SETUP:
      return retimeParams(in, out);
    case PF_Cmd_USER_CHANGED_PARAM:
      return retimeUserChanged(in, out, params, extra);
    case PF_Cmd_SMART_PRE_RENDER:
      return retimePre(in, static_cast<PF_PreRenderExtra *>(extra));
    case PF_Cmd_SMART_RENDER:
      return retimeRender(in, static_cast<PF_SmartRenderExtra *>(extra));
    default:
      break;
    }
    return PF_Err_NONE;
  } catch (const fr::Error &e) {
    if (e.kind() == fr::ErrorKind::Cancelled)
      return PF_Interrupt_CANCEL;
    retimeLog(std::string("error: ") + e.what());
    setMessage(out, std::string("Shiftloom Retimer: ") + e.what());
  } catch (const std::bad_alloc &) {
    return PF_Err_OUT_OF_MEMORY;
  } catch (const std::exception &e) {
    retimeLog(std::string("error: ") + e.what());
    setMessage(out, std::string("Shiftloom Retimer: ") + e.what());
  } catch (...) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  return PF_Err_INTERNAL_STRUCT_DAMAGED;
}
