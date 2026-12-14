// Reuse the Frame Repair adapter's world conversions, layer leases and runtime
// lookup.
#include "framerepair/Retime.h"
namespace {
constexpr char retimeName[] = "Shiftloom RIFE Retimer";
struct RetimeData {
  double t;
};
PF_Err retimeParams(PF_InData *in, PF_OutData *out) {
  PF_ParamDef mode{};
  mode.param_type = PF_Param_POPUP;
  mode.uu.id = 1;
  std::snprintf(mode.PF_DEF_NAME, sizeof mode.PF_DEF_NAME, "Mode");
  mode.u.pd.num_choices = 3;
  mode.u.pd.dephault = mode.u.pd.value = 1;
  mode.u.pd.u.namesptr = "Speed|Source frame|Repair";
  mode.flags = PF_ParamFlag_CANNOT_TIME_VARY;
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
  out->num_params = 7;
  return PF_Err_NONE;
}
PF_Err retimePre(PF_InData *in, PF_PreRenderExtra *x) {
  auto get = [&](int id) {
    PF_ParamDef d{};
    ck(PF_CHECKOUT_PARAM(in, id, in->current_time, in->time_step,
                         in->time_scale, &d),
       "Retime parameter");
    double v = id == 1 ? double(d.u.pd.value) : double(d.u.fs_d.value);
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
  if (std::abs(at - std::round(at)) < 1e-7)
    at = std::round(at);
  double a = std::floor(at), b = std::ceil(at);
  if (mode == 3) {
    double left = get(5), right = get(6);
    a = b = std::floor(at);
    if (a > left && a < right) {
      at = a;
      a = left;
      b = right;
    }
  }
  auto data = std::make_unique<RetimeData>();
  data->t = b > a ? (at - a) / (b - a) : 0;
  for (int k = 0; k < (data->t > 0 ? 2 : 1); k++) {
    double frame = k ? b : a;
    if (!(frame >= -1000000 && frame <= 1000000))
      refuse("Invalid source time");
    Q rate{};
    if (!exactRate(fps, rate))
      rate = qMake(std::llround(fps * 1000000), 1000000);
    auto fd = qDiv(Q{1, 1}, rate);
    const auto time = makeCoTime(qMul(Q{std::int64_t(frame), 1}, fd), fd);
    PF_RenderRequest req = x->input->output_request;
    req.rect = {0, 0, in->width, in->height};
    req.preserve_rgb_of_zero_alpha = TRUE;
    PF_CheckoutResult r{};
    auto e = x->cb->checkout_layer(in->effect_ref, 0, k + 1, &req, time.time,
                                   time.step, time.scale, &r);
    if (e)
      return e;
    x->output->result_rect = req.rect;
    x->output->max_result_rect = req.rect;
  }
  x->output->solid = FALSE;
  x->output->pre_render_data = data.release();
  x->output->delete_pre_render_data_func = [](void *p) {
    delete static_cast<RetimeData *>(p);
  };
  return PF_Err_NONE;
}
PF_Err retimeRender(PF_InData *in, PF_SmartRenderExtra *x) {
  auto *data = static_cast<RetimeData *>(x->input->pre_render_data);
  SuiteRef<PF_WorldSuite2> ws(in->pica_basicP, kPFWorldSuite,
                              kPFWorldSuiteVersion2);
  if (!data || !ws)
    refuse("Missing RIFE render context");
  LayerPix a(in, x->cb, 1), b(in, x->cb, 2);
  a.get();
  auto image = worldToImage(*a.w, worldFormat(ws.get(), a.w));
  if (data->t > 0) {
    b.get();
    if (!b.w || b.w->origin_x != a.w->origin_x ||
        b.w->origin_y != a.w->origin_y)
      refuse("RIFE input origins differ.");
    image = fr::retime(std::move(image),
                       worldToImage(*b.w, worldFormat(ws.get(), b.w)), data->t,
                       rifeWorkerPath(),
                       [in] { return PF_ABORT(in) != PF_Err_NONE; });
  }
  PF_EffectWorld *dst = nullptr;
  ck(x->cb->checkout_output(in->effect_ref, &dst), "RIFE output");
  if (!dst)
    refuse("Missing RIFE output");
  const auto dx = dst->origin_x - a.w->origin_x,
             dy = dst->origin_y - a.w->origin_y;
  if (dx < 0 || dy < 0 || dx + std::int64_t(dst->width) > image.width ||
      dy + std::int64_t(dst->height) > image.height)
    refuse("Output region lies outside the RIFE frame.");
  writeImage(dst, worldFormat(ws.get(), dst), image, dx, dy);
  return PF_Err_NONE;
}
} // namespace
SHIFTLOOM_FR_AE_EXPORT PF_Err PluginDataEntryFunction2(
    PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr,
    SPBasicSuite *, const char *, const char *) {
  PF_Err result = PF_Err_INVALID_CALLBACK;
  PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, retimeName,
                          retimeName, ae::kCategory, AE_RESERVED_INFO,
                          "EffectMain", "https://shiftloom.invalid/retime");
  return result;
}
SHIFTLOOM_FR_AE_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData *in,
                                         PF_OutData *out, PF_ParamDef *[],
                                         PF_LayerDef *, void *extra) {
  try {
    switch (cmd) {
    case PF_Cmd_GLOBAL_SETDOWN:
      fr::RifeSession::stopRetime();
      break;
    case PF_Cmd_GLOBAL_SETUP:
      out->my_version = ae::kEffectVersion;
      out->out_flags = 0x02000006;
      out->out_flags2 = 0x08021400;
      break;
    case PF_Cmd_PARAMS_SETUP:
      return retimeParams(in, out);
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
    setMessage(out, std::string("Shiftloom RIFE Retimer: ") + e.what());
  } catch (const std::bad_alloc &) {
    return PF_Err_OUT_OF_MEMORY;
  } catch (const std::exception &e) {
    setMessage(out, std::string("Shiftloom RIFE Retimer: ") + e.what());
  } catch (...) {
    return PF_Err_INTERNAL_STRUCT_DAMAGED;
  }
  return PF_Err_INTERNAL_STRUCT_DAMAGED;
}
