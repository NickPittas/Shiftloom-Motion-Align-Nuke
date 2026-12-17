// The AEGP issues synchronous generic calls on AE's main thread. Never retain
// layer handles or issue script calls from solver, decoder or render threads.
namespace dock {
thread_local ShiftloomAction* active = nullptr;
thread_local PF_InData* context = nullptr;
thread_local int percent = -1;
thread_local std::chrono::steady_clock::time_point nextUpdate;
// A supervised button can run before AE draws the status row. PFInterface
// is unavailable in that callback. Ask only same-type effects on the active
// layer to identify the calling instance via a synchronous, read-only call.
struct OwnerQuery {
  PF_Handle sequence;
  bool matched = false;
};
thread_local OwnerQuery* querying = nullptr;
ShiftloomAction buttonOwner(PF_InData* in, const char* match, int parameter) {
  if (!in->sequence_data || querying) refuse("AE has no live effect instance for this action.");
  SuiteRef<AEGP_LayerSuite9> layers(in->pica_basicP,kAEGPLayerSuite,kAEGPLayerSuiteVersion9);
  SuiteRef<AEGP_CompSuite13> comps(in->pica_basicP,kAEGPCompSuite,kAEGPCompSuiteVersion13);
  SuiteRef<AEGP_ItemSuite9> items(in->pica_basicP,kAEGPItemSuite,kAEGPItemSuiteVersion9);
  SuiteRef<AEGP_EffectSuite5> effects(in->pica_basicP,kAEGPEffectSuite,kAEGPEffectSuiteVersion5);
  SuiteRef<AEGP_StreamSuite6> streams(in->pica_basicP,kAEGPStreamSuite,kAEGPStreamSuiteVersion6);
  if (!layers || !comps || !items || !effects || !streams) refuse("AE effect services unavailable.");
  AEGP_LayerH layer=nullptr;
  ck(layers->AEGP_GetActiveLayer(&layer),"Find active Source");
  // Effect Controls may have focus before a draw and without an active
  // timeline layer. Resolve the comp selection, then verify the exact effect
  // via its sequence handle below. Never choose the first of several layers.
  if (!layer) {
    SuiteRef<AEGP_CollectionSuite2> selection(in->pica_basicP, kAEGPCollectionSuite, kAEGPCollectionSuiteVersion2);
    AEGP_ItemH activeItem = nullptr;
    AEGP_CompH activeComp = nullptr;
    ck(items->AEGP_GetActiveItem(&activeItem), "Find active composition");
    if (!selection || !activeItem || comps->AEGP_GetCompFromItem(activeItem, &activeComp) || !activeComp)
      refuse("Select the layer containing this effect in the timeline.");
    AEGP_Collection2H selected = nullptr;
    ck(comps->AEGP_GetNewCollectionFromCompSelection(g_pluginId, activeComp, &selected), "Read timeline selection");
    Defer disposeSelection([&] { selection->AEGP_DisposeCollection(selected); });
    A_u_long size = 0;
    ck(selection->AEGP_GetCollectionNumItems(selected, &size), "Count selected items");
    for (A_u_long i = 0; i < size; ++i) {
      AEGP_CollectionItemV2 entry{};
      ck(selection->AEGP_GetCollectionItemByIndex(selected, i, &entry), "Read selected item");
      if (entry.type != AEGP_CollectionItemType_LAYER) continue;
      if (layer && layer != entry.u.layer.layerH) refuse("Select one Source layer.");
      layer = entry.u.layer.layerH;
    }
    if (!layer) refuse("Select the layer containing this effect in the timeline.");
  }
  AEGP_CompH comp=nullptr;
  AEGP_ItemH item=nullptr;
  A_long cid=0, count=0;
  AEGP_LayerIDVal lid=0;
  A_Time time{};
  ck(layers->AEGP_GetLayerParentComp(layer,&comp),"Source composition");
  ck(comps->AEGP_GetItemFromComp(comp,&item),"Composition item");
  ck(items->AEGP_GetItemID(item,&cid),"Composition ID");
  ck(layers->AEGP_GetLayerID(layer,&lid),"Source layer ID");
  ck(layers->AEGP_GetLayerInPoint(layer,AEGP_LTimeMode_LayerTime,&time),"Source start");
  ck(effects->AEGP_GetLayerNumEffects(layer,&count),"Source effects");
  ShiftloomAction result;
  result.comp=cid;
  result.layer=lid;
  for(A_long i=0;i<count;++i) {
    AEGP_EffectRefH fx=nullptr;
    ck(effects->AEGP_GetLayerEffectByIndex(g_pluginId,layer,i,&fx),"Read Source effect");
    Defer release([&]{effects->AEGP_DisposeEffect(fx);});
    AEGP_InstalledEffectKey key{};
    char name[AEGP_MAX_EFFECT_MATCH_NAME_SIZE]{};
    ck(effects->AEGP_GetInstalledKeyFromLayerEffect(fx,&key),"Identify effect");
    ck(effects->AEGP_GetEffectMatchName(key,name),"Identify effect type");
    if(std::strcmp(name,match)) continue;
    OwnerQuery query{in->sequence_data};
    Defer reset([]{querying=nullptr;});
    querying=&query;
    ck(effects->AEGP_EffectCallGeneric(g_pluginId,fx,&time,PF_Cmd_COMPLETELY_GENERAL,&query),"Confirm Source instance");
    if(!query.matched) continue;
    if(result.index) refuse("More than one effect matched the active instance.");
    AEGP_StreamRefH stream=nullptr;
    ck(streams->AEGP_GetNewEffectStreamByIndex(g_pluginId,fx,parameter,&stream),"Source control");
    Defer freeStream([&]{streams->AEGP_DisposeStream(stream);});
    ck(streams->AEGP_GetUniqueStreamID(stream,&result.stream),"Source control ID");
    result.index=i+1;
  }
  if(!result.index) refuse("AE could not match this effect to the selected layer. Select the layer that owns this effect.");
  return result;
}
template <class F>
PF_Err dispatch(PF_InData* in, void* extra, F fn) {
  if (querying && extra == querying) {
    querying->matched = in->sequence_data && in->sequence_data == querying->sequence;
    return PF_Err_NONE;
  }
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
    diag("dock action " + std::to_string(job->action) + ": " + job->error);
  } catch (...) {
    std::snprintf(job->error, sizeof job->error, "Action cancelled or interrupted.");
    diag("dock action " + std::to_string(job->action) + ": " + job->error);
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
  // A queued click never bypasses the throttle: it stays queued (PM_NOREMOVE) and is hit-tested on the next bounded call.
  if (now < nextUpdate) return false;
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
  SuiteRef<AEGP_StreamSuite6> streams(context->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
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
  SuiteRef<AEGP_StreamSuite6> streams(context->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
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
