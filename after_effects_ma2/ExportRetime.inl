// Motion Align 2 Engine (SamplingValue) to the plug-in-made Retimer's Interpolator
// (1 RIFE, 2 GIMM-VFI, 3 BiM-VFI). 0 = the Retimer's Interpolator stays as it is
// (Automatic, RIFE CPU, Whole Frames, FFmpeg).
int retimerInterpolatorFor(int sampling) {
  return sampling == ma2::kSamplingRifeCuda ? 1 : sampling == ma2::kSamplingGimm ? 2 : sampling == ma2::kSamplingBim ? 3 : 0;
}
// The only substituted script values are integers or finite numbers from the
// saved mapping.
void exportRetime(PF_InData *in, const UiIdentity &ui,
                  const std::string &text, bool updateExisting) {
  if (!ui.valid)
    refuse("Open Motion Align's Effect Controls first.");
  if (text.empty())
    refuse("Analyze before creating a retimer.");
  auto manifest = store::parseManifest(text);
  int model = 0;  // Retimer Interpolator: 1 RIFE, 2 GIMM-VFI, 3 BiM-VFI, 0 unchanged
  for (const auto &setting : manifest.snapshot.settings)
    if (setting.first == "sampling" && setting.second.size() == 1) {
      const int sampling = setting.second[0] - '0';
      model = retimerInterpolatorFor(sampling);
    }
  std::ostringstream times, values;
  times.imbue(std::locale::classic());
  values.imbue(std::locale::classic());
  times.precision(17);
  values.precision(17);
  Q duration{};
  int count = 0;
  // Record v3 (the new modes): only the rows whose recipe carries a key= line become Retimer keys, with the AE media
  // frame number written there. Any other record takes the path below, unchanged.
  bool hasKeys = false;
  for (const auto &rec : manifest.snapshot.outputs)
    if (std::string(rec.recipe.begin(), rec.recipe.end()).find("\nkey=") != std::string::npos)
      hasKeys = true;
  for (auto &rec : manifest.snapshot.outputs) {
    Q start{}, end{};
    ma::FrameMeta meta{};
    std::vector<DonorPlan> donors;
    parseRecipe(rec, start, end, meta, donors);
    if (donors.empty() || donors.size() > 2 || start.d <= 0 ||
        donors.front().frameDuration.n <= 0)
      refuse("Damaged timing record.");
    std::string recipe(rec.recipe.begin(), rec.recipe.end());
    double value = 0;
    if (hasKeys) {
      duration = donors.front().frameDuration;
      const auto pos = recipe.find("\nkey=");
      if (pos == std::string::npos)
        continue;  // not a key row
      std::istringstream keyText(recipe.substr(pos + 5));
      keyText.imbue(std::locale::classic());
      if (!(keyText >> value) || !std::isfinite(value) || value < 0)
        refuse("Damaged timing record.");
    } else {
      double fraction = 0;
      if (donors.size() == 2) {
        auto pos = recipe.find("\nfraction=");
        if (pos == std::string::npos)
          refuse("Analyze again to save exact timing for export.");
        fraction = std::stod(recipe.substr(pos + 10));
        if (!(fraction >= 0 && fraction <= 1))
          refuse("Invalid saved Source fraction.");
      }
      duration = donors.front().frameDuration;
      value = double(donors.front().ordinal) * (1 - fraction) +
              double(donors.back().ordinal) * fraction;
    }
    if (count++) {
      times << ',';
      values << ',';
    }
    times << double(start.n) / start.d;
    values << value;
  }
  if (!count)
    refuse("No saved timing.");
  SuiteRef<AEGP_UtilitySuite6> util(in->pica_basicP, kAEGPUtilitySuite,
                                    kAEGPUtilitySuiteVersion6);
  SuiteRef<AEGP_EffectSuite5> effects(in->pica_basicP, kAEGPEffectSuite,
                                      kAEGPEffectSuiteVersion5);
  SuiteRef<AEGP_MemorySuite1> memory(in->pica_basicP, kAEGPMemorySuite,
                                     kAEGPMemorySuiteVersion1);
  if (!util || !effects || !memory)
    refuse("Missing AE scripting services");
  auto re = reacquire(in->pica_basicP, ui);
  effects->AEGP_DisposeEffect(re.effect);
  std::ostringstream js;
  js.imbue(std::locale::classic());
  js << "(function(){var l=app.project.layerByID(" << ui.layerId
     << "),idx=" << re.index + 1 << ",comp=" << ui.compItemId << ";"
     << "var t=[" << times.str() << "],v=[" << values.str()
     << "],rate=" << duration.d << "/" << duration.n
     << ",model=" << model << ",upd=" << (updateExisting ? "true" : "false") << ";"
     << R"JS(
 if(!l||l.containingComp.id!==comp||l.locked)throw Error("Check the Source layer");
 var fx=l.property("ADBE Effect Parade"),name="Shiftloom RIFE Retimer",maName="Shiftloom Motion Align 2",own=")JS" << kOwnRetimerName << R"JS(";
 function findOwn(){for(var i=1;i<=fx.numProperties;i++){var e=fx(i);if(e.matchName===name&&e.name===own)return e;}return null;}
 function findMa(){for(var i=1;i<=fx.numProperties;i++){if(fx(i).matchName===maName)return fx(i);}return null;}
 if(fx(idx).matchName!==maName)throw Error("Missing Retimer");
 var existing=findOwn(),reuse=!!existing&&upd;
 if(!existing&&!fx.canAddProperty(name))throw Error("Missing Retimer");
 app.beginUndoGroup(reuse?"Update Retimer from analysis":existing?"Enable Retimer":"Create Retimer");
 var added=0;
 try{
  if(existing&&!upd){
   existing.enabled=true;
   var m0=findMa();if(m0)m0.enabled=false;
   return "OK";
  }
  if(reuse){
   var r=existing;
   while(r(3).numKeys)r(3).removeKey(1);
   r.enabled=true;
   r(1).setValue(2);r(4).setValue(rate);if(model&&r.numProperties>=8)r(8).setValue(model);r(3).setValuesAtTimes(t,v);
   if(r(3).numKeys!==t.length)throw Error("Incomplete Source timing");
   var timing0=r(3),linear0=KeyframeInterpolationType.LINEAR;
   for(var k0=1;k0<=timing0.numKeys;k0++)timing0.setInterpolationTypeAtKey(k0,linear0,linear0);
   var m1=findMa();if(m1)m1.enabled=false;
   return "OK";
  }
  var r=fx.addProperty(name);added=r.propertyIndex;r.name=own;
  r(1).setValue(2);r(4).setValue(rate);if(model&&r.numProperties>=8)r(8).setValue(model);r(3).setValuesAtTimes(t,v);
  if(r(3).numKeys!==t.length)throw Error("Incomplete Source timing");
  var timing=r(3),linear=KeyframeInterpolationType.LINEAR;
  for(var k=1;k<=timing.numKeys;k++)timing.setInterpolationTypeAtKey(k,linear,linear);
  r.moveTo(idx);added=idx;
  var m2=findMa();if(m2)m2.enabled=false;
 }catch(e){if(added)fx(added).remove();throw e;}finally{app.endUndoGroup();}
 return "OK";})()
)JS";
  AEGP_MemHandle err = nullptr;
  auto code = util->AEGP_ExecuteScript(g_pluginId, js.str().c_str(), FALSE,
                                       nullptr, &err);
  bool failed = code != A_Err_NONE;
  if (err) {
    AEGP_MemSize size = 0;
    failed = failed ||
             memory->AEGP_GetMemHandleSize(err, &size) != A_Err_NONE ||
             size > 1;
  }
  if (err)
    memory->AEGP_FreeMemHandle(err);
  if (failed)
    refuse("AE could not create the retimer. Check the installed effect and "
           "unlock Source.");
}
