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
      exportRetime(in, ui);
      return;
    }
    if (job.action == 2 || job.action == 9) {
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
      analyseNow(in, nullptr, ui, job.action == 9);
    } else if (job.action != 1)
      refuse("Unknown Motion Align action.");
    auto text = stateTextForDraw(in);
    std::ostringstream data;
    data.imbue(std::locale::classic());
    data.precision(15);
    data << "$.global.shiftloomDock.mapping([";
    bool first = true;
    if (!text.empty()) {
      auto m = store::parseManifest(text);
      for (auto& row : m.snapshot.outputs) {
        Q begin{}, end{};
        ma::FrameMeta meta{};
        std::vector<DonorPlan> donors;
        parseRecipe(row, begin, end, meta, donors);
        if (donors.empty()) continue;
        double v = donors[0].ordinal;
        if (donors.size() == 2) {
          std::string recipe(row.recipe.begin(), row.recipe.end());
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
        data << "[" << double(begin.n) / begin.d << "," << v << ","
             << (pin                                         ? 2
                 : row.state != store::OutputState::Resolved ? 3
                 : donors.size() == 2                        ? 1
                                                             : 0)
             << "," << row.frame << "]";
      }
    }
    data << "]);'ok'";
    storage::script(in, data.str());
  });
}
