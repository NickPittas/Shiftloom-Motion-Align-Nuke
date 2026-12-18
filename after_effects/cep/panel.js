(function () {
"use strict";
const $ = id => document.getElementById(id);
const host = window.__adobe_cep__;
const palette = ["#50dcca", "#79b4ff", "#ffb947", "#ff7587"];
let checking = false, applyTimer = null;
let tab = 0, state = {}, points = [], start = 0, end = 1, locked = false;
let kept = "";
function message(text, error = false) {
  $("status").textContent = text;
  $("status").classList.toggle("error", error);
}
function options(id, entries, value) {
  const box = $(id);
  box.length = 0;
  entries.forEach(([key, title]) => box.add(new Option(title, key)));
  box.value = value;
}
// Engine memory warning. mem: free MiB of the NVIDIA card; null = unknown or ambiguous (nothing red); -1 = no card.
const RED = "#ff6b6b", WARN = "Not enough graphics memory for ";
let mem = null, rife, lastKey = "", lastLayer, lastTab, lastEngine;
function freeMib(cb) {
  let done = false, pid = -1, out = "", guard = null;
  function settle(value) {
    if (done) return;
    done = true;
    clearTimeout(guard);
    cb(value);
  }
  function parse() {
    const lines = out.split(/\r?\n/).map(line => line.trim()).filter(Boolean);
    if (!lines.length || !lines.every(line => /^\d+$/.test(line))) return null;
    return lines.length === 1 ? Number(lines[0]) : null;
  }
  try {
    const proc = window.cep.process;
    if (!state.smi) return settle(null);
    const made = proc.createProcess(state.smi, "--query-gpu=memory.free", "--format=csv,noheader,nounits");
    // A missing nvidia-smi.exe is the only way to see "no card": onquit carries no exit code.
    if (made.err !== 0) return settle(made.err === 3 || made.err === 8 ? -1 : null);
    pid = made.data;
    guard = setTimeout(() => {
      try { proc.terminate(pid); } catch (e) {}
      settle(null);
    }, 5000);
    proc.stdout(pid, text => { out += text; });
    proc.onquit(pid, () => setTimeout(() => settle(parse()), 150));
  } catch (e) { settle(null); }
}
function rifeReserveGib() {
  if (rife === undefined) {
    rife = null;
    try {
      const file = window.cep.fs.readFile(state.runtime + "\\rife-profiles\\cuda.json");
      if (!file.err) {
        const bytes = Number(JSON.parse(file.data).reserve_bytes);
        if (Number.isFinite(bytes)) rife = bytes / 1024 ** 3;
      }
    } catch (e) {}
  }
  return rife;
}
function needGib(name, w, h) {
  // Fits through the measured peak-reserved points; same padding and tile rule as vfi_worker.py (identical to native.py).
  if (name === "GIMM-VFI") {
    const pad = 32;
    return 5.40 + 0.42 * (Math.ceil(w / pad) * pad) * (Math.ceil(h / pad) * pad) / 1e6;
  }
  if (name === "BiM-VFI") {
    const pad = 128, pw = Math.ceil(w / pad) * pad, ph = Math.ceil(h / pad) * pad;
    let n = 1;
    while (n * n * (1920 * 1152) < pw * ph) n++;
    const mpx = pw * ph / 1e6;
    return n === 1 ? 3.92 * mpx : 0.73 + 2.40 * mpx;
  }
  if (name === "RIFE CUDA") return rifeReserveGib();
  return null;
}
function isRed(name, w, h, free) {
  if (!["GIMM-VFI", "BiM-VFI", "RIFE CUDA"].includes(name)) return false;
  if (free === null || free === undefined) return false;
  if (free < 0) return true;
  const need = w > 0 && h > 0 ? needGib(name, w, h) : name === "RIFE CUDA" ? rifeReserveGib() : null;
  if (need === null) return false;
  return free / 1024 < need * (name === "RIFE CUDA" ? 1.0 : 1.05);
}
function engineName() {
  const option = $("engine").selectedOptions[0];
  return option ? option.text : "";
}
function engineRed(name) { return isRed(name, state.width, state.height, mem); }
function paint() {
  let selected = false;
  for (const option of $("engine").options) {
    const red = engineRed(option.text);
    option.style.color = red ? RED : "#e3eaf0";
    if (red && option.selected) selected = true;
  }
  $("engine").style.color = selected ? RED : "";
}
function measure(then) {
  freeMib(value => {
    try { mem = value; rife = undefined; paint(); } finally { if (then) then(); }
  });
}
function visibility() {
  // Analysis (T14d): the saved entry names the mode it uses; the mask controls exist only for Custom Mask.
  const mode = Number($("analysis").value);
  // Hold applies only in Face or Lips. Use saved settings shows the mode it derives in the Saved label.
  const faceLips = mode === 1 ? ["Face", "Lips"].includes(state.savedLabel) : mode === 4 || mode === 5;
  $("holdRow").hidden = tab !== 0 || !faceLips;
  $("hold").disabled = !faceLips;
  $("at").disabled = !faceLips || !$("hold").checked;
  $("engine").disabled = tab === 0 && $("whole").checked;
  $("analysisSaved").hidden = tab !== 0 || mode !== 1;
  $("maskRow").hidden = tab !== 0 || mode !== 6;
  // Line up by body tracking: General, Custom Mask, or a saved entry that derives General.
  $("lineUp").disabled = !(mode === 2 || mode === 6 || (mode === 1 && state.savedLabel === "General"));
}
function selectTab(index) {
  tab = index;
  document.querySelectorAll("[data-tabs]").forEach(el => el.hidden = !el.dataset.tabs.includes(String(tab)));
  document.querySelectorAll("[data-tab]").forEach(el => el.setAttribute("aria-pressed", Number(el.dataset.tab) === tab));
  const engines = tab === 0 ? ["Automatic","RIFE CPU","RIFE CUDA","Whole frames","FFmpeg","GIMM-VFI","BiM-VFI"] : ["FFmpeg","RIFE CPU","RIFE CUDA","GIMM-VFI","BiM-VFI"];
  options("engine", engines.map((name,i) => [i+1,name]),3);
  $("cutsLabel").textContent = tab === 0 ? "Detect cuts" : "Protect cuts";
  $("title").textContent = ["Mapping","Repair markers","Timing"][tab];
  $("legend").textContent = "";
  const labels = [["Direct","Interpolated","Manual","Uncertain"],["Repaired","", "Marker","Unresolved"],["Direct","Interpolated","Repair"]];
  labels[tab].forEach(text => {
    const span = document.createElement("span");
    span.textContent = text;
    span.hidden = !text;
    $("legend").appendChild(span);
  });
  visibility();
  paint();
}
function draw() {
  const canvas = $("graph"), w = canvas.clientWidth, h = canvas.clientHeight;
  const dpi = window.devicePixelRatio || 1;
  canvas.width = w*dpi; canvas.height = h*dpi;
  const g = canvas.getContext("2d");
  g.scale(dpi,dpi);
  let min = Infinity, max = -Infinity;
  start = state.start || 0; end = state.end || 1;
  for (const [t,v] of points) {
    min = Math.min(min,v); max = Math.max(max,v);
    start = Math.min(t,start); end = Math.max(t,end);
  }
  const x = t => 6+(w-12)*(t-start)/Math.max(1e-8,end-start);
  const y = v => 8+(h-54)*(max-v)/Math.max(1,max-min);
  g.fillStyle = "#273139";
  for (let k=0;k<5;k++) g.fillRect(6,8+k*(h-54)/4,w-12,1);
  if (!state.fd) return;
  g.font = "11px Segoe UI";g.fillStyle = "#a3b2be";
  for(let i=0;i<5;i++){
    const t=start+(end-start)*i/4;
    g.textAlign=i===0?"left":i===4?"right":"center";
    g.fillText(Math.round(t/state.fd), x(t),h-3);
  }
  let last;
  for (const point of points) {
    const [t,v,kind] = point;
    g.fillStyle = g.strokeStyle = palette[kind];
    if (last && tab!==1) {
      g.lineWidth=1.6;g.beginPath();g.moveTo(x(last[0]),y(last[1]));g.lineTo(x(t),y(v));g.stroke();
    }
    const size = tab===1?6:3;
    g.fillRect(x(t)-size/2,y(v)-size/2,size,size);
    g.fillRect(x(t)-1,h-34,2,14);
    last = point;
  }
  if(state.time>=start && state.time<=end){
    const u=x(state.time);
    g.fillStyle="#eff8ff";g.fillRect(u,2,1,h-19);
    g.beginPath();g.moveTo(u-5,0);g.lineTo(u+5,0);g.lineTo(u,7);g.fill();
  }
}
function sample(t, commit) {
  if(!state.fd)return;
  const nearest=points.reduce((best,p)=>!best||Math.abs(p[0]-t)<Math.abs(best[0]-t)?p:best,null);
  let text="Frame "+Math.round(t/state.fd);
  if(nearest&&Math.abs(nearest[0]-t)<=state.fd){
    const [,v,kind,target]=nearest;
    if(tab===1) text+="   ·   "+["Repaired","","Marker","Unresolved"][kind];
    else {
      text+=(tab===0&&target!==undefined?"   ·   Target "+target:"")+"   →   Source "+Number(v.toFixed(4));
      if(tab===2&&kind===2){
        text+="   ·   "+(nearest[4]?"Auto ":"")+Number(target.toFixed(3))+"%";
        if(commit||t===state.time&&document.activeElement!==$("mix"))$("mix").value=Number(target.toFixed(6));
      }
      if(commit&&tab===0){$("pinTarget").value=target;$("pinSource").value=Math.round(v);}
      if(commit&&tab===2)$("position").value=Number(v.toFixed(6));
    }
  }
  $("sample").textContent=text;
}
function render(data,action) {
  state=data;
  if(data.tab!==undefined&&data.tab!==tab)selectTab(data.tab);
  $("layer").textContent=data.name||"Select a footage layer";
  if(data.name) {
    if(data.targets) options("target",[[0,"Choose Target"],...data.targets],data.target);
    if(data.analysis!==undefined){
      const modes=[[1,"Use saved settings"],[2,"General"],[3,"People"],[4,"Face"],[5,"Lips"],[6,"Custom Mask"]];
      // The saved entry is offered only on older projects, while its analysis-set flag is still off.
      options("analysis",data.analysisSet===false?modes:modes.slice(1),data.analysis);
      options("maskLayer",[[0,"Choose a mask layer"],...(data.maskLayers||[])],data.maskLayer);
      options("maskChannel",[[1,"Alpha"],[2,"Luma"]],data.maskChannel);
      $("analysisSaved").textContent=data.savedLabel?"Saved: "+data.savedLabel:"";
    }
    for(const id of ["engine","interp","at","speed","position","fps","left","right"])
      if(data[id]!==undefined)$(id).value=data[id];
    // A plug-in-made Retimer follows the Engine choice; a Retimer added by hand does not.
    $("retimerUses").textContent=data.retimerOwn?"Retimer: "+(["RIFE","GIMM-VFI","BiM-VFI"][data.interp-1]||""):"";
    for(const id of ["cuts","whole","hold","lineUp"])$(id).checked=!!data[id];
    $("pins").textContent=(data.pins||[]).map(([a,b])=>a+" → "+b).join("    ·    ")||"No manual matches";
    visibility();
  }
  points=data.rows||[];
  if(tab===1){
    const markers=data.markers||[];
    $("count").textContent=markers.length+" marked · "+points.length+" saved";
    points=markers.map(t=>[t,0,2]).concat(points.map(([t,ok])=>[t,1,ok?0:3]));
  }else if(tab===0){
    $("count").textContent=points.length+" saved · "+points.filter(p=>p[2]===1).length+" interpolated";
  }else $("count").textContent=data.mode?["Speed","Source frame","Repair spans","FPS"][data.mode-1]+" · "+data.keys+" keys":"";
  draw();
  $("sample").textContent="Select a footage layer with a Shiftloom effect";
  sample(data.time,false);
  // A failed action's error stays until the next action or a layer change; refresh renders keep it.
  if(data.error&&action!=="inspect")kept=data.error;
  else if(data.layer!==lastLayer)kept="";
  if(action==="inspect"&&!data.error&&!data.notice&&kept)message(kept,true);
  else message(data.error||data.notice||data.message||"Ready",!!data.error);
  paint();
  if(data.name){
    // An effect-menu pick on the same layer reaches the status line; errors, notices and finished actions stay.
    if(action==="engine"&&!data.error&&!data.notice&&engineRed(engineName()))message(WARN+engineName()+".");
    if(action==="inspect"&&!data.error&&!data.notice&&data.layer===lastLayer&&data.tab===lastTab&&lastEngine!==undefined&&data.engine!==lastEngine){
      const name=engineName();
      if(engineRed(name))message(WARN+name+".");
    }
    lastLayer=data.layer;lastTab=data.tab;lastEngine=data.engine;
    const key=data.layer+":"+data.width+"x"+data.height;
    if(data.layer!==undefined&&key!==lastKey){lastKey=key;measure();}
  }
}
function number(id){
  const field=$(id);
  if(!field.value.trim()||!Number.isFinite(Number(field.value))||Math.abs(Number(field.value))>1000000)
    throw Error("Enter a valid number for "+field.parentElement.textContent.trim()+".");
  return Number(field.value);
}
// Retimer status: one machine-wide file, "busy <engine> <frame>" or "idle", written by the Retimer around each frame it computes.
let interpolating = false, savedText = "", savedError = false, shownText = "";
function endInterpolating() {
  if (!interpolating) return;
  interpolating = false;
  $("monitor").hidden = true;
  $("cancel").hidden = false;
  $("percent").hidden = false;
  if ($("status").textContent === shownText) message(savedText, savedError);
}
function showInterpolating(engine, frame) {
  const text = "Interpolating frame " + frame + " · " + engine;
  if (!interpolating) {
    interpolating = true;
    savedText = $("status").textContent;
    savedError = $("status").classList.contains("error");
    $("monitor").hidden = false;
    $("cancel").hidden = true;
    $("percent").hidden = true;
    $("monitor").querySelector("progress").removeAttribute("value");
  }
  shownText = text;
  message(text);
}
function pollRetimerStatus() {
  if (document.hidden || locked || !state.retimer || !state.retimerStatus || !window.cep || !window.cep.fs) return endInterpolating();
  const result = window.cep.fs.readFile(state.retimerStatus);
  if (result.err || !result.data) return;
  const parts = result.data.trim().split(/\s+/);
  if (parts[0] === "idle") return endInterpolating();
  if (parts[0] !== "busy" || parts.length < 3 || !/^\d+(\.\d+)?$/.test(parts[parts.length - 1])) return;
  showInterpolating(parts.slice(1, -1).join(" "), parts[parts.length - 1]);
}
function progress(n){
  interpolating = false;
  $("cancel").hidden = false;
  $("percent").hidden = false;
  $("monitor").hidden=false;
  $("percent").textContent=n+"%";
  $("monitor").querySelector("progress").value=n;
}
function cancelApply(){
  clearTimeout(applyTimer);
  applyTimer=null;
}
function invoke(action,time){
  if(locked||seeking||pointer!==null)return;
  cancelApply();
  if(action!=="inspect")kept="";
  if(!host)return message("Open Shiftloom in After Effects.",true);
  const input={time};
  try{
    if(["analyse","apply","generate","extend"].includes(action)){
      input.target=number("target"); input.engine=number("engine");
      for(const id of ["cuts","whole","hold","lineUp"])input[id]=$(id).checked;
      if(tab===0&&input.hold)input.at=number("at");
      if(tab===0&&["analyse","apply"].includes(action)){
        // Analysis mode and mask picker; the bridge validates them against the live effect.
        const mode=Number($("analysis").value);
        if(!(mode>=1&&mode<=6))throw Error("Select a layer with Motion Align 2 first.");
        input.analysis=mode;input.maskLayer=Number($("maskLayer").value);input.maskChannel=Number($("maskChannel").value);
      }
    }
    if(action==="pin"||action==="unpin"){
      input.pinTarget=number("pinTarget");
      if(action==="pin")input.pinSource=number("pinSource");
    }
    if(action==="engine")input.engine=number("engine");
    if(action==="interp")input.value=number("interp");
    if(action==="mix")input.value=number("mix");
    if(action==="span"){input.left=number("left");input.right=number("right");}
    if(["speed","fps","key"].includes(action))input.value=number(action==="key"?"position":action);
  }catch(e){return message(e.message,true);}
  locked=true;endInterpolating();$("controls").disabled=true;
  const bridge="$.global.shiftloomDock";
  let monitor=null;
  let shownPicture="";  // the last live picture data shown for this job
  function reply(raw){
    try{
      const data=JSON.parse(raw);
      if(data.busy){
        state.cancelPath=data.cancelPath;
        if(!monitor && data.cancelPath && window.cep && window.cep.fs){
          monitor=setInterval(()=>{
            const result=window.cep.fs.readFile(data.cancelPath+".progress");
            if(!result.err && /^\d{1,3}$/.test(result.data.trim())){
              const n=Number(result.data.trim());
              if(n<=100 && n>$("monitor").querySelector("progress").value)progress(n);
            }
            // The live difference picture (BMP with a 48 byte caption trailer). Its errors never touch the percentage.
            try{
              const picture=window.cep.fs.readFile(data.cancelPath+".difference",window.cep.encoding.Base64);
              if(!picture.err && picture.data && picture.data!==shownPicture){
                shownPicture=picture.data;
                const bytes=picture.data.replace(/[^A-Za-z0-9+\/=]/g,"");  // the host may wrap the text into lines
                const tail=atob(bytes.slice(-68)).slice(-48).trim();
                $("liveImage").src="data:image/bmp;base64,"+bytes;
                $("liveText").textContent=tail.startsWith("Plate")?tail.replace(" - AI "," \u00B7 AI "):"";
                $("live").hidden=false;
              }
            }catch(ignored){}
          },250);
        }
        progress(data.percent);message(data.message+"   ·   Esc to cancel");
        setTimeout(()=>host.evalScript(bridge+".poll()",reply),300);
        return;
      }
      render(data,action);
    }catch(e){message("After Effects could not return the action result. "+String(raw).slice(0,160),true);}
    clearInterval(monitor);
    $("monitor").hidden=true;
    $("live").hidden=true;$("liveImage").removeAttribute("src");$("liveText").textContent="";
    $("controls").disabled=false;$("cancel").disabled=false;locked=false;
  }
  // All arguments are fixed command names, bounded numbers and booleans.
  const go=()=>host.evalScript(bridge+".call("+JSON.stringify(action)+","+tab+","+JSON.stringify(input)+")",reply);
  // Free memory is read right before these start; the run always continues, whatever the reading returns.
  if(["analyse","generate"].includes(action))measure(go);else go();
}
document.querySelectorAll("[data-action]").forEach(el=>el.onclick=()=>invoke(el.dataset.action));
document.querySelectorAll("[data-tab]").forEach(el=>el.onclick=()=>{
  if(locked||seeking||pointer!==null)return;
  cancelApply();
  selectTab(Number(el.dataset.tab));invoke("inspect");
});
// Controls write to the effect as soon as they change: Engine and Interpolator at once, the rest after a short pause.
const autoApply=["target","analysis","maskLayer","maskChannel","cuts","whole","hold","lineUp","at"];
$("controls").onchange=e=>{
  visibility();
  const id=e&&e.target&&e.target.id;
  if(id==="engine"){
    const name=engineName();
    paint();
    if(engineRed(name))message(WARN+name+".");
    else if($("status").textContent.startsWith(WARN))message("Ready");
    invoke("engine");
  }else if(id==="interp")invoke("interp");
  else if(autoApply.includes(id)){
    cancelApply();
    if(locked)return;
    if(tab===0&&Number($("analysis").value)===6&&Number($("maskLayer").value)===0)return message("Choose a mask layer.");
    applyTimer=setTimeout(()=>{applyTimer=null;invoke("apply");},400);
  }
};
// An Effect Controls pick only reaches the dock when no field here keeps focus.
window.onblur=()=>{const a=document.activeElement;if(a&&a.matches("input,select"))a.blur();};
$("cancel").onclick=()=>{
  if(!state.cancelPath||!window.cep||!window.cep.fs||window.cep.fs.writeFile(state.cancelPath,"cancel").err)
    return message("Press Escape in After Effects to cancel.",true);
  $("cancel").disabled=true;message("Cancelling…");
};
const graph=$("graph");
function graphTime(event){
  const rect=graph.getBoundingClientRect();
  return start+(end-start)*Math.max(0,Math.min(1,(event.clientX-rect.left-6)/(rect.width-12)));
}
// Keep a single host seek in flight. A slow preview never queues a trail
// of intermediate frames ahead of the pointer's most recent position.
let pointer=null, seeking=false, pendingTime=null;
function seek(time){
  if(!host||locked||!state.fd||!state.layer||!Number.isFinite(time))return;
  pendingTime=Math.round(Math.max(start,Math.min(end,time))/state.fd)*state.fd;
  state.time=pendingTime;
  draw();sample(state.time,false);
  if(seeking)return;
  seeking=true;
  const sent=pendingTime;
  pendingTime=null;
  host.evalScript("$.global.shiftloomDock.seek("+state.comp+","+state.layer+","+sent+")",raw=>{
    seeking=false;
    const actual=Number(raw);
    if(!raw||!Number.isFinite(actual)){
      pendingTime=null;pointer=null;
      message(raw||"After Effects could not move the playhead.",true);
      return;
    }
    if(pendingTime!==null && pendingTime!==sent)return seek(pendingTime);
    pendingTime=null;
    state.time=actual;draw();sample(actual,pointer===null);
  });
}
graph.onpointerdown=e=>{
  if(e.button!==0||pointer!==null||locked||!state.fd)return;
  e.preventDefault();graph.focus();
  pointer=e.pointerId;graph.setPointerCapture(pointer);
  seek(graphTime(e));
};
graph.onpointermove=e=>{
  if(e.pointerId===pointer)seek(graphTime(e));
  else if(pointer===null)sample(graphTime(e),false);
};
graph.onpointerup=e=>{
  if(e.pointerId!==pointer)return;
  pointer=null;
  seek(graphTime(e));
};
graph.onpointercancel=graph.onlostpointercapture=e=>{
  if(e.pointerId===pointer)pointer=null;
};
graph.onpointerleave=()=>{if(pointer===null)sample(state.time,false);};
graph.onkeydown=e=>{
  if(!state.fd||!["ArrowLeft","ArrowRight"].includes(e.key))return;
  e.preventDefault();seek(state.time+(e.key==="ArrowLeft"?-state.fd:state.fd));
};
window.onresize=draw;
selectTab(0);
$("controls").hidden=false;
draw();
if(host) {
  host.addEventListener("com.shiftloom.ae.progress",e=>{
    if(locked&&Number(e.data)>=0)progress(Number(e.data));
  });
  invoke("inspect");
  setInterval(pollRetimerStatus, 400);
  const readyToRefresh=()=>!locked&&!seeking&&pointer===null&&applyTimer===null&&!document.hidden&&state.stamp&&
    !document.activeElement.matches("input,select");
  setInterval(()=>{
    if(checking||!readyToRefresh())return;
    checking=true;
    host.evalScript("$.global.shiftloomDock.stamp()",stamp=>{
      checking=false;
      if(readyToRefresh() && stamp!==state.stamp && /^(none|[0-9]+:[0-9]+:[0-9]+(:[0-9]+)?)$/.test(stamp))
        invoke("inspect");
    });
  },1500);
}
})();
