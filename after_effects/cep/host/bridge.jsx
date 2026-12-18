// AE host adapter. Only selected-layer operations live here. The CEP client owns all rendering.
(function () {
    if ($.global.shiftloomDock && $.global.shiftloomDock.running && $.global.shiftloomDock.running()) return;
    var state={}, job=null, serial=0, events;
    try { events=new ExternalObject("lib:PlugPlugExternalObject"); } catch (e) {}
    function notify(n) {
        if (!events) return;
        try {
            var event=new CSXSEvent();
            event.type="com.shiftloom.ae.progress"; event.data=String(n); event.dispatch();
        } catch (e) {}
    }
    // ExtendScript does not guarantee a global JSON object.
    function encode(x) {
        if(x===null||x===undefined)return "null";
        if(typeof x==="number")return isFinite(x)?String(x):"null";
        if(typeof x==="boolean")return String(x);
        if(typeof x==="string")return '"'+x.replace(/[\\"\x00-\x1f]/g,function(c){
            return "\\u"+("0000"+c.charCodeAt(0).toString(16)).slice(-4);
        })+'"';
        var a=[],i;
        if(x instanceof Array){for(i=0;i<x.length;i++)a.push(encode(x[i]));return "["+a.join(",")+"]";}
        for(i in x)if(x.hasOwnProperty(i))a.push(encode(i)+":"+encode(x[i]));
        return "{"+a.join(",")+"}";
    }
    var ma = "Shiftloom Motion Align 2", fr = "Shiftloom Frame Repair", rt = "Shiftloom RIFE Retimer";
    var rtLabel = "Shiftloom Retimer";
    function selected(){
        var c=app.project.activeItem;
        if(!(c instanceof CompItem)||c.selectedLayers.length!==1)throw Error("Select one Source layer.");
        var l=c.selectedLayers[0];
        if(l.locked||!l.source)throw Error("Select unlocked footage.");
        return l;
    }
    function effect(l,name,create,optional){
        var group=l.property("ADBE Effect Parade"),found=null;
        for(var i=1;i<=group.numProperties;i++)if(group(i).matchName===name){
            if(found)throw Error("Select a layer with one "+name+" effect.");found=group(i);
        }
        if(!found&&create)found=group.addProperty(name);
        if(!found&&!optional)throw Error("Use Add / Connect to apply "+name+".");
        return found;
    }
    // The Retimer the plug-ins make carries this instance name. A Retimer added by hand keeps AE's default name, is an
    // extra effect, and is never adopted, moved, keyed, enabled or disabled by the plug-ins or the panel.
    var ownName="Retimer (Shiftloom)";
    function scan(l,name){
        var g=l.property("ADBE Effect Parade"),a=[],i;
        for(i=1;i<=g.numProperties;i++)if(g(i).matchName===name)a.push(g(i));
        return a;
    }
    // The plug-in-made Retimer; created and named when create is set. Never throws on several Retimers.
    function retimerOf(l,create){
        var all=scan(l,rt),i;
        for(i=0;i<all.length;i++)if(all[i].name===ownName)return all[i];
        if(!create)return null;
        var r=l.property("ADBE Effect Parade").addProperty(rt);
        r.name=ownName;
        // Zero is a saved choice to follow the comp rate, not an unset value.
        if(l.source&&l.source.frameDuration>0)r(4).setValue(1/l.source.frameDuration);
        return r;
    }
    // The Retimer the panel shows: the plug-in-made one, else the only Retimer on the layer (shown only, never adopted).
    function shownRetimer(l){
        var own=retimerOf(l,false);
        if(own)return own;
        var all=scan(l,rt);
        return all.length===1?all[0]:null;
    }
    function needRetimer(l){
        var r=shownRetimer(l);
        if(!r)throw Error("Use Add / Connect to apply "+rtLabel+".");
        return r;
    }
    function pick(l,tab,create,optional){
        if(tab===2){
            var r=shownRetimer(l);
            if(!r&&create){
                r=retimerOf(l,true);
                // On a layer with Motion Align 2 the new Retimer sits directly above it and takes over.
                var m=effect(l,ma,false,true);
                if(m){r.moveTo(m.propertyIndex);r=retimerOf(l,false);r.enabled=true;effect(l,ma).enabled=false;}
            }
            if(!r&&!optional)throw Error("Use Add / Connect to apply "+rtLabel+".");
            return r;
        }
        return effect(l,tab===0?ma:fr,create,optional);
    }
    function has(a,x){for(var i=0;i<a.length;i++)if(a[i]===x)return true;return false;}
    // Which Shiftloom effects the selected layer has, by effect name.
    function present(l){
        var a=[];
        if(effect(l,ma,false,true))a.push(ma);
        if(effect(l,fr,false,true))a.push(fr);
        if(shownRetimer(l))a.push(rt);
        return a;
    }
    // D2: the Retimer Interpolator (1 RIFE, 2 GIMM-VFI, 3 BiM-VFI) an engine maps to; 0 leaves it unchanged.
    // Motion Align 2: 3 RIFE CUDA, 6 GIMM-VFI, 7 BiM-VFI. Frame Repair: 3 RIFE CUDA, 4 GIMM-VFI, 5 BiM-VFI.
    function interpolatorFor(tab,value){
        var m=tab===0?{3:1,6:2,7:3}:{3:1,4:2,5:3};
        return m[value]||0;
    }
    function syncRetimer(l){
        var r=shownRetimer(l);
        state.retimer=false;state.retimerOwn=false;
        if(r&&r.numProperties>=8){
            state.retimer=true;state.retimerOwn=!!retimerOf(l,false);
            state.interp=r(8).value;
        }
    }

    function snapshot(l){
        var c=l.containingComp;
        state.layer=l.id;state.comp=c.id;state.name=l.name;
        state.time=c.time;state.fd=c.frameDuration;
        state.start=Math.max(0,l.inPoint);
        state.end=Math.max(state.start+c.frameDuration,Math.min(l.outPoint,c.duration)-c.frameDuration);
        // Engine memory warning: the Source size the engine interpolates, the nvidia-smi path and the plugin runtime folder.
        var local=$.getenv("LOCALAPPDATA"),root=$.getenv("SystemRoot");
        state.width=l.source?l.source.width:0;state.height=l.source?l.source.height:0;
        state.smi=root?root+"\\System32\\nvidia-smi.exe":"";
        state.runtime=$.getenv("SHIFTLOOM_PLUGIN_RUNTIME")||(local?local+"\\ShiftloomPlugins\\runtime":"");
        // The Retimer writes "busy <engine> <frame>" / "idle" here around each interpolated frame (one file per machine).
        state.retimerStatus=local?local+"\\ShiftloomPlugins\\logs\\retimer-status.txt":"";
    }
    // Motion Align 2 manual-match pairs: pair parameter n (0..23) = enable, Target frame, Source frame of pair k=floor(n/3).
    // The pairs sit in the topic group at index 20. If ExtendScript exposes them nested under that group, use the group's
    // children (1..24); otherwise they are flat siblings at 21..44.
    function pairProp(fx,n){
        var g=fx.property(20);
        if(g&&g.propertyType!==PropertyType.PROPERTY&&g.numProperties>0)return g.property(n+1);
        return fx.property(21+n);
    }
    function settings(l,f){
        var a=state.tab===0, i, k, c=l.containingComp;
        state.engine=f(a?9:1).value;state.cuts=!!f(a?5:7).value;
        if(!a){markers(l);return;}
        state.targets=[];state.target=0;state.pins=[];
        for(i=1;i<=c.numLayers;i++){
            var x=c.layer(i);if(x.id===l.id||!x.hasVideo||!x.source)continue;
            state.targets.push([x.id,i+". "+x.name]);if(i===f(1).value)state.target=x.id;
        }
        state.whole=!!f(6).value;
        // Line up by body tracking: read by name, not index (the Pairs group changes how indexes count). Missing reads false.
        var lineUp=f.property("Line up by body tracking");state.lineUp=!!(lineUp&&lineUp.value);
        state.hold=!!f(10).value;state.at=f(11).value;
        for(k=0;k<8;k++)if(pairProp(f,3*k).value)state.pins.push([pairProp(f,3*k+1).value,pairProp(f,3*k+2).value]);
        // Analysis readback (T14d). Raw 1 is "Use saved settings": it stays selectable only while the analysis-set flag
        // (19) is off. Once the flag is on, the saved entry shows the mode the effect derives for it.
        state.analysisSet=!!f(19).value;state.analysis=f(16).value;state.savedLabel="";
        if(state.analysis===1){
            var followOn=!!f(7).value,lipsOn=f(8).value===2;
            state.savedLabel=followOn?(lipsOn?"Lips":"Face"):"General";
            if(state.analysisSet)state.analysis=followOn?(lipsOn?5:4):2;
        }
        state.maskChannel=f(18).value;state.maskLayer=0;state.maskLayers=[];
        for(i=1;i<=c.numLayers;i++){
            var y=c.layer(i);if(y.id===l.id)continue;
            state.maskLayers.push([y.id,i+". "+y.name]);if(i===f(17).value)state.maskLayer=y.id;
        }
    }
    function markers(l){
        var m=l.property("ADBE Marker");state.markers=[];
        for(var i=1;i<=m.numKeys;i++){
            var t=m.keyTime(i);if(t>=l.inPoint&&t<l.outPoint)state.markers.push(t);
        }
    }
    function targetIndex(l){
        var x=app.project.layerByID(input.target);
        if(!x||!x.source||x.containingComp.id!==l.containingComp.id||x.id===l.id)throw Error("Choose a Target for this Source.");
        return x.index;
    }
    function integer(v){
        if(!isFinite(v)||v!==Math.floor(v)||v<0||v>1000000)throw Error("Enter a non-negative whole frame.");
        return v;
    }
    // Custom Mask layer (T14d): an id from this comp's picker, converted to its index like targetIndex.
    function maskIndex(l){
        var x=input.maskLayer?app.project.layerByID(input.maskLayer):null;
        if(!x||x.containingComp.id!==l.containingComp.id||x.id===l.id)throw Error("Choose a mask layer in this comp.");
        return x.index;
    }
    // Analysis values are the popup numbers: 1 Use saved settings, 2 General, 3 People, 4 Face, 5 Lips, 6 Custom Mask.
    // The dock never writes the Analysis, mask or hold streams (7, 8, 10, 11, 16-19). Analyse and Apply
    // send the wanted values to the native action, which writes them. Mask fields travel only for Custom Mask (else -1);
    // maskStage is -1 because the dock cannot read the layer-parameter stage. Hold fields matter only in Face or Lips.
    function wanted(l){
        var custom=input.analysis===6;
        if(custom)maskIndex(l);
        return {analysis:input.analysis,maskLayer:custom?input.maskLayer:-1,maskStage:-1,maskChannel:custom?input.maskChannel:-1,holdEnabled:input.hold?1:0,holdFrame:input.hold?integer(input.at):0};
    }
    var input;
    function apply(l,f){
        var a=state.tab===0;
        if(a&&input.target){var idx=targetIndex(l);if(f(1).value!==idx)f(1).setValue(idx);}
        // Only changed values are written: each write makes the effect react.
        function put(i,v){if(+f(i).value!==v)f(i).setValue(v);}
        put(a?9:1,input.engine);put(a?5:7,+input.cuts);
        if(a)put(6,+input.whole);
        // Written only when it differs: the stream is hidden in People, Face and Lips, and AE refuses a write to a hidden one.
        // settings() below shows the value the effect really holds.
        if(a){
            var lu=f.property("Line up by body tracking");
            if(lu&&!!lu.value!==!!input.lineUp){try{lu.setValue(input.lineUp?1:0);}catch(ignored){}}
        }
        settings(l,f);
    }
    function queue(l,f,id,targetId,mask){
        // Native actions 5–8 belong to Frame Repair.
        var expected=ma;
        if(id>=5 && id<=8)expected=fr;
        if(f.matchName!==expected)throw Error("Invalid Shiftloom action "+id+" for "+f.matchName+".");
        var cmd=app.findMenuCommandId("Shiftloom Panel Action");
        if(!cmd)throw Error("Install Shiftloom Controls and restart After Effects.");
        var file=new File(Folder.temp.fsName+"/shiftloom-"+new Date().getTime()+"-"+Math.floor(Math.random()*1e9)+".cancel");
        job={serial:++serial,id:id,layer:l.id,comp:l.containingComp.id,match:f.matchName,index:f.propertyIndex,target:targetId||0,file:file,mask:mask||null};
        job.progressFile=new File(file.fsName+".progress");
        state.busy=true;state.cancelPath=file.fsName;state.percent=0;
        state.message=id===6?"Generating repairs…":id===2||id===5?"Analysing…":"Loading…";
        try{app.executeCommand(cmd);app.scheduleTask("if($.global.shiftloomDock)$.global.shiftloomDock.timeout("+serial+")",5000,false);}
        catch(e){job=null;state.busy=false;throw e;}
    }
    function owner(){
        var l=selected();
        if(!job||l.id!==job.layer||l.containingComp.id!==job.comp)throw Error("Selection changed. Try again.");
        return l;
    }
    // Change stamp of the selected layer. AE gives no signal for Effect Controls edits, so the stamp also carries a counter
    // that moves when a signature of the layer's Shiftloom effects changes. The signature reads only the listed value
    // indices (T1: buttons, groups and storage rows carry no value), each effect's enabled flag and position, every
    // Retimer's name, and each property's key count and plain value. A keyed property's value counts only while the
    // playhead has not moved since the previous stamp call, so scrubbing and playback never change the stamp.
    function range(a,b,out){for(var i=a;i<=b;i++)out.push(i);return out;}
    var maIdx=range(21,44,range(16,19,range(3,11,[1])));maIdx.push("Line up by body tracking");
    var frIdx=[1,7],rtIdx=range(1,10,[]);
    function hashText(h,text){
        for(var i=0;i<text.length;i++)h=(h*31+text.charCodeAt(i))>>>0;
        return h;
    }
    function signature(l){
        var g=l.property("ADBE Effect Parade"),hb=7,hk=11,i,j,fx,idx,p,n;
        for(i=1;i<=g.numProperties;i++){
            fx=g(i);
            idx=fx.matchName===ma?maIdx:fx.matchName===fr?frIdx:fx.matchName===rt?rtIdx:null;
            if(!idx)continue;
            hb=hashText(hb,i+"|"+fx.matchName+"|"+(fx.matchName===rt?fx.name:"")+"|"+(fx.enabled?1:0));
            for(j=0;j<idx.length;j++){
                try{
                    p=fx(idx[j]);n=p.numKeys;
                    hb=hashText(hb,idx[j]+":"+n+";");
                    if(n)hk=hashText(hk,idx[j]+"="+String(p.value)+";");
                    else hb=hashText(hb,String(p.value)+";");
                }catch(skip){}
            }
        }
        return {b:hb,k:hk};
    }
    var lastB=null,lastK=null,lastT=-1,changes=0;
    function stamp(){
        var c=app.project.activeItem;
        if(!(c instanceof CompItem)||c.selectedLayers.length!==1)return "none";
        var l=c.selectedLayers[0],sig=null;
        try{sig=signature(l);}catch(skip){}
        if(sig){
            if(lastB===null||sig.b!==lastB||(c.time===lastT&&sig.k!==lastK))changes++;
            lastB=sig.b;lastK=sig.k;lastT=c.time;
        }
        return c.id+":"+l.id+":"+app.project.revision+":"+changes;
    }
    var bridge=$.global.shiftloomDock={
        stamp:function(){return job?"busy":stamp();},
        request:function(){
            if(!job||job.started)return "";
            try{
                var current=effect(owner(),job.match);
                if(current.propertyIndex!==job.index)throw Error("Selection changed. Try again.");
            }catch(e){return "error:"+e.toString();}
            job.started=true;
            var fields=[job.id,job.comp,job.layer,job.index,job.target];
            // Motion Align actions 2 and 10 append maskLayer, maskStage, maskChannel, analysis, holdEnabled, holdFrame (11 numbers). Other actions stay at five.
            if(job.mask)fields.push(job.mask.maskLayer,job.mask.maskStage,job.mask.maskChannel,job.mask.analysis,job.mask.holdEnabled,job.mask.holdFrame);
            return fields.join(",");
        },
        timeout:function(n){if(job&&job.serial===n&&!job.started)this.finish("AE did not receive the panel command.");},

        running:function(){return !!job;},
        // The live difference picture the native action writes beside the progress file (see finish).
        picturePath:function(){return job?job.file.fsName+".difference":"";},
        progress:function(n){
            if(!job||job.file.exists)return "cancel";
            // CEP events can be held until AE returns from the native command.
            // Publish only changed percentages alongside the per-job cancel flag.
            if(state.percent!==n){
                state.percent=n;notify(n);
                var out=job.progressFile;
                try{
                    out.encoding="UTF-8";
                    if(out.open("w"))try{out.write(String(n));}finally{out.close();}
                }catch(ignored){}
            }
            return "ok";
        },
        mapping:function(rows){owner();state.rows=rows;job.result=rows.length?rows.length+" Target frames solved":"Choose Target and press Analyse.";},
        summary:function(text,cancelled){if(job){job.result=text;if(cancelled)job.cancelled=true;}},
        // Warning text from the native action (for example, General used on some frames). Shown on the status line.
        notice:function(text){state.notice=String(text);},
        repairs:function(rows){
            var l=owner();markers(l);state.rows=[];
            var solved=0;
            for(var i=0;i<rows.length;i++){
                if(rows[i][1])solved++;
                state.rows.push([l.startTime+(rows[i].length>2?rows[i][2]:rows[i][0]*l.source.frameDuration),rows[i][1]]);
            }
            job.result=job.result||solved+" repaired · "+(rows.length-solved)+" unresolved";
        },
        finish:function(error){
            if(!job)return;
            try{
                if(error)throw Error(error);
                // A cancelled job still re-reads settings: the dock values were already applied to the effect.
                var l=owner();
                if(!job.cancelled && job.id===3){state.tab=2;readTiming(l,needRetimer(l));}
                else if(job.id===10||job.id===2){var fx=effect(l,ma);if(fx)settings(l,fx);}
                if(job.id===2||job.id===3||job.id===11)syncRetimer(l);
                state.message=job.result||(job.id===3?"Retimer created":job.id===11?"Retimer reset to analysis":"Ready");
            }catch(e){
                state.error=e.toString();
            }
            try{if(job.file.exists)job.file.remove();}catch(ignored){}
            try{if(job.progressFile.exists)job.progressFile.remove();}catch(ignored){}
            try{var picture=new File(job.file.fsName+".difference");if(picture.exists)picture.remove();}catch(ignored){}
            try{var pictureTmp=new File(job.file.fsName+".difference.tmp");if(pictureTmp.exists)pictureTmp.remove();}catch(ignored){}
            job=null;state.busy=false;state.cancelPath=null;state.stamp=stamp();notify(-1);
        },
        poll:function(){return encode(state);},
        seek:function(comp,layer,time){
            try{
                var l=selected(),c=l.containingComp;
                if(job||l.id!==layer||c.id!==comp||state.layer!==layer||state.comp!==comp)
                    throw Error("Selection changed. Try again.");
                c.time=Math.max(0,Math.min(c.duration-c.frameDuration,Math.round(time/c.frameDuration)*c.frameDuration));
                state.time=c.time;
                return String(c.time);
            }catch(e){return e.toString();}
        },
        call:function(action,tab,data){
            if(job)return encode(state);
            input=data;
            var undo=false,prevLayer=state.layer;
            try{
                var inspect=action==="inspect";
                var read=inspect||action==="connect";
                if(read)state={tab:tab,rows:[],stamp:stamp()};
                if(inspect){
                    var comp=app.project.activeItem;
                    if(!(comp instanceof CompItem)||comp.selectedLayers.length!==1){
                        state.message="Select one footage layer.";
                        return encode(state);
                    }
                }
                if(action==="native"){
                    var nc=app.project.activeItem,nonly=null,ndeep,nacc={layers:0,nests:0,ids:[]},nk,ntext;
                    if(!(nc instanceof CompItem)){state.error="Open a composition.";return encode(state);}
                    if(nc.selectedLayers.length){
                        nonly=[];
                        for(nk=0;nk<nc.selectedLayers.length;nk++)nonly[nc.selectedLayers[nk].index]=true;
                    }
                    ndeep=!(nc.usedIn.length>0);
                    nativeWalk(nc,nonly,ndeep,nacc);
                    if(!nacc.layers){state.error="No layer with a Shiftloom effect.";return encode(state);}
                    if(!nonly){
                        ntext="Nothing is selected. Convert all "+pluralOf(nacc.layers,"layer","layers")+" with Shiftloom effects"+
                            (ndeep?", in this comp"+(nacc.nests?" and "+pluralOf(nacc.nests,"precomp","precomps"):""):" in this precomp only")+"?";
                        if(!confirm(ntext,true,"Shiftloom"))return encode(state);
                    }
                    state={tab:tab,rows:[],stamp:stamp()};
                    app.beginUndoGroup("Shiftloom");undo=true;
                    state.error="";state.message="";state.notice="";state.applied=false;
                    nativeCopy(nc,nonly,ndeep);
                    return encode(state);
                }
                var l=selected();
                if(!read&&(tab!==state.tab||state.layer!==l.id||state.comp!==l.containingComp.id))
                    throw Error("Selection changed. Try again.");
                snapshot(l);state.error="";state.message="";state.notice="";state.applied=false;
                if(!inspect){app.beginUndoGroup("Shiftloom");undo=true;}
                if(inspect){
                    // A layer new to the panel opens on a tab whose effect is on it; tab clicks on the same layer stay put.
                    state.present=present(l);
                    var names=[ma,fr,rt];
                    if(prevLayer!==l.id&&state.present.length&&!has(state.present,names[tab])){
                        for(var q=0;q<3;q++)if(has(state.present,names[q])){tab=q;break;}
                        state.tab=tab;
                    }
                }
                var f=pick(l,tab,action==="connect",inspect);
                if(read)syncRetimer(l);
                if(!f){state.message="Click Add / Connect to apply "+[ma,fr,rtLabel][tab]+".";return encode(state);}
                if(read){
                    if(tab===2)readTiming(l,f);
                    else{settings(l,f);queue(l,f,tab===0?1:8);}
                }else if(action==="storage")queue(l,f,tab===0?4:7);
                else if(action==="engine"&&tab<2){
                    // Only the plug-in-made Retimer follows; Mode, keys, fps, enabled state and any hand-added Retimer stay untouched.
                    var ef=tab===0?9:1;
                    if(f(ef).value!==input.engine)f(ef).setValue(input.engine);
                    var own=retimerOf(l,false),model=interpolatorFor(tab,input.engine);
                    if(own&&model&&own.numProperties>=8&&own(8).value!==model)own(8).setValue(model);
                    settings(l,f);syncRetimer(l);
                    state.message="Engine set";
                }else if(action==="interp"&&tab===2){
                    var iv=input.value;
                    if(!(iv===1||iv===2||iv===3))throw Error("Choose an Interpolator.");
                    if(f.numProperties<8)throw Error("Update the Retimer effect for the Interpolator choice.");
                    if(f(8).value!==iv)f(8).setValue(iv);
                    syncRetimer(l);
                }else if(action==="apply"||action==="analyse"||action==="generate"){
                    if(tab===0&&action==="analyse"){targetIndex(l);leaveFPS(l,retimerOf(l,false));}
                    apply(l,f);
                    state.applied=true;state.message="Settings applied";
                    if(action==="generate")queue(l,f,6);
                    else if(action==="analyse"){
                        if(tab===0)queue(l,f,2,input.target,wanted(l));
                        else queue(l,f,5);
                    }
                    else if(action==="apply"&&tab===0)queue(l,f,10,input.target,wanted(l));
                }else if(action==="extend"){extend(l);snapshot(l);}
                else if(action==="export"){
                    // Create Retimer on either tab rewrites the Retimer's Mode, so FPS mode is left first.
                    leaveFPS(l,retimerOf(l,false));
                    if(tab===1)exportRepairs(l);
                    else if(state.rows.length)queue(l,f,3);
                    else{
                        // No analysis yet: a plain Retimer to key by hand.
                        var had=retimerOf(l,false),idx=f.propertyIndex,made=retimerOf(l,true);
                        if(tab===0){
                            if(!had){made.moveTo(idx);made=retimerOf(l,false);}
                            made.enabled=true;effect(l,ma).enabled=false;
                        }
                        state.tab=2;readTiming(l,made);syncRetimer(l);
                        state.message="Retimer added. Edit its Source frame keys or run Analyse for timing.";
                    }
                }
                else if(action==="resetKeys"&&tab===0){leaveFPS(l,retimerOf(l,false));queue(l,f,11);}
                else if(action==="split"&&tab===0)splitLayers(l);
                else if(action==="pin"||action==="unpin"){pin(l,action==="unpin");settings(l,f);}
                else if(action==="mark"||action==="unmark"){changeMarker(l,action==="unmark");markers(l);}
                else if(action==="speed"||action==="key")writeTiming(l,action==="speed"?2:3,input.value);
                else if(action==="fps")setFPS(l);
                else if(action==="mix"||action==="autoMix")setMix(l,f,action==="autoMix");
                else if(action==="span"){setSpan(l);snapshot(l);}
                else if(action==="deleteKey")removeKey(l);
                else throw Error("Unknown Shiftloom command.");
            }catch(e){state.error=e.toString();}
            finally{if(undo)app.endUndoGroup();state.stamp=stamp();}
            return encode(state);
        }
    };
    function extend(l){
        var c=l.containingComp,fx=effect(l,ma),index=targetIndex(l);
        if(fx(1).value!==index)fx(1).setValue(index);
        if(!index||index===l.index)throw Error("Choose a different Target layer.");
        var targetLayer=c.layer(index),end=targetLayer.outPoint,src=l.source;
        if(l.timeRemapEnabled||l.stretch!==100||l.collapseTransformation)
            throw Error("Use 100% stretch with remapping and collapse off on the outer layer.");
        if(l.inPoint>targetLayer.inPoint+0.000001)throw Error("Move Source to cover the start of Target first.");
        if(end>c.duration+0.000001)throw Error("Extend the composition to the Target out-point first.");
        if(end<=l.outPoint+0.000001){state.message="Source already covers Target.";return;}
        if(!src.hasVideo||!(src.frameDuration>0)||src.duration<=0)throw Error("Choose a movie or precomp.");
        var start=l.startTime,first=l.inPoint,last=l.outPoint,fd=src.frameDuration;
        if(first<start-0.000001)throw Error("Source starts before its media.");
        var duration=Math.ceil((end-start)/fd-0.000001)*fd,container=null;
        try{
            container=app.project.items.addComp("Shiftloom Source - "+src.name,src.width,src.height,src.pixelAspect,duration,1/fd);
            container.preserveNestedFrameRate=true;
            var inner=container.layers.add(src);
            inner.startTime=0;
            inner.inPoint=first-start;
            inner.outPoint=Math.min(src.duration,last-start);
            l.replaceSource(container,false);
            l.startTime=start;l.inPoint=first;l.outPoint=end;
            if(Math.abs(l.outPoint-end)>0.000001||Math.abs(l.inPoint-first)>0.000001||
               Math.abs(container.frameDuration-fd)>0.000001||effect(l,ma)(1).value!==index)
                throw Error("AE could not retain the layer timing and Target.");
        }catch(e){
            if(container){
                if(l.source.id===container.id){
                    l.replaceSource(src,false);l.startTime=start;l.inPoint=first;l.outPoint=last;
                }
                if(!container.usedIn.length)container.remove();
            }
            throw e;
        }
        state.message="Source extended to Target. Press Analyse.";
    }
    function changeMarker(l,remove){
        var f=effect(l,fr),m=l.property("ADBE Marker"),t=l.containingComp.time;
        if(t<l.inPoint||t>=l.outPoint)throw Error("Move the playhead inside the layer.");
        var idx=m.numKeys?m.nearestKeyIndex(t):0;
        var found=idx&&Math.abs(m.keyTime(idx)-t)<0.000001;
        if(remove){
            if(!found||m.keyValue(idx).comment!=="Shiftloom repair")throw Error("Select a Shiftloom repair marker.");
            m.removeKey(idx);
        }else{
            if(found)throw Error("This frame already has a marker.");
            m.setValueAtTime(t,new MarkerValue("Shiftloom repair"));
        }

    }
    function pin(l,remove){
        var f=effect(l,ma),t=integer(input.pinTarget),s=remove?0:integer(input.pinSource),slot=-1,k;
        if(t<0||s<0)throw Error("Use non-negative frame numbers.");
        for(k=0;k<8;k++){
            if(pairProp(f,3*k).value&&pairProp(f,3*k+1).value===t){slot=k;break;}
            if(!pairProp(f,3*k).value&&slot<0&&!remove)slot=k;
        }
        if(slot<0)throw Error(remove?"No matching Target frame.":"All eight matches are in use.");
        if(!remove){pairProp(f,3*slot+1).setValue(t);pairProp(f,3*slot+2).setValue(s);}
        pairProp(f,3*slot).setValue(remove?0:1);state.message="Run Analyse to apply matches.";
    }
    function exportRepairs(l){
        var original=effect(l,fr),idx=original.propertyIndex,eng=original(1).value,markers=l.property("ADBE Marker"),fd=l.containingComp.frameDuration;
        if(l.timeRemapEnabled||l.stretch!==100||!(fd>0))throw Error("Use unstretched footage without Time Remap.");
        var runs=[],i,span;
        for(i=1;i<=markers.numKeys;i++){
            var t=markers.keyTime(i);if(t<l.inPoint||t>=l.outPoint)continue;
            var frame=Math.floor((t-l.startTime)/fd+0.000001);
            if(span&&frame<=span[1]+1)span[1]=frame;
            else{span=[frame,frame];runs.push(span);}
        }
        if(!runs.length)throw Error("Analyse or add repair markers first.");
        if((runs[0][0]-1)*fd+l.startTime<l.inPoint-0.000001||(runs[runs.length-1][1]+1)*fd+l.startTime>=l.outPoint)
            throw Error("Each repair needs a good frame on both sides.");
        var had=retimerOf(l,false);
        if(had&&had(1).value===2&&had(3).numKeys)
            throw Error("This layer's Retimer already holds timing. Use it from the Retimer tab.");
        var r=retimerOf(l,true);
        try{
            r(1).setValue(3);r(4).setValue(1/fd);
            var model=interpolatorFor(1,eng);
            if(model&&r.numProperties>=8)r(8).setValue(model);
            for(i=0;i<runs.length;i++)for(var p=5;p<=6;p++){
                var k=r(p).addKey(l.startTime+runs[i][0]*fd);
                r(p).setValueAtKey(k,p===5?runs[i][0]-1:runs[i][1]+1);
                r(p).setInterpolationTypeAtKey(k,KeyframeInterpolationType.HOLD,KeyframeInterpolationType.HOLD);
            }
            var mix=mixProperty(r);
            if(mix)for(i=0;i<runs.length;i++)
                for(var n=runs[i][0];n<=runs[i][1];n++)mixKey(mix,l.startTime+n*fd,-1);
            if(!had)r.moveTo(idx);
            r=retimerOf(l,false);r.enabled=true;effect(l,fr).enabled=false;
        }catch(e){
            if(!had){var bad=retimerOf(l,false);if(bad)bad.remove();}
            throw e;
        }
        state.message="Created "+runs.length+" repair spans.";state.tab=2;readTiming(l,retimerOf(l,false));syncRetimer(l);
    }
    function writeTiming(l,index,value){
        var r=needRetimer(l);
        leaveFPS(l,r);
        var t=l.containingComp.time;
        if(t<l.inPoint||t>=l.outPoint)throw Error("Move the playhead inside the layer.");
        if(r(index).expressionEnabled)throw Error("Disable the expression first.");
        if(index===3||r(index).numKeys)r(index).setValueAtTime(t,value);
        else r(index).setValue(value);
        r(1).setValue(index-1);readTiming(l,r);
    }
    // Twin of conformFPS in after_effects_fr/RetimeAE.inl; keep the two word for word.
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
        // In first, out last: AE moves the out point whenever a script sets the in point.
        l.inPoint=from;
        l.outPoint=from+Math.max(1,Math.round(len*k1/fd))*fd;
        return n;
    }
    // Leaving FPS mode gives the layer its own length back. Applied FPS (parameter 10) above 0 means FPS mode is in use.
    function leaveFPS(l,r){
        if(r&&r.numProperties>=10&&r(10).value>0){
            conformFPS(l,r(10).value,0);
            r(10).setValue(0);
            // A cancelled Analyse must not leave the slow picture of FPS mode on a clip that has its own length back.
            if(r(1).value===4)r(1).setValue(r(3).numKeys?2:1);
        }
    }
    function setFPS(l){
        var r=needRetimer(l),v=input.value;
        if(v<0||v>1000)throw Error("Use 0 for the clip's own rate or a number up to 1000.");
        if(r.numProperties<10)throw Error("Update the Retimer effect for the FPS mode.");
        if(r(4).expressionEnabled)throw Error("Disable the rate expression first.");
        var n=conformFPS(l,r(10).value,v);
        if(r(4).numKeys)r(4).setValueAtTime(l.containingComp.time,n);else r(4).setValue(n);
        r(10).setValue(v>0?v:n);
        r(9).setValue(v);
        r(1).setValue(4);
        snapshot(l);readTiming(l,r);
        if(l.outPoint>l.containingComp.duration+0.000001)state.message+=" · the clip now ends after the comp";
    }
    // Split layers: cuts the analysed layer into plain clips (matching sections) and Retimer-only layers (gaps) at the same
    // comp frames. The original stays at the bottom, switched off. An error removes every layer made so far.
    function dropEffects(layer,own){
        var g=layer.property("ADBE Effect Parade"),i;
        for(i=g.numProperties;i>=1;i--){
            if(g(i).matchName===ma||(own&&g(i).matchName===rt&&g(i).name===ownName))g(i).remove();
        }
    }
    function pluralOf(n,one,many){return n+" "+(n===1?one:many);}
    function splitLayers(l){
        var r=retimerOf(l,false);
        if(!r||r.numProperties<4||r(1).value!==2||!(r(3).numKeys>0)||!(r(4).value>0))throw Error("Analyse first.");
        if(l.timeRemapEnabled||l.stretch!==100)throw Error("Turn Time Remapping off and set Stretch to 100% first.");
        var c=l.containingComp,fd=c.frameDuration,rate=r(4).value;
        var first=Math.round(Math.max(0,l.inPoint)/fd),end=Math.round(Math.min(l.outPoint,c.duration)/fd);
        if(end<=first)throw Error("Analyse first.");
        var kf=[],kv=[],k,nk=r(3).numKeys;
        for(k=1;k<=nk;k++){kf.push(Math.round(r(3).keyTime(k)/fd));kv.push(r(3).keyValue(k));}
        function whole(x){return Math.abs(x-Math.round(x))<1e-3;}
        // Plain value of a comp frame, or -1 for a gap frame.
        function plainAt(f){
            var i;
            for(i=0;i<nk;i++){
                if(kf[i]===f)return whole(kv[i])?Math.round(kv[i]):-1;
                if(i+1<nk&&kf[i]<f&&f<kf[i+1]){
                    if(whole(kv[i])&&whole(kv[i+1])&&Math.abs((kv[i+1]-kv[i])-(kf[i+1]-kf[i]))<1e-3)
                        return Math.round(kv[i])+(f-kf[i]);
                    return -1;
                }
            }
            return -1;
        }
        var secs=[],f,v,s=null,plain=0,gaps=0;
        for(f=first;f<end;f++){
            v=plainAt(f);
            if(s&&((v>=0&&s.plain&&v===s.v2+1)||(v<0&&!s.plain))){s.f2=f;if(v>=0)s.v2=v;}
            else{s={plain:v>=0,f1:f,f2:f,v1:v,v2:v};secs.push(s);}
        }
        var was=l.enabled,made=[],i;
        function copyOf(base){var d=base.duplicate();made.push(d);d.enabled=true;return d;}
        try{
            var gapBase=copyOf(l);dropEffects(gapBase,false);
            var plainBase=copyOf(gapBase);dropEffects(plainBase,true);
            for(i=0;i<secs.length;i++){
                s=secs[i];
                var p=copyOf(s.plain?plainBase:gapBase);
                if(s.plain){
                    plain++;
                    p.frameBlendingType=FrameBlendingType.NO_FRAME_BLEND;
                    p.timeRemapEnabled=true;
                    var tr=p.property("ADBE Time Remapping"),t1=s.f1*fd,t2=s.f2*fd;
                    tr.setValueAtTime(t1,(s.v1+0.5)/rate);
                    if(s.f2>s.f1)tr.setValueAtTime(t2,(s.v2+0.5)/rate);
                    for(k=tr.numKeys;k>=1;k--){
                        if(Math.abs(tr.keyTime(k)-t1)>fd*0.01&&!(s.f2>s.f1&&Math.abs(tr.keyTime(k)-t2)<=fd*0.01))tr.removeKey(k);
                    }
                    for(k=1;k<=tr.numKeys;k++)tr.setInterpolationTypeAtKey(k,KeyframeInterpolationType.LINEAR,KeyframeInterpolationType.LINEAR);
                }else{
                    gaps++;
                    var gr=retimerOf(p,false);
                    if(gr&&!gr.enabled)gr.enabled=true;
                }
                // In first, out last: AE moves the out point whenever a script sets the in point.
                p.inPoint=s.f1*fd;
                p.outPoint=(s.f2+1)*fd;
                var a=s.f1-first+1,b=s.f2-first+1;
                p.name=l.name+" "+(a===b?a:a+"-"+b)+(s.plain?"":" Retimer");
                // Each later piece goes directly above the original, below the earlier ones.
                p.moveBefore(l);
            }
            plainBase.remove();gapBase.remove();
            made.splice(0,2);
            for(i=0;i<made.length;i++)made[i].selected=false;
            l.enabled=false;l.selected=true;
        }catch(e){
            for(i=made.length-1;i>=0;i--){try{made[i].remove();}catch(x){}}
            l.enabled=was;
            throw e;
        }
        state.message="Split into "+pluralOf(plain,"clip","clips")+" and "+pluralOf(gaps,"Retimer layer","Retimer layers")+".";
    }
    function setSpan(l){
        var a=integer(input.left),b=integer(input.right),r=needRetimer(l);
        leaveFPS(l,r);
        var fps=r(4).value||l.containingComp.frameRate;
        if(l.timeRemapEnabled||l.stretch!==100||a<0||b<=a+1||b>=l.source.duration*fps-0.000001)
            throw Error("Choose two good Source frames surrounding the damage.");
        var t=l.startTime+(a+1)/fps,c=l.containingComp;
        var seek=Math.max(0,Math.ceil(t/c.frameDuration-0.000001)*c.frameDuration);
        if(l.startTime+a/fps<l.inPoint-0.000001||l.startTime+b/fps>=l.outPoint-0.000001)
            throw Error("Both good frames must be inside the visible layer.");
        if(seek>=c.duration||seek>=l.startTime+b/fps-0.000001)
            throw Error("No composition frame falls between these donors.");
        if(r(5).expressionEnabled||r(6).expressionEnabled)throw Error("Disable donor expressions first.");
        for(var i=5;i<=6;i++){
            var k=r(i).addKey(t);
            r(i).setValueAtKey(k,i===5?a:b);
            r(i).setInterpolationTypeAtKey(k,KeyframeInterpolationType.HOLD,KeyframeInterpolationType.HOLD);
        }
        r(1).setValue(3);
        // Read settings at the new span, not at an unrelated key under the old playhead.
        c.time=seek;
        readTiming(l,r);
    }
    function mixProperty(r){
        return r.numProperties>=7&&r(7).propertyValueType===PropertyValueType.OneD?r(7):null;
    }
    function mixKey(p,t,value){
        var k=p.addKey(t);
        p.setValueAtKey(k,value);
        p.setInterpolationTypeAtKey(k,KeyframeInterpolationType.HOLD,KeyframeInterpolationType.HOLD);
    }
    function setMix(l,r,auto){
        var p=mixProperty(r),c=l.containingComp,t=c.time,fd=c.frameDuration,v=auto?-1:input.value;
        if(!p)throw Error("Update the Retimer effect for interpolation control.");
        if(!auto&&!(v>=0&&v<=100))throw Error("Enter a percentage from 0 to 100.");
        if(p.expressionEnabled)throw Error("Disable the interpolation expression first.");
        var frame=Math.floor((t-l.startTime)*(r(4).value||c.frameRate)+1e-7);
        if(r(1).value!==3||t<l.inPoint||t>=l.outPoint||frame<=r(5).value||frame>=r(6).value)
            throw Error("Move to a damaged frame inside a Repair span.");
        // Isolate this edit even on old spans without percentage keys.
        var prev=p.valueAtTime(t-fd,false),next=p.valueAtTime(t+fd,false);
        function guard(time,value){
            if(time<l.inPoint-1e-7||time>=l.outPoint-1e-7)return;
            if(!p.numKeys||Math.abs(p.keyTime(p.nearestKeyIndex(time))-time)>1e-7)mixKey(p,time,value);
        }
        guard(t-fd,prev);guard(t+fd,next);mixKey(p,t,v);
        readTiming(l,r);
    }
    function readTiming(l,r){
        var mix=mixProperty(r),points=[],mode=r(1).value,p=r(mode===4?9:mode===3?5:mode===2?3:2),i,v;
        // The clip's own rate. FPS 0 in the Retimer means this rate.
        var own=l.source&&l.source.frameDuration>0?1/l.source.frameDuration:0;
        state.left=r(5).value;state.right=r(6).value;
        state.speed=r(2).value;state.position=r(3).value;
        state.fps=r.numProperties>=10?(r(9).value||own):r(4).value;
        // Plot the evaluated source time, including constant speed with no keys.
        var c=l.containingComp,fd=c.frameDuration,first=Math.max(0,Math.ceil(l.inPoint/fd-0.000001));
        var last=Math.ceil(Math.min(l.outPoint,c.duration)/fd-0.000001)-1;
        var step=Math.max(1,Math.ceil((last-first)/1200));
        for(i=first;i<=last;i+=step){
            var t=i*fd,fps=r(4).valueAtTime(t,false)||c.frameRate,now=(t-l.startTime)*fps;
            v=p.valueAtTime(t,false);
            var repairing=false,percent=0,automatic=false;
            if(mode===1)v=now*v/100;
            // FPS mode: the clip plays as if shot at F and shown at its own rate (F 0 = the clip's own rate).
            if(mode===4)v=now*fps/(r(9).value>0?r(9).value:fps);
            if(mode===3){
                var frame=Math.floor(now+0.0000001);
                var end=r(6).valueAtTime(t,false);
                repairing=frame>v&&frame<end;
                if(repairing){
                    percent=mix?mix.valueAtTime(t,false):-1;
                    automatic=percent<0;
                    percent=automatic?100*(frame-v)/(end-v):Math.min(100,percent);
                    v+=(end-v)*percent/100;
                }else v=frame;
            }
            points.push([t,v,repairing?2:Math.abs(v-Math.round(v))>1e-7?1:0,percent,automatic]);
            if(i<last&&i+step>last)i=last-step;
        }
        state.rows=points;state.mode=mode;state.keys=p.numKeys;
        if(mode===4)state.message="FPS "+state.fps.toFixed(3)+" · "+(own>0?state.fps/own:1).toFixed(2)+"× length";
        else state.message="Source rate "+(r(4).value||c.frameRate).toFixed(3)+" fps"+(r(4).value?"":" (comp)");
    }
    function removeKey(l){
        var r=needRetimer(l),p=r(3),t=l.containingComp.time,k=p.numKeys?p.nearestKeyIndex(t):0;
        if(!k||Math.abs(p.keyTime(k)-t)>0.000001)throw Error("No Source key on this frame.");
        p.removeKey(k);readTiming(l,r);
    }
    // Make native copy: a copy of the open comp whose Shiftloom timing is plain After Effects timing. Only copies are written.
    var nativeNames=["","Red","Yellow","Aqua","Pink","Lavender","Peach","Sea Foam","Blue","Green","Purple","Orange","Brown","Fuchsia","Cyan","Sandstone","Dark Green"];
    function nativeOn(l){
        var g=l.property("ADBE Effect Parade"),i,m;
        if(!g)return false;
        for(i=1;i<=g.numProperties;i++){m=g(i).matchName;if((m===ma||m===fr||m===rt)&&g(i).enabled)return true;}
        return false;
    }
    function nativeHolds(c,seen){
        var i,ly;
        if(has(seen,c.id))return false;
        seen.push(c.id);
        for(i=1;i<=c.numLayers;i++){
            ly=c.layer(i);
            if(nativeOn(ly))return true;
            if(ly.source instanceof CompItem&&nativeHolds(ly.source,seen))return true;
        }
        return false;
    }
    function nativeWalk(c,only,deep,acc){
        var i,ly;
        for(i=1;i<=c.numLayers;i++){
            if(only&&!only[i])continue;
            ly=c.layer(i);
            if(nativeOn(ly))acc.layers++;
            if(deep&&ly.source instanceof CompItem&&nativeHolds(ly.source,[])&&!has(acc.ids,ly.source.id)){
                acc.ids.push(ly.source.id);acc.nests++;
                nativeWalk(ly.source,null,true,acc);
            }
        }
    }
    // 0 no Shiftloom effect, 1 only switched-off ones, 2 converted, 3 left as it is.
    function nativeKind(l){
        var g=l.property("ADBE Effect Parade"),i,m,any=false,n={},r;
        n[ma]=0;n[fr]=0;n[rt]=0;
        if(!g)return 0;
        for(i=1;i<=g.numProperties;i++){
            m=g(i).matchName;
            if(m===ma||m===fr||m===rt){any=true;if(g(i).enabled)n[m]++;}
        }
        if(!any)return 0;
        if(!(n[ma]+n[fr]+n[rt]))return 1;
        r=shownRetimer(l);
        if(n[ma]||n[fr]||n[rt]!==1||!r||!r.enabled||l.stretch!==100||!l.source||!l.source.hasVideo||!(l.source.frameDuration>0))return 3;
        if(l.timeRemapEnabled&&!(r.numProperties>=10&&r(10).value>0))return 3;
        return 2;
    }
    function nativeDrop(l){
        var g=l.property("ADBE Effect Parade"),i,m;
        for(i=g.numProperties;i>=1;i--){m=g(i).matchName;if(m===ma||m===fr||m===rt)g(i).remove();}
    }
    // Twin of readTiming and retimePre: the source position of comp frame i, in frames at the Retimer's rate.
    // m: the frame shows a source frame as it is. For a repaired frame t is the amount between left and right.
    function nativePos(l,r,mix,i,own){
        var c=l.containingComp,t=i*c.frameDuration,fps=r(4).valueAtTime(t,false)||c.frameRate;
        var mode=r(1).valueAtTime(t,false),now=(t-l.startTime)*fps,at,o={fps:fps,rep:false},F,g,left,right,pc;
        if(mode===1)at=now*r(2).valueAtTime(t,false)/100;
        else if(mode===2)at=r(3).valueAtTime(t,false);
        else at=now;
        if(mode===4){F=r(9).valueAtTime(t,false);at=F>0?now*fps/F:now;}
        if(Math.abs(at-Math.round(at))<(mode===2||mode===4?1e-3:1e-7))at=Math.round(at);
        o.p=at;
        if(mode===3){
            g=Math.floor(at);left=r(5).valueAtTime(t,false);right=r(6).valueAtTime(t,false);
            o.p=g;
            if(g>left&&g<right){
                pc=mix?mix.valueAtTime(t,false):-1;
                o.rep=true;o.left=left;o.right=right;
                o.t=pc>=100?1:pc>=0?pc/100:(g-left)/(right-left);
            }
        }
        o.m=Math.abs(fps-own)<0.001&&(o.rep?(o.t<1e-9||o.t>1-1e-9):Math.abs(o.p-Math.round(o.p))<1e-6);
        return o;
    }
    // Keeps start, in and out as they were; in first, out last.
    function nativeFix(l,st){
        var i;
        for(i=0;i<2;i++){
            if(Math.abs(l.startTime-st[0])<1e-6&&Math.abs(l.inPoint-st[1])<1e-6&&Math.abs(l.outPoint-st[2])<1e-6)return;
            if(i===0){l.startTime=st[0];l.inPoint=st[1];l.outPoint=st[2];}
        }
        throw Error("A layer's timing changed.");
    }
    function nativeSwap(l,src){
        var st=[l.startTime,l.inPoint,l.outPoint],nm=l.name,lk=l.locked;
        l.locked=false;
        l.replaceSource(src,false);
        l.name=nm;
        nativeFix(l,st);
        l.locked=lk;
    }
    // Linear keys at the first and last frame and where the slope changes; v[j] is the value at comp frame first+j.
    function nativeKeys(p,fd,first,v,clean){
        var t=[],x=[],j,q,kt,own,n=v.length;
        for(j=0;j<n;j++)if(j===0||j===n-1||Math.abs(v[j+1]-2*v[j]+v[j-1])>1e-9){t.push((first+j)*fd);x.push(v[j]);}
        p.setValuesAtTimes(t,x);
        // AE's own keys inside the visible range go after ours are written; keys outside it stay.
        if(clean)for(j=p.numKeys;j>=1;j--){
            kt=p.keyTime(j);own=false;
            for(q=0;q<t.length;q++)if(Math.abs(kt-t[q])<=fd*0.01)own=true;
            if(!own&&kt>=t[0]-fd*0.01&&kt<=t[t.length-1]+fd*0.01)p.removeKey(j);
        }
        for(j=1;j<=p.numKeys;j++)p.setInterpolationTypeAtKey(j,KeyframeInterpolationType.LINEAR,KeyframeInterpolationType.LINEAR);
    }
    // The clean comp (frames in rm removed) or, with nothing removed, the wrapper comp: at the main comp's rate, one clip frame
    // per comp frame, padded to what the layer needs.
    function nativeClean(l,rm,need,fps,ctx){
        var c=l.containingComp,fd=c.frameDuration,src=l.source,N=Math.ceil(src.duration*fps-0.000001);
        var cl=[],runs=[],run=null,rb=0,g,k,j,a,b,ta,tb,pl,tr,cc;
        for(g=0;g<N;g++){
            cl[g]=g-rb;
            if(rm[g]){rb++;run=null;}
            else if(run&&run.b===g-1)run.b=g;
            else{run={a:g,b:g};runs.push(run);}
        }
        cc=app.project.items.addComp(l.name+(rb?" clean":" wrap"),src.width,src.height,src.pixelAspect,
            Math.max(N-rb,Math.ceil(need/fd-0.000001))*fd,c.frameRate);
        cc.parentFolder=c.parentFolder;
        ctx.made.push(cc);
        for(k=0;k<runs.length;k++){
            a=runs[k].a;b=runs[k].b;ta=cl[a]*fd;tb=cl[b]*fd;
            pl=cc.layers.add(src);
            pl.frameBlendingType=FrameBlendingType.NO_FRAME_BLEND;
            pl.timeRemapEnabled=true;
            tr=pl.property("ADBE Time Remapping");
            tr.setValueAtTime(ta,(a+0.5)/fps);
            if(b>a)tr.setValueAtTime(tb,(b+0.5)/fps);
            for(j=tr.numKeys;j>=1;j--){
                if(Math.abs(tr.keyTime(j)-ta)>fd*0.01&&!(b>a&&Math.abs(tr.keyTime(j)-tb)<=fd*0.01))tr.removeKey(j);
            }
            for(j=1;j<=tr.numKeys;j++)tr.setInterpolationTypeAtKey(j,KeyframeInterpolationType.LINEAR,KeyframeInterpolationType.LINEAR);
            // In first, out last: AE moves the out point whenever a script sets the in point.
            pl.inPoint=ta;
            pl.outPoint=tb+fd;
        }
        return {comp:cc,cl:cl,N:N,count:N-rb};
    }
    function nativeConvert(l,ctx){
        var c=l.containingComp,fd=c.frameDuration,r=shownRetimer(l),mix=mixProperty(r),src=l.source,main=c.frameRate;
        var st=[l.startTime,l.inPoint,l.outPoint],own=1/src.frameDuration,need=l.outPoint-l.startTime;
        var first=Math.max(0,Math.ceil(l.inPoint/fd-0.000001)),last=Math.ceil(Math.min(l.outPoint,c.duration)/fd-0.000001)-1;
        var P=[],v=[],rm={},nrm=0,rep=0,fresh=0,i,k,o,x,cc=null,count,g,fx,method=null,adjust=null,n,fps0,lk;
        for(i=first;i<=last;i++){
            o=nativePos(l,r,mix,i,own);P.push(o);
            if(!o.m)fresh++;
            if(o.rep){rep++;for(k=o.left+1;k<o.right;k++)if(!rm[k]){rm[k]=true;nrm++;}}
        }
        fps0=P[0].fps;
        if(rep>0||(src instanceof CompItem&&fresh>0)){
            // Timewarp way.
            if(!rep&&src instanceof CompItem&&src.duration>=need-0.000001&&Math.abs(src.frameRate-main)<0.001&&Math.abs(fps0-main)<0.001)
                count=Math.round(src.duration/fd);
            else{cc=nativeClean(l,rm,need,fps0,ctx);count=cc.count;}
            for(i=0;i<P.length;i++){
                o=P[i];
                if(o.rep)x=cc.cl[Math.max(0,Math.min(cc.N-1,o.left))]+o.t;
                else if(cc&&nrm)x=cc.cl[Math.max(0,Math.min(cc.N-1,Math.round(o.p)))];
                else x=o.p;
                v.push(Math.max(0,Math.min(count-1,x)));
            }
            if(cc)nativeSwap(l,cc.comp);
            if(l.timeRemapEnabled)l.timeRemapEnabled=false;
            nativeFix(l,st);
            g=l.property("ADBE Effect Parade");
            g.addProperty("ADBE Timewarp").moveTo(1);
            fx=g(1);
            for(i=1;i<=fx.numProperties;i++){
                if(fx(i).name==="Method")method=fx(i);
                else if(fx(i).name==="Adjust Time By")adjust=fx(i);
            }
            // Method and Adjust Time By before the keys.
            method.setValue(3);adjust.setValue(2);
            nativeKeys(fx.property("ADBE Timewarp-0004"),fd,first,v,false);
            l.frameBlendingType=FrameBlendingType.NO_FRAME_BLEND;
        }else{
            // Time Remap way.
            for(i=0;i<P.length;i++){
                o=P[i];n=Math.ceil(src.duration*o.fps-0.000001);
                v.push(Math.max(0,Math.min((n-1)/o.fps,o.p/o.fps)));
            }
            if(!l.timeRemapEnabled)l.timeRemapEnabled=true;
            nativeKeys(l.property("ADBE Time Remapping"),fd,first,v,true);
            if(fresh>0){
                if(!ctx.pm[c.id]){
                    ctx.pm[c.id]=true;
                    if(!c.frameBlending)for(k=1;k<=c.numLayers;k++)if(c.layer(k).frameBlending){lk=c.layer(k).locked;c.layer(k).locked=false;c.layer(k).frameBlendingType=FrameBlendingType.NO_FRAME_BLEND;c.layer(k).locked=lk;}
                    c.frameBlending=true;
                }
                l.frameBlendingType=FrameBlendingType.PIXEL_MOTION;
            }else l.frameBlendingType=FrameBlendingType.NO_FRAME_BLEND;
            nativeFix(l,st);
        }
        ctx.newF+=fresh;
    }
    function nativeLayer(c,idx,ctx){
        var l=c.layer(idx),kind=nativeKind(l),lk;
        if(kind===0||kind===3)return;
        lk=l.locked;l.locked=false;
        if(kind===2)nativeConvert(l,ctx);
        nativeDrop(l);
        if(kind===2){l.label=ctx.label;ctx.done++;}
        l.locked=lk;
    }
    // Copies the comp (and, in a main comp, the nested comps that hold Shiftloom effects, once each).
    function nativeDup(orig,only,deep,ctx){
        var cp=orig.duplicate(),i,ly,n;
        cp.name=orig.name+" native";cp.parentFolder=orig.parentFolder;
        ctx.made.push(cp);ctx.sets.push({comp:cp,only:only});
        if(deep)for(i=1;i<=cp.numLayers;i++){
            if(only&&!only[i])continue;
            ly=cp.layer(i);
            if(!(ly.source instanceof CompItem)||!nativeHolds(ly.source,[]))continue;
            n=ctx.map[ly.source.id];
            if(!n){n=nativeDup(ly.source,null,true,ctx);ctx.map[ly.source.id]=n;}
            nativeSwap(ly,n);
        }
        return cp;
    }
    function nativeRemove(ctx){
        var i;
        for(i=ctx.made.length-1;i>=0;i--){try{ctx.made[i].remove();}catch(e){}}
    }
    function nativeCopy(comp,only,deep){
        var ctx={made:[],sets:[],map:{},pm:{},done:0,newF:0,label:16},top,s,i,n,used=[],left=0,m;
        try{
            top=nativeDup(comp,only,deep,ctx);
            // One label colour for the whole action: the first that no layer in the copies uses.
            for(s=0;s<ctx.sets.length;s++)for(i=1;i<=ctx.sets[s].comp.numLayers;i++)used[ctx.sets[s].comp.layer(i).label]=true;
            for(n=1;n<=16;n++)if(!used[n]){ctx.label=n;break;}
            for(s=0;s<ctx.sets.length;s++)for(i=1;i<=ctx.sets[s].comp.numLayers;i++)
                if(!ctx.sets[s].only||ctx.sets[s].only[i])nativeLayer(ctx.sets[s].comp,i,ctx);
            for(s=0;s<ctx.sets.length;s++)for(i=1;i<=ctx.sets[s].comp.numLayers;i++)if(nativeOn(ctx.sets[s].comp.layer(i)))left++;
            if(!ctx.done){nativeRemove(ctx);state.message="No layers converted.";return;}
            top.openInViewer();top.selected=true;
        }catch(e){
            nativeRemove(ctx);
            throw e;
        }
        m='Made "'+top.name+'": '+pluralOf(ctx.done,"layer","layers")+" converted (label "+ctx.label+", "+nativeNames[ctx.label]+")";
        if(left)m+=", "+pluralOf(left,"layer still has","layers still have")+" Shiftloom effects";
        m+=".";
        if(ctx.newF)m+=" "+pluralOf(ctx.newF,"new frame is","new frames are")+" drawn by After Effects' Pixel Motion.";
        state.message=m;
    }
})();
