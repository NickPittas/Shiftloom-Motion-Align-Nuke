#include "Panel.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

extern "C" __declspec(dllexport) AEGP_PluginInitFuncPrototype EntryPointFunc;
namespace {
SPBasicSuite* host;
AEGP_Command command;
AEGP_PluginID id;
bool pending = false, running = false;
template <class T>
struct Suite {
  const char* name;
  int v;
  const T* ptr = nullptr;
  Suite(const char* n, int version) : name(n), v(version) {
    if (host->AcquireSuite(n, v, (const void**)&ptr) || !ptr) throw std::runtime_error(std::string("After Effects could not provide ") + n + " (API " + std::to_string(v) + "). Update After Effects and restart.");
  }
  ~Suite() { host->ReleaseSuite(name, v); }
  const T* operator->() const { return ptr; }
};
void check(A_Err e) {
  if (e) throw std::runtime_error("AE could not access the selected effect.");
}
std::string script(const std::string& code) {
  Suite<AEGP_UtilitySuite6> u(kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  Suite<AEGP_MemorySuite1> m(kAEGPMemorySuite, kAEGPMemorySuiteVersion1);
  AEGP_MemHandle result = nullptr, error = nullptr;
  const auto rc = u->AEGP_ExecuteScript(id, code.c_str(), FALSE, &result, &error);
  auto consume = [&](AEGP_MemHandle h) {
    std::string text;
    if (h) {
      void* data = nullptr;
      if (!m->AEGP_LockMemHandle(h, &data)) {
        if (data) text = static_cast<const char*>(data);
        m->AEGP_UnlockMemHandle(h);
      }
      m->AEGP_FreeMemHandle(h);
    }
    return text;
  };
  auto message = consume(error);
  auto value = consume(result);
  if (!message.empty()) throw std::runtime_error(message);
  if (rc || !result) throw std::runtime_error("AE could not execute the Shiftloom panel command (code " + std::to_string(rc) + ").");
  return value;
}
void invoke() {
  auto request = script("$.global.shiftloomDock.request()");
  if (request.compare(0,6,"error:")==0) throw std::runtime_error(request.substr(6));
  ShiftloomAction job;
  // Frame Repair and the other actions send five numbers. Motion Align actions 2, 9 and 10 append maskLayer, maskStage,
  // maskChannel and analysis (9 numbers), and may append holdEnabled and holdFrame (11 numbers); sscanf returns 5, 9 or 11
  // and the unsupplied fields keep their -1 defaults.
  const int fields = std::sscanf(request.c_str(), "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", &job.action, &job.comp, &job.layer,
                                 &job.index, &job.target, &job.maskLayer, &job.maskStage, &job.maskChannel,
                                 &job.analysis, &job.holdEnabled, &job.holdFrame);
  if ((fields != 5 && fields != 9 && fields != 11) || job.index < 1 || job.action < 1 || job.action > 11)
    throw std::runtime_error("Select one Shiftloom layer.");
  Suite<AEGP_ItemSuite9> items(kAEGPItemSuite, kAEGPItemSuiteVersion9);
  Suite<AEGP_CompSuite13> comps(kAEGPCompSuite, kAEGPCompSuiteVersion13);
  Suite<AEGP_LayerSuite9> layers(kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  Suite<AEGP_EffectSuite5> effects(kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
  Suite<AEGP_StreamSuite6> streams(kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
  AEGP_LayerH l = nullptr;
  AEGP_CompH c = nullptr;
  AEGP_ItemH item = nullptr;
  A_long cid = 0;
  AEGP_LayerIDVal lid = 0;
  // A dock can own focus while the timeline still has one selected layer.
  // request() already checked the live selection in the scripting API.
  check(layers->AEGP_GetActiveLayer(&l));
  if (!l) {
    check(items->AEGP_GetActiveItem(&item));
    if (!item) throw std::runtime_error("Select the Source composition.");
    check(items->AEGP_GetItemID(item, &cid));
    if (cid != job.comp) throw std::runtime_error("Composition changed.");
    check(comps->AEGP_GetCompFromItem(item, &c));
    check(layers->AEGP_GetLayerFromLayerID(c, job.layer, &l));
  }
  if (!l) throw std::runtime_error("Select the Source layer.");
  check(layers->AEGP_GetLayerID(l, &lid));
  check(layers->AEGP_GetLayerParentComp(l, &c));
  check(comps->AEGP_GetItemFromComp(c, &item));
  check(items->AEGP_GetItemID(item, &cid));
  if (cid != job.comp || lid != job.layer) throw std::runtime_error("Layer selection changed.");
  A_Time now{};
  // Analysis and generation operate on the selected layer's entire marker
  // stream. Give AE a stable invocation time even when the CTI is outside it.
  if (job.action == 5 || job.action == 6)
    check(layers->AEGP_GetLayerInPoint(l, AEGP_LTimeMode_LayerTime, &now));
  else
    check(layers->AEGP_GetLayerCurrentTime(l, AEGP_LTimeMode_LayerTime, &now));
  // JSX propertyIndex belongs to the scripting property group. Resolve the
  // unique native instance on the verified layer at idle dispatch instead.
  const bool repair = job.action >= 5 && job.action <= 8;
  const char* name = repair ? "Shiftloom Frame Repair" : "Shiftloom Motion Align 2";
  struct Release {
    const AEGP_EffectSuite5* s;
    AEGP_EffectRefH& h;
    ~Release() { if (h) s->AEGP_DisposeEffect(h); }
  } release{effects.ptr, job.effect};
  A_long count = 0;
  check(effects->AEGP_GetLayerNumEffects(l, &count));
  for (A_long i = 0; i < count; ++i) {
    AEGP_EffectRefH candidate = nullptr;
    Release guard{effects.ptr, candidate};
    check(effects->AEGP_GetLayerEffectByIndex(id, l, i, &candidate));
    AEGP_InstalledEffectKey key{};
    char match[AEGP_MAX_EFFECT_MATCH_NAME_SIZE]{};
    check(effects->AEGP_GetInstalledKeyFromLayerEffect(candidate, &key));
    check(effects->AEGP_GetEffectMatchName(key, match));
    if (std::strcmp(match, name)) continue;
    if (job.effect) throw std::runtime_error(std::string("Multiple instances of ") + name + " on the selected layer.");
    job.effect = candidate;
    job.index = i + 1;
    candidate = nullptr;
  }
  if (!job.effect) throw std::runtime_error(std::string(name) + " is missing from the selected layer. Read settings again.");
  AEGP_StreamRefH st = nullptr;
  check(streams->AEGP_GetNewEffectStreamByIndex(id, job.effect, repair ? 1 : 5, &st));
  auto e = streams->AEGP_GetUniqueStreamID(st, &job.stream);
  streams->AEGP_DisposeStream(st);
  check(e);
  auto rc = effects->AEGP_EffectCallGeneric(id, job.effect, &now, PF_Cmd_COMPLETELY_GENERAL, &job);
  if (rc) throw std::runtime_error(job.error[0] ? std::string(job.error) :
      "AE could not run " + std::string(name) + " (code " + std::to_string(rc) + ").");
  if (!job.completed) throw std::runtime_error(job.error[0] ? job.error : "Update the installed Shiftloom effects.");
}
A_Err idle(AEGP_GlobalRefcon, AEGP_IdleRefcon, A_long*) {
  if (!pending || running) return 0;
  pending = false;
  running = true;
  std::string error;
  try {
    invoke();
  } catch (const std::exception& e) {
    error = e.what();
  } catch (...) {
    error = "AE action interrupted.";
  }
  try {
    std::string encoded;
    for (unsigned char ch : error) {
      char buf[4];
      std::snprintf(buf, sizeof buf, "%%%02X", ch);
      encoded += buf;
    }
    script("$.global.shiftloomDock.finish(decodeURIComponent('" + encoded + "'));'ok'");
  } catch (const std::exception& e) {
    try {
      Suite<AEGP_UtilitySuite6> u(kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
      if (error.empty()) error = "AE could not display the action result. Read settings before retrying.";
      u->AEGP_ReportInfo(id, (error + "\n" + e.what()).c_str());
    } catch (...) {}
  }
  running = false;
  return 0;
}
A_Err onCommand(AEGP_GlobalRefcon, AEGP_CommandRefcon, AEGP_Command cmd, AEGP_HookPriority, A_Boolean handled,
                A_Boolean* done) {
  if (cmd == command && !handled) {
    *done = TRUE;
    if (!running) pending = true;
  }
  return 0;
}
A_Err menu(AEGP_GlobalRefcon, AEGP_UpdateMenuRefcon, AEGP_WindowType) {
  try {
    Suite<AEGP_CommandSuite1> cmds(kAEGPCommandSuite, kAEGPCommandSuiteVersion1);
    return cmds->AEGP_EnableCommand(command);
  } catch (...) {
    return 1;
  }
}
}  // namespace
extern "C" __declspec(dllexport) A_Err EntryPointFunc(SPBasicSuite* p, A_long, A_long, AEGP_PluginID plugin,
                                                      AEGP_GlobalRefcon*) {
  try {
    host = p;
    id = plugin;
    Suite<AEGP_CommandSuite1> cmds(kAEGPCommandSuite, kAEGPCommandSuiteVersion1);
    Suite<AEGP_RegisterSuite5> reg(kAEGPRegisterSuite, kAEGPRegisterSuiteVersion5);
    check(cmds->AEGP_GetUniqueCommand(&command));
    check(
        cmds->AEGP_InsertMenuCommand(command, "Shiftloom Panel Action", AEGP_Menu_WINDOW, AEGP_MENU_INSERT_AT_BOTTOM));
    check(reg->AEGP_RegisterCommandHook(id, AEGP_HP_BeforeAE, command, onCommand, nullptr));
    check(reg->AEGP_RegisterUpdateMenuHook(id, menu, nullptr));
    check(reg->AEGP_RegisterIdleHook(id, idle, nullptr));
    return cmds->AEGP_EnableCommand(command);
  } catch (...) {
    return 1;
  }
}
