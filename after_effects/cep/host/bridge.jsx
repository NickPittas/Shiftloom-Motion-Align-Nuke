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
        if(!found&&create){
            found=group.addProperty(name);
            // Zero is a saved choice to follow the comp rate, not an unset value.
            if(name===rt&&l.source.frameDuration>0)found(4).setValue(1/l.source.frameDuration);
        }
        if(!found&&!optional)throw Error("Use Add / Connect to apply "+name+".");
        return found;
    }

    // A user-initiated read can restore selection after AE drops focus.
    // Background inspection and render commands must never choose a layer.
    function recoverSelection(tab){
        var c=app.project.activeItem;
        if(!(c instanceof CompItem)||c.selectedLayers.length)return;
        var match=[ma,fr,rt][tab],candidate=null;
        for(var i=1;i<=c.numLayers;i++){
            var l=c.layer(i);
            if(!l.source||!l.hasVideo||!l.property("ADBE Effect Parade"))continue;
            if(!effect(l,match,false,true))continue;
            if(candidate)throw Error("Multiple layers use "+match+". Select one Source layer.");
            candidate=l;
        }
        if(!candidate)return;
        if(candidate.locked)throw Error("Unlock "+candidate.name+" to select it.");
        candidate.selected=true;
        if(c.selectedLayers.length!==1||c.selectedLayers[0].id!==candidate.id)
            throw Error("Select "+candidate.name+" in the timeline.");
    }

    function snapshot(l){
        var c=l.containingComp;
        state.layer=l.id;state.comp=c.id;state.name=l.name;
        state.time=c.time;state.fd=c.frameDuration;
        state.start=Math.max(0,l.inPoint);
        state.end=Math.max(state.start+c.frameDuration,Math.min(l.outPoint,c.duration)-c.frameDuration);
    }
    function settings(l,f){
        var a=state.tab===0, i, c=l.containingComp;
        state.engine=f(a?9:1).value;state.cuts=!!f(a?5:7).value;
        if(!a){markers(l);return;}
        state.targets=[];state.target=0;state.pins=[];
        for(i=1;i<=c.numLayers;i++){
            var x=c.layer(i);if(x.id===l.id||!x.hasVideo||!x.source)continue;
            state.targets.push([x.id,i+". "+x.name]);if(i===f(1).value)state.target=x.id;
        }
        state.whole=!!f(6).value;state.follow=!!f(7).value;state.priority=f(8).value;
        state.hold=!!f(34).value;state.at=f(35).value;
        for(i=10;i<34;i+=3)if(f(i).value)state.pins.push([f(i+1).value,f(i+2).value]);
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
    var input;
    function apply(l,f){
        var a=state.tab===0;
        if(a&&input.target){var idx=targetIndex(l);if(f(1).value!==idx)f(1).setValue(idx);}
        f(a?9:1).setValue(input.engine);f(a?5:7).setValue(+input.cuts);
        if(a){
            f(6).setValue(+input.whole); f(7).setValue(+input.follow);
            if(input.follow){f(8).setValue(input.priority);f(34).setValue(+input.hold);if(input.hold)f(35).setValue(integer(input.at));}
        }
        settings(l,f);
    }
    // ExportRetime places the keyed effect directly above Motion Align and
    // disables Motion Align. Only switch back for an intact exported curve.
    function exportedRetimer(l,f){
        if(f.enabled||f.propertyIndex<2)return null;
        var r=l.property("ADBE Effect Parade")(f.propertyIndex-1);
        if(r.matchName!==rt||!r.enabled)return null;
        var keys=r(3),rows=state.rows,linear=KeyframeInterpolationType.LINEAR;
        if(!rows.length||r(1).value!==2||r(1).numKeys||r(1).expressionEnabled||
           keys.expressionEnabled||keys.numKeys!==rows.length||r(4).numKeys||r(4).expressionEnabled||
           Math.abs(r(4).value*l.source.frameDuration-1)>0.0001)
            throw Error("Check the active RIFE Retimer. Bypass it and enable Motion Align to render saved timing.");
        for(var i=1;i<=keys.numKeys;i++){
            if(Math.abs(keys.keyTime(i)-rows[i-1][0])>0.00001||
               Math.abs(keys.keyValue(i)-rows[i-1][1])>0.0001||
               keys.keyInInterpolationType(i)!==linear||keys.keyOutInterpolationType(i)!==linear)
                throw Error("RIFE Retimer keys differ from saved timing. Bypass it and enable Motion Align to switch engines.");
        }
        return r;
    }
    function restoreExport(pair){
        if(!pair)return;
        if(pair.ma.enabled)pair.ma.enabled=false;
        if(!pair.rt.enabled)pair.rt.enabled=true;
    }
    function queue(l,f,id,targetId,pair){
        // Native actions 5–8 belong to Frame Repair. Render timing (9)
        // always belongs to Motion Align, even when FFmpeg is selected.
        var expected=ma;
        if(id>=5 && id<=8)expected=fr;
        if(f.matchName!==expected)throw Error("Invalid Shiftloom action "+id+" for "+f.matchName+".");
        var cmd=app.findMenuCommandId("Shiftloom Panel Action");
        if(!cmd)throw Error("Install Shiftloom Controls and restart After Effects.");
        var file=new File(Folder.temp.fsName+"/shiftloom-"+new Date().getTime()+"-"+Math.floor(Math.random()*1e9)+".cancel");
        job={pair:pair,serial:++serial,id:id,layer:l.id,comp:l.containingComp.id,match:f.matchName,index:f.propertyIndex,target:targetId||0,file:file};
        job.progressFile=new File(file.fsName+".progress");
        state.busy=true;state.cancelPath=file.fsName;state.percent=0;
        state.message=id===6?"Generating repairs…":id===2||id===5?"Analysing…":"Loading…";
        if(id===9)state.message="Rendering saved timing…";
        try{app.executeCommand(cmd);app.scheduleTask("if($.global.shiftloomDock)$.global.shiftloomDock.timeout("+serial+")",5000,false);}
        catch(e){job=null;state.busy=false;throw e;}
    }
    function owner(){
        var l=selected();
        if(!job||l.id!==job.layer||l.containingComp.id!==job.comp)throw Error("Layer selection changed. Read settings again.");
        return l;
    }
    // No effect calls or frame reads here. A completed native action changes
    // the project revision even when the selection and playhead stay put.
    function stamp(){
        var c=app.project.activeItem;
        if(!(c instanceof CompItem)||c.selectedLayers.length!==1)return "none";
        return c.id+":"+c.selectedLayers[0].id+":"+app.project.revision;
    }
    var bridge=$.global.shiftloomDock={
        stamp:function(){return job?"busy":stamp();},
        request:function(){
            if(!job||job.started)return "";
            try{
                var current=effect(owner(),job.match);
                if(current.propertyIndex!==job.index)throw Error("Effect order changed. Read settings again.");
            }catch(e){return "error:"+e.toString();}
            job.started=true;
            return [job.id,job.comp,job.layer,job.index,job.target].join(",");
        },
        timeout:function(n){if(job&&job.serial===n&&!job.started)this.finish("AE did not receive the panel command.");},

        running:function(){return !!job;},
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
        mapping:function(rows){owner();state.rows=rows;job.result=rows.length?rows.length+(job.id===9?" frames rendered from saved timing":" Target frames solved"):"Choose Target and press Analyse.";},
        summary:function(text){if(job)job.result=text;},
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
                var l=owner();
                if(job.id===3){state.tab=2;readTiming(l,effect(l,rt));}
                state.message=job.result||(job.id===3?"Retimer created":"Ready");
            }catch(e){
                state.error=e.toString();
                if(error && job.pair){
                    try{restoreExport(job.pair);}
                    catch(ex){state.error+=" Check the effect switches. "+ex.toString();}
                }
            }
            try{if(job.file.exists)job.file.remove();}catch(ignored){}
            try{if(job.progressFile.exists)job.progressFile.remove();}catch(ignored){}
            job=null;state.busy=false;state.cancelPath=null;state.stamp=stamp();notify(-1);
        },
        poll:function(){return encode(state);},
        seek:function(comp,layer,time){
            try{
                var l=selected(),c=l.containingComp;
                if(job||l.id!==layer||c.id!==comp||state.layer!==layer||state.comp!==comp)
                    throw Error("Selection changed. Read settings again.");
                c.time=Math.max(0,Math.min(c.duration-c.frameDuration,Math.round(time/c.frameDuration)*c.frameDuration));
                state.time=c.time;
                return String(c.time);
            }catch(e){return e.toString();}
        },
        call:function(action,tab,data){
            if(job)return encode(state);
            input=data;
            var undo=false;
            try{
                var inspect=action==="inspect";
                if(action==="read")recoverSelection(tab);
                if(inspect)action="read";
                var read=action==="read"||action==="connect";
                if(read)state={tab:tab,rows:[],stamp:stamp()};
                if(inspect){
                    var comp=app.project.activeItem;
                    if(!(comp instanceof CompItem)||comp.selectedLayers.length!==1){
                        state.message="Select a footage layer, or use Read settings to select the only matching layer.";
                        return encode(state);
                    }
                }
                var l=selected();
                if(action==="retime"){
                    // AE can reload the scripting context independently of the dock.
                    // Bind the visible result to the current selection before any write.
                    if(tab!==0||input.sourceLayer!==l.id||input.sourceComp!==l.containingComp.id)
                        throw Error("Select the Source layer shown in Motion Align to render its timing.");
                    if(state.tab!==0||state.layer!==l.id||state.comp!==l.containingComp.id)
                        state={tab:0,rows:[]};
                }else if(!read&&(tab!==state.tab||state.layer!==l.id||state.comp!==l.containingComp.id))
                    throw Error("Selection changed. Read settings for this layer.");
                snapshot(l);state.error="";state.message="";state.applied=false;
                if(action!=="read"){app.beginUndoGroup("Shiftloom");undo=true;}
                var f=effect(l,[ma,fr,rt][tab],action==="connect",inspect);
                if(!f){state.message="Click Add / Connect to apply "+[ma,fr,rt][tab]+".";return encode(state);}
                if(read){
                    if(tab===2)readTiming(l,f);
                    else{settings(l,f);queue(l,f,tab===0?1:8);}
                }else if(action==="storage")queue(l,f,tab===0?4:7);
                else if(action==="apply"||action==="retime"||action==="analyse"||action==="generate"){
                    if(tab===0&&(action==="analyse"||action==="retime"))targetIndex(l);
                    var exported=action==="retime"?exportedRetimer(l,f):null;
                    if(action==="retime"){
                        settings(l,f);
                        if(state.target!==input.target || state.whole!==input.whole ||
                           state.cuts!==input.cuts || state.follow!==input.follow ||
                           (state.follow && (state.priority!==input.priority || state.hold!==input.hold ||
                            (state.hold && state.at!==input.at))))
                            throw Error("Timing controls changed. Restore them or use Analyse.");
                        if(f(9).value!==input.engine)f(9).setValue(input.engine);
                        state.engine=f(9).value;
                    }else apply(l,f);
                    state.applied=true;state.message="Settings applied";
                    if(action==="retime"){
                        var pair=null;
                        try{
                            if(exported){
                                pair={ma:f,rt:exported};
                                exported.enabled=false;
                                f.enabled=true;
                            }
                            queue(l,f,9,input.target,pair);
                        }catch(ex){restoreExport(pair);throw ex;}
                    }
                    else if(action==="generate")queue(l,f,6);
                    else if(action==="analyse"){
                        if(tab===0)queue(l,f,2,input.target);
                        else queue(l,f,5);
                    }
                }else if(action==="extend"){extend(l);snapshot(l);}
                else if(action==="export"){if(tab===0)queue(l,f,3);else exportRepairs(l);}
                else if(action==="pin"||action==="unpin"){pin(l,action==="unpin");settings(l,f);}
                else if(action==="mark"||action==="unmark"){changeMarker(l,action==="unmark");markers(l);}
                else if(action==="speed"||action==="key")writeTiming(l,action==="speed"?2:3,input.value);
                else if(action==="fps")setFPS(l);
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
        var f=effect(l,ma),t=integer(input.pinTarget),s=remove?0:integer(input.pinSource),slot=0;
        if(t<0||s<0)throw Error("Use non-negative frame numbers.");
        for(var i=10;i<34;i+=3){
            if(f(i).value&&f(i+1).value===t){slot=i;break;}
            if(!f(i).value&&!slot&&!remove)slot=i;
        }
        if(!slot)throw Error(remove?"No matching Target frame.":"All eight matches are in use.");
        if(!remove){f(slot+1).setValue(t);f(slot+2).setValue(s);}
        f(slot).setValue(remove?0:1);state.message="Run Analyse to apply matches.";
    }
    function exportRepairs(l){
        var original=effect(l,fr),idx=original.propertyIndex,markers=l.property("ADBE Marker"),fd=l.containingComp.frameDuration;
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
        var fx=l.property("ADBE Effect Parade"),r=fx.addProperty(rt),j=r.propertyIndex;
        try{
            r(1).setValue(3);r(4).setValue(1/fd);
            for(i=0;i<runs.length;i++)for(var p=5;p<=6;p++){
                var k=r(p).addKey(l.startTime+runs[i][0]*fd);
                r(p).setValueAtKey(k,p===5?runs[i][0]-1:runs[i][1]+1);
                r(p).setInterpolationTypeAtKey(k,KeyframeInterpolationType.HOLD,KeyframeInterpolationType.HOLD);
            }
            r.moveTo(idx);j=idx;fx(idx+1).enabled=false;
        }catch(e){if(j)fx(j).remove();throw e;}
        state.message="Created "+runs.length+" repair spans.";state.tab=2;readTiming(l,fx(idx));
    }
    function writeTiming(l,index,value){
        var r=effect(l,rt),t=l.containingComp.time;
        if(t<l.inPoint||t>=l.outPoint)throw Error("Move the playhead inside the layer.");
        if(r(index).expressionEnabled)throw Error("Disable the expression first.");
        if(index===3||r(index).numKeys)r(index).setValueAtTime(t,value);
        else r(index).setValue(value);
        r(1).setValue(index-1);readTiming(l,r);
    }
    function setFPS(l){
        var r=effect(l,rt),v=input.value;
        if(v<0||v>1000)throw Error("Use 0 for comp rate or enter a positive fps up to 1000.");
        if(r(4).expressionEnabled)throw Error("Disable the rate expression first.");
        if(r(4).numKeys)r(4).setValueAtTime(l.containingComp.time,v);else r(4).setValue(v);
        readTiming(l,r);
    }
    function setSpan(l){
        var a=integer(input.left),b=integer(input.right),r=effect(l,rt),fps=r(4).value||l.containingComp.frameRate;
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
    function readTiming(l,r){
        var points=[],mode=r(1).value,p=r(mode===3?5:mode===2?3:2),i,v;
        state.left=r(5).value;state.right=r(6).value;
        state.speed=r(2).value;state.position=r(3).value;state.fps=r(4).value;
        // Plot the evaluated source time, including constant speed with no keys.
        var c=l.containingComp,fd=c.frameDuration,first=Math.max(0,Math.ceil(l.inPoint/fd-0.000001));
        var last=Math.ceil(Math.min(l.outPoint,c.duration)/fd-0.000001)-1;
        var step=Math.max(1,Math.ceil((last-first)/1200));
        for(i=first;i<=last;i+=step){
            var t=i*fd,fps=r(4).valueAtTime(t,false)||c.frameRate,now=(t-l.startTime)*fps;
            v=p.valueAtTime(t,false);
            var repairing=false;
            if(mode===1)v=now*v/100;
            if(mode===3){
                var frame=Math.floor(now+0.0000001);
                repairing=frame>v&&frame<r(6).valueAtTime(t,false);
                v=frame;
            }
            points.push([t,v,repairing?2:Math.abs(v-Math.round(v))>1e-7?1:0]);
            if(i<last&&i+step>last)i=last-step;
        }
        state.rows=points;state.mode=mode;state.keys=p.numKeys;
        state.message="Source rate "+(r(4).value||c.frameRate).toFixed(3)+" fps"+(r(4).value?"":" (comp)");
    }
    function removeKey(l){
        var r=effect(l,rt),p=r(3),t=l.containingComp.time,k=p.numKeys?p.nearestKeyIndex(t):0;
        if(!k||Math.abs(p.keyTime(k)-t)>0.000001)throw Error("No Source key on this frame.");
        p.removeKey(k);readTiming(l,r);
    }
})();
