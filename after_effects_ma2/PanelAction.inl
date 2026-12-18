// T14c/D6: the dock queues {targetId, maskLayerId, maskStage, channel, analysis} with the action and this file compares
// them with the live parameters 16..18 before anything is used. The expected wire fields of ShiftloomAction (Panel.h, out
// of this task's scope - reported for T14d) are `int maskLayer, maskStage, maskChannel, analysis`, each -1 when the dock
// did not supply them. Until the struct carries them the comparison is skipped and the live parameters alone are used.
template <class J, class = void>
struct HasQueuedMask : std::false_type {};
template <class J>
struct HasQueuedMask<J, std::void_t<decltype(J::maskLayer), decltype(J::maskStage), decltype(J::maskChannel), decltype(J::analysis)>>
    : std::true_type {};

template <class J>
void requireQueuedMask(const J& job, const Options& live, AEGP_LayerParamStage liveStage) {
  if constexpr (HasQueuedMask<J>::value) {
    if (job.analysis < 0) return;  // the dock supplied no queued values
    bool same = job.analysis == live.analysisChoice;
    if (same && job.analysis == ma2::kAnalysisCustomMask)  // layer and channel count only while Custom Mask is pending
      same = job.maskLayer == live.maskLayerId && job.maskChannel == live.maskChannel &&
             (job.maskStage < 0 || job.maskStage == static_cast<int>(liveStage));
    if (!same) refuse(kCompositionChanged);
  } else {
    (void)job;
    (void)live;
    (void)liveStage;
  }
}

// A JavaScript string literal for the dock status line (quotes, backslashes and control characters escaped).
std::string dockJsString(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      out += ' ';
    } else {
      out += c;
    }
  }
  return out + "\"";
}


// Dock Analysis edit (T14d/Fix-4). AE refuses ExtendScript setValue on hidden streams, so the dock sends the values it wants
// (Analysis popup, mask layer/channel, Hold after frame) and this native action writes the streams with
// AEGP_SetStreamValue, which succeeds on hidden streams, then refreshes the hidden flags. Each stream is written only when
// its value differs from the live one. D3: Analysis (16), the analysis-set flag (19) and the mirrored Follow/Priority
// (7, 8) are written only when the Analysis value changed; "Use saved settings" never writes and is refused once the
// instance has an explicit mode (the dock cannot select it then).
void dockSet(SuiteRef<AEGP_StreamSuite6>& streams, AEGP_EffectRefH effect, int index, int value, const char* what) {
  if (dock::number(index) == value) return;
  AEGP_StreamRefH st = nullptr;
  ck(streams->AEGP_GetNewEffectStreamByIndex(g_pluginId, effect, index, &st), what);
  Defer release([&] { streams->AEGP_DisposeStream(st); });
  AEGP_StreamValue2 v{};
  v.streamH = st;
  v.val.one_d = value;
  ck(streams->AEGP_SetStreamValue(g_pluginId, st, &v), what);
}

