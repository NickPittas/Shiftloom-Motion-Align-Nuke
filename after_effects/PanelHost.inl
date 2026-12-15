// The AEGP issues synchronous generic calls on AE's main thread. Never retain
// layer handles or issue script calls from solver, decoder or render threads.
namespace dock {
thread_local ShiftloomAction* active = nullptr;
thread_local PF_InData* context = nullptr;
thread_local int percent = -1;
thread_local std::chrono::steady_clock::time_point nextUpdate;
template <class F>
PF_Err dispatch(PF_InData* in, void* extra, F fn) {
  auto* job = static_cast<ShiftloomAction*>(extra);
  if (!job || job->magic != 0x534c5031 || active) return PF_Err_BAD_CALLBACK_PARAM;
  active = job;
  context = in;
  percent = -1;
  nextUpdate = {};
  try {
    fn(*job);
    job->completed = true;
  } catch (const std::exception& e) {
    std::snprintf(job->error, sizeof job->error, "%s", e.what());
  } catch (...) {
    std::snprintf(job->error, sizeof job->error, "Action cancelled or interrupted.");
  }
  active = nullptr;
  context = nullptr;
  return PF_Err_NONE;
}
bool progress(std::uint64_t done, std::uint64_t total) {
  if (!active) return false;
  const auto now = std::chrono::steady_clock::now();
  // Throttle display updates only. Publication can poll again before the next repaint.
  percent = std::max(percent, int(100.0 * std::min(done, total) / std::max<std::uint64_t>(1, total)));
  // An exclusively WM_PAINT-filtered peek leaves Win32's pending input
  // unobserved, which can ghost AE during a long synchronous operation.
  MSG msg{};
  PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
  bool escape = false;
  if (PeekMessageW(&msg, nullptr, WM_KEYDOWN, WM_KEYDOWN, PM_NOREMOVE) &&
      msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
    escape = PeekMessageW(&msg, nullptr, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE) != FALSE;
  }
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  if (escape || (pid == GetCurrentProcessId() && (GetAsyncKeyState(VK_ESCAPE) & 0x8000)))
    return true;
  // Hit-test Cancel in the dock without dispatching arbitrary project edits.
  const bool click = PeekMessageW(&msg, nullptr, WM_LBUTTONDOWN, WM_LBUTTONDOWN, PM_NOREMOVE) &&
                     msg.message == WM_LBUTTONDOWN;
  if (!click && now < nextUpdate) return false;
  nextUpdate = now + std::chrono::milliseconds(120);
  std::string args = std::to_string(percent);
  if (click) args += "," + std::to_string(msg.pt.x) + "," + std::to_string(msg.pt.y);
  const bool cancelled = storage::script(context, "$.global.shiftloomDock.progress(" + args + ")") != "ok";
  if (click && cancelled) PeekMessageW(&msg, nullptr, WM_LBUTTONDOWN, WM_LBUTTONDOWN, PM_REMOVE);
  // Service repaints only. AE owns all other messages.
  for (int i = 0; i < 32 && PeekMessageW(&msg, nullptr, WM_PAINT, WM_PAINT, PM_REMOVE); ++i) {
    if (msg.message == WM_QUIT) {
      PostQuitMessage(static_cast<int>(msg.wParam));
      return true;
    }
    DispatchMessageW(&msg);
  }
  return cancelled;
}
template <class F>
auto read(int index, F extract) {
  SuiteRef<AEGP_StreamSuite7> streams(context->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion7);
  if (!streams) refuse("AE streams unavailable.");
  AEGP_StreamRefH st = nullptr;
  ck(streams->AEGP_GetNewEffectStreamByIndex(g_pluginId, active->effect, index, &st), "Get panel control");
  Defer release([&] { streams->AEGP_DisposeStream(st); });
  AEGP_StreamValue2 value{};
  A_Time t{0, 1};
  ck(streams->AEGP_GetNewStreamValue(g_pluginId, st, AEGP_LTimeMode_LayerTime, &t, FALSE, &value),
     "Read panel control");
  Defer free([&] { streams->AEGP_DisposeStreamValue(&value); });
  return extract(value.val);
}
int number(int index) {
  return read(index, [](auto& v) { return static_cast<int>(v.one_d); });
}
void publish(int index, PF_Handle h, int statusIndex = 0, int status = 0) {
  SuiteRef<PF_HandleSuite1> hs(context->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
  if (!hs) refuse("Handle suite unavailable.");
  Defer dispose([&] { hs->host_dispose_handle(h); });
  SuiteRef<AEGP_StreamSuite7> streams(context->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion7);
  SuiteRef<AEGP_UtilitySuite6> utility(context->pica_basicP, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  if (!streams || !utility) refuse("AE stream services unavailable.");
  AEGP_StreamRefH st = nullptr;
  ck(streams->AEGP_GetNewEffectStreamByIndex(g_pluginId, active->effect, index, &st), "Get saved result");
  Defer release([&] { streams->AEGP_DisposeStream(st); });
  AEGP_StreamValue2 value{};
  value.streamH = st;
  value.val.arbH = reinterpret_cast<AEGP_ArbBlockVal>(h);
  ck(utility->AEGP_StartUndoGroup("Shiftloom result"), "Start result edit");
  Defer end([&] { utility->AEGP_EndUndoGroup(); });
  ck(streams->AEGP_SetStreamValue(g_pluginId, st, &value), "Save Shiftloom result");
  if (statusIndex) {
    AEGP_StreamRefH state = nullptr;
    ck(streams->AEGP_GetNewEffectStreamByIndex(g_pluginId, active->effect, statusIndex, &state),
       "Result saved. Read status");
    Defer releaseState([&] { streams->AEGP_DisposeStream(state); });
    AEGP_StreamValue2 label{};
    label.streamH = state;
    label.val.one_d = status;
    ck(streams->AEGP_SetStreamValue(g_pluginId, state, &label), "Result saved. Update status");
  }
}
}  // namespace dock