void applyDockAnalysis(PF_InData* in, const ShiftloomAction& job, AEGP_EffectRefH effect, AEGP_CompH comp,
                       SuiteRef<AEGP_StreamSuite6>& streams, SuiteRef<AEGP_LayerSuite9>& layers) {
  if (job.analysis < 0) return;  // the dock supplied no Analysis edit: the live streams stand
  if (job.analysis < ma2::kAnalysisSaved || job.analysis > ma2::kAnalysisCustomMask) refuse("Choose an Analysis mode.");
  SuiteRef<AEGP_UtilitySuite6> utility(in->pica_basicP, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  if (!utility) refuse("AE stream services unavailable.");
  ck(utility->AEGP_StartUndoGroup("Shiftloom"), "Start settings edit");
  Defer endUndo([&] { utility->AEGP_EndUndoGroup(); });
  const int sel = job.analysis;
  if (sel == ma2::kAnalysisSaved) {
    if (dock::number(ma2::kParamAnalysisSet) != 0) refuse("Choose an Analysis mode.");
  } else {
    if (dock::number(ma2::kParamAnalysis) != sel) {
      const bool faceOrLips = sel == ma2::kAnalysisFace || sel == ma2::kAnalysisLips;
      dockSet(streams, effect, ma2::kParamAnalysis, sel, "Set Analysis");
      dockSet(streams, effect, ma2::kParamAnalysisSet, 1, "Set Analysis flag");
      dockSet(streams, effect, ma2::kParamFollow, faceOrLips ? 1 : 0, "Set Follow");
      if (sel == ma2::kAnalysisFace) dockSet(streams, effect, ma2::kParamPriority, ma2::kPriorityFace, "Set Priority");
      if (sel == ma2::kAnalysisLips) dockSet(streams, effect, ma2::kParamPriority, ma2::kPriorityLips, "Set Priority");
      // The explicit mode is also what "Use saved settings" returns to later (finding #11).
      SuiteRef<PF_HandleSuite1> hs(in->pica_basicP, kPFHandleSuite, kPFHandleSuiteVersion1);
      if (hs) writeLastExplicit(hs.get(), static_cast<PF_Handle>(in->sequence_data), sel);
    }
    if (sel == ma2::kAnalysisCustomMask) {
      // The mask layer and channel are written only while Custom Mask is pending.
      AEGP_LayerH maskLayer = nullptr;
      if (job.maskLayer <= 0 || job.maskLayer == job.layer ||
          layers->AEGP_GetLayerFromLayerID(comp, job.maskLayer, &maskLayer) != A_Err_NONE || !maskLayer)
        refuse("Choose a mask layer in this comp.");
      if (job.maskChannel != ma2::kMaskAlpha && job.maskChannel != ma2::kMaskLuma) refuse("Choose a mask channel.");
      const int live = dock::read(ma2::kParamMaskLayer, [](auto& v) { return static_cast<int>(v.layer_id); });
      if (live != job.maskLayer) {
        AEGP_StreamRefH st = nullptr;
        ck(streams->AEGP_GetNewEffectStreamByIndex(g_pluginId, effect, ma2::kParamMaskLayer, &st), "Mask layer control");
        Defer release([&] { streams->AEGP_DisposeStream(st); });
        AEGP_StreamValue2 v{};
        v.streamH = st;
        v.val.layer_id = job.maskLayer;
        ck(streams->AEGP_SetStreamValue(g_pluginId, st, &v), "Set mask layer");
      }
      dockSet(streams, effect, ma2::kParamMaskChannel, job.maskChannel, "Set mask channel");
    }
  }
  // Hold after frame belongs to Face and Lips (explicit, or the legacy mode of "Use saved settings"); the other modes leave
  // it alone.
  const Options live = drawOptions(in);
  const perf::AnalysisMode mode = effectiveMode(live);
  if (job.holdEnabled >= 0 && (mode == perf::AnalysisMode::Face || mode == perf::AnalysisMode::Lips)) {
    dockSet(streams, effect, ma2::kParamHoldEnable, job.holdEnabled != 0 ? 1 : 0, "Set Hold after frame");
    if (job.holdEnabled != 0) {
      if (job.holdFrame < 0) refuse("Enter a non-negative whole frame.");
      dockSet(streams, effect, ma2::kParamHoldFrame, job.holdFrame, "Set Hold Target frame");
    }
  }
  applyAnalysisVisibility(in->pica_basicP, effect, drawOptions(in));
}

PF_Err panelAction(PF_InData* in, void* extra) {
  return dock::dispatch(in, extra, [&](ShiftloomAction& job) {
    UiIdentity ui;
    ui.valid = uiGeneration.load();
    ui.layerId = job.layer;
    ui.compItemId = job.comp;
    ui.detectCutsStreamId = job.stream;
    if (job.action == 4) {
      storage::edit(in);
      return;
    }
    if (job.action == 3) {
      exportRetime(in, ui, stateTextForDraw(in), false);
      return;
    }
    if (job.action == 11) {
      auto text = stateTextForDraw(in);
      exportRetime(in, ui, text, true);
      return;
    }
    if (job.action == 10) {
      // Apply settings: only the native stream writes (the other controls are written by the dock script).
      SuiteRef<AEGP_StreamSuite6> streams(in->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
      SuiteRef<AEGP_LayerSuite9> layers(in->pica_basicP, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
      SuiteRef<AEGP_EffectSuite5> effects(in->pica_basicP, kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
      if (!streams || !layers || !effects) refuse("AE effect services unavailable.");
      auto re = reacquire(in->pica_basicP, ui);
      Defer release([&] { effects->AEGP_DisposeEffect(re.effect); });
      applyDockAnalysis(in, job, re.effect, re.comp, streams, layers);
      return;
    }
    std::string closing;    // dock text sent after the mapping (which overwrites the result text)
    bool analysed = false;
    std::string text;  // saved result read once after a successful Analyse
    bool cancelled = false;  // set on Cancel; the dock then restores the Retimer it switched
    bool keys = false;       // a two-pass record: the status line is its kept/filled counts (closing holds that line)
    if (job.action == 2) {
      SuiteRef<AEGP_StreamSuite6> streams(in->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
      SuiteRef<AEGP_LayerSuite9> layers(in->pica_basicP, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
      SuiteRef<AEGP_EffectSuite5> effects(in->pica_basicP, kAEGPEffectSuite, kAEGPEffectSuiteVersion5);
      if (!streams || !layers || !effects || job.target <= 0 || job.target == job.layer)
        refuse("Choose a different Target.");
      auto re = reacquire(in->pica_basicP, ui);
      Defer release([&] { effects->AEGP_DisposeEffect(re.effect); });
      AEGP_LayerH target = nullptr;
      ck(layers->AEGP_GetLayerFromLayerID(re.comp, job.target, &target), "Find Target");
      if (!target) refuse("Target is missing.");
      AEGP_StreamRefH st = nullptr;
      ck(streams->AEGP_GetNewEffectStreamByIndex(g_pluginId, re.effect, ma2::kParamTarget, &st), "Target control");
      Defer free([&] { streams->AEGP_DisposeStream(st); });
      AEGP_StreamValue2 v{};
      v.streamH = st;
      v.val.layer_id = job.target;
      SuiteRef<AEGP_StreamSuite7> stages(in->pica_basicP, kAEGPStreamSuite, kAEGPStreamSuiteVersion7);
      if (stages) {
        ck(stages->AEGP_SetStreamLayerParamAndStageValue(g_pluginId, st, &v, AEGP_LayerParamStage_ALL_EFFECTS),
           "Set Target with Effects & Masks");
        requireCycleSafeAllEffects(stages.get(), st, "panel");
      } else {
        requirePlainTarget(in->pica_basicP, target);
        ck(streams->AEGP_SetStreamValue(g_pluginId, st, &v), "Set Target layer");
      }
      applyDockAnalysis(in, job, re.effect, re.comp, streams, layers);
      // Custom Mask (C8, D6): the queued values must still be the live ones; the mask layer is then bound at Effects &
      // Masks exactly like the Target (the stage is set for the current id), at the Analyse entry point.
      const Options live = drawOptions(in);
      if (effectiveMode(live) == perf::AnalysisMode::CustomMask) {
        AEGP_StreamRefH maskStream = nullptr;
        ck(streams->AEGP_GetNewEffectStreamByIndex(g_pluginId, re.effect, ma2::kParamMaskLayer, &maskStream), "Mask layer control");
        Defer freeMask([&] { streams->AEGP_DisposeStream(maskStream); });
        AEGP_LayerParamStage maskStage = AEGP_LayerParamStage_SOURCE;
        if (stages) {
          AEGP_StreamValue2 current{};
          ck(stages->AEGP_GetStreamLayerParamAndStageValue(g_pluginId, maskStream, &current, &maskStage), "Read mask layer stage");
          streams->AEGP_DisposeStreamValue(&current);
        }
        requireQueuedMask(job, live, maskStage);
        AEGP_LayerH maskLayer = nullptr;
        if (live.maskLayerId == AEGP_LayerIDVal_NONE || live.maskLayerId == job.layer ||
            layers->AEGP_GetLayerFromLayerID(re.comp, live.maskLayerId, &maskLayer) != A_Err_NONE || !maskLayer)
          refuse("Choose a mask layer in this comp.");
        AEGP_StreamValue2 mv{};
        mv.streamH = maskStream;
        mv.val.layer_id = live.maskLayerId;
        if (stages) {
          ck(stages->AEGP_SetStreamLayerParamAndStageValue(g_pluginId, maskStream, &mv, AEGP_LayerParamStage_ALL_EFFECTS),
             "Set mask layer with Effects & Masks");
          requireCycleSafeAllEffects(stages.get(), maskStream, "panel", "Mask");
        } else {
          requirePlainTarget(in->pica_basicP, maskLayer, "Mask");
        }
      } else {
        requireQueuedMask(job, live, AEGP_LayerParamStage_SOURCE);
      }
      try {
        const AnalyseOutcome outcome = analyseNow(in, nullptr, ui);
        analysed = !outcome.timingKey.empty() && job.action == 2;
        if (analysed) closing = outcome.timingKey;
        if (outcome.keys) {
          keys = true;
          closing = std::to_string(outcome.kept) + " kept, " + std::to_string(outcome.filled) + " filled in";
        }
        if (job.action == 2) {
          // The plug-in-made Retimer is added or updated with the analysed keys.
          text = stateTextForDraw(in);
          try {
            exportRetime(in, ui, text, true);
          } catch (const std::exception& e) {
            diag(std::string("analyse: retimer export failed: ") + e.what());
            try {
              storage::script(in, "$.global.shiftloomDock.notice(" + dockJsString(e.what()) + ");'ok'");
            } catch (const std::exception&) {
            }
          }
        }
        if (!outcome.notice.empty()) {
          // Engine warnings (frames that used General) go to the dock status line too; a dock without the handler ignores it.
          try {
            storage::script(in, "$.global.shiftloomDock.notice(" + dockJsString(outcome.notice) + ");'ok'");
          } catch (const std::exception&) {
          }
        }
      } catch (const Aborted&) {
        dockSet(streams, re.effect, ma2::kParamStatus, ma2::kStCancelled, "Set status");
        closing = "Analysis cancelled";
        cancelled = true;
      } catch (const store::StoreError& e) {
        if (e.code() != store::Code::Cancelled) throw;
        dockSet(streams, re.effect, ma2::kParamStatus, ma2::kStCancelled, "Set status");
        closing = "Analysis cancelled";
        cancelled = true;
      }
    } else if (job.action != 1)
      refuse("Unknown Motion Align action.");
    if (text.empty()) text = stateTextForDraw(in);
    std::ostringstream data;
    data.imbue(std::locale::classic());
    data.precision(15);
    data << "$.global.shiftloomDock.mapping([";
    bool first = true;
    std::size_t rows = 0;
    if (!text.empty()) {
      auto m = store::parseManifest(text);
      for (auto& row : m.snapshot.outputs) {
        Q begin{}, end{};
        ma::FrameMeta meta{};
        std::vector<DonorPlan> donors;
        parseRecipe(row, begin, end, meta, donors);
        if (donors.empty()) continue;
        double v = static_cast<double>(donors[0].ordinal);
        const std::string recipe(row.recipe.begin(), row.recipe.end());
        // A filled row (two-pass record, tier 4) maps to the AI media frame written as filled=; it is interpolated (kind 1).
        const auto filledAt = recipe.find("\nfilled=");
        const bool filled = filledAt != std::string::npos;
        if (filled) {
          std::istringstream number(recipe.substr(filledAt + 8));
          number.imbue(std::locale::classic());
          double media = 0;
          if (!(number >> media) || !std::isfinite(media) || media < 0) refuse("Invalid mapping.");
          v = media;
        } else if (donors.size() == 2) {
          auto pos = recipe.find("\nfraction=");
          if (pos == std::string::npos) refuse("Reanalyse to read saved fractional timing.");
          double fraction = std::stod(recipe.substr(pos + 10));
          if (!(fraction >= 0 && fraction <= 1)) refuse("Invalid mapping.");
          v += fraction * (donors[1].ordinal - v);
        }
        const bool pin = std::any_of(m.snapshot.edits.pairs.begin(), m.snapshot.edits.pairs.end(),
                                     [&](auto& p) { return p.first == row.frame; });
        if (!first) data << ",";
        first = false;
        ++rows;
        data << "[" << double(begin.n) / begin.d << "," << v << ","
             << (pin                                         ? 2
                 : filled                                    ? 1
                 : row.state != store::OutputState::Resolved ? 3
                 : donors.size() == 2                        ? 1
                                                             : 0)
             << "," << row.frame << "]";
      }
    }
    data << "]);'ok'";
    storage::script(in, data.str());
    if (!closing.empty()) {
      const std::string line = analysed && !keys ? std::to_string(rows) + " Target frames solved (timing key " + closing + ")" : closing;
      storage::script(in, "$.global.shiftloomDock.summary(" + dockJsString(line) + (cancelled ? ", true" : "") + ");'ok'");
    }
  });
}
