// Dockable After Effects panel. The effects own rendering and saved results.
(function (host) {
    var w = host instanceof Panel ? host : new Window("palette", "Shiftloom", undefined, {resizeable:true});
    var ma = "Shiftloom Motion Align 2", fr = "Shiftloom Frame Repair", rt = "Shiftloom RIFE Retimer";
    w.orientation = "column"; w.alignChildren = ["fill","top"]; w.spacing = 1;
    function selected(){
        var c=app.project.activeItem;
        if(!(c instanceof CompItem)||c.selectedLayers.length!==1)throw Error("Select one Source layer.");
        var l=c.selectedLayers[0];
        if(l.locked||!l.source)throw Error("Select unlocked footage.");
        return l;
    }
    function showError(text){
        status.text=String(text);status.helpTip=status.text;repaint();
        if(!/cancelled|canceled/i.test(status.text))alert(status.text,"Shiftloom");
    }
    function run(fn){
        if(job){status.text="A Shiftloom action is already running.";repaint();return;}
        try{status.text="";app.beginUndoGroup("Shiftloom");var layer=selected();sourceName.text="Source    "+layer.name;fn(layer);}
        catch(e){showError(e.toString());}
        finally{app.endUndoGroup();}
    }
    function line(p){var g=p.add("group");g.alignChildren=["fill","center"];return g;}
    var ink=[.068,.09,.11,1], cardBg=[.102,.13,.15,1], accent=[.25,.84,.78,1],
        blue=[.39,.68,1,1], amber=[1,.72,.28,1], light=[.86,.9,.93,1], muted=[.65,.72,.77,1];
    function pen(g,c,width){return g.newPen(g.PenType.SOLID_COLOR,c,width||1);}
    function brush(g,c){return g.newBrush(g.BrushType.SOLID_COLOR,c);}
    function paint(p,c){p.graphics.backgroundColor=brush(p.graphics,c);}
    function label(p,s,color){
        var t=p.add("statictext",undefined,s);t.graphics.foregroundColor=pen(t.graphics,color||light);return t;
    }
    function card(p,title){
        var c=p.add("group");c.orientation="column";c.alignChildren=["fill","top"];
        c.spacing=3;c.margins=6;paint(c,cardBg);label(c,title,accent);return c;
    }
    function rect(g,x,y,wid,h,c){
        g.newPath();g.rectPath(x,y,wid,h);g.fillPath(brush(g,c));
    }
    function btn(p,title,fn,primary){
        var b=p.add("button",undefined,title);b.preferredSize.height=25;
        b.addEventListener("mousedown",function(e){
            // Origin of the dock in the same screen units as the pointer.
            var bounds=b.windowBounds;
            if(bounds)origin=[e.screenX-e.clientX-bounds.left,e.screenY-e.clientY-bounds.top];
        });
        b.onClick=function(){try{run(fn);}finally{origin=null;}};
        b.onDraw=function(){
            var g=this.graphics,x=this.size.width,y=this.size.height,s=g.measureString(title,g.font);
            g.newPath();g.moveTo(4,0);g.lineTo(x-4,0);g.lineTo(x,4);g.lineTo(x,y-4);
            g.lineTo(x-4,y);g.lineTo(4,y);g.lineTo(0,y-4);g.lineTo(0,4);g.closePath();
            g.fillPath(brush(g,primary?accent:[.18,.22,.26,1]));
            g.drawString(title,pen(g,primary?ink:light),Math.round((x-s.width)/2),Math.round((y-s.height)/2),g.font);
        };
        return b;
    }
    // Snapshot only values from the selected layer. Adding an AE effect invalidates live property handles.
    function graph(p,title){
        var box=card(p,title), plot=box.add("button",undefined,""), caption=label(box,"Read settings to load frames.",muted);
        caption.alignment=["fill","top"];plot.preferredSize=[292,74];plot.alignment=["fill","top"];
        var data=[],lo=0,hi=1,start=0,end=1,current=0,owner=null;
        function x(t,width){return 6+(width-12)*(t-start)/(end-start);}
        plot.onDraw=function(){
            var g=this.graphics,width=this.size.width,h=this.size.height;
            rect(g,0,0,width,h,ink);
            for(var k=1;k<4;k++)rect(g,6,k*(h-22)/4,width-12,1,cardBg);
            var last=null;
            for(var i=0;i<data.length;i++){
                var d=data[i],u=x(d.t,width),v=7+(hi-d.v)*(h-33)/Math.max(1,hi-lo);
                if(last&&d.join){
                    g.newPath();g.moveTo(last[0],last[1]);g.lineTo(u,v);g.strokePath(pen(g,d.c,1.5));
                }
                rect(g,u-2,v-2,4,4,d.c);
                rect(g,u-1,h-17,2,12,d.c);last=[u,v];
            }
            if(owner&&current>=start&&current<=end)rect(g,x(current,width),2,1,h-4,light);
        };
        plot.helpTip="Click to move the composition playhead";
        plot.addEventListener("mousedown",function(e){
            run(function(l){
                if(!owner||l.id!==owner)throw Error("Read settings for the selected layer first.");
                var c=l.containingComp,fd=c.frameDuration;
                var t=start+(end-start)*Math.max(0,Math.min(1,(e.clientX-6)/(plot.size.width-12)));
                current=c.time=Math.max(0,Math.min(c.duration-fd,Math.round(t/fd)*fd));
                plot.visible=false;plot.visible=true;
                var nearest=null;
                for(var i=0;i<data.length;i++){
                    if(!nearest||Math.abs(data[i].t-current)<Math.abs(nearest.t-current))nearest=data[i];
                }
                status.text="Composition frame "+Math.round(current/fd);
                if(nearest&&Math.abs(nearest.t-current)<=fd){
                    if(nearest.target!==undefined){
                        target.text=String(nearest.target);source.text=String(Math.round(nearest.v));
                        status.text="Target "+nearest.target+"   ←   Source "+Number(nearest.v.toFixed(3))+"    ·    "+nearest.kind;
                    }else if(p===retime){
                        position.text=String(Number(nearest.v.toFixed(6)));
                        status.text+="    ·    Source "+position.text;
                    }else if(p===repair)status.text+=nearest.v?"    ·    Saved decision":"    ·    Marker";
                }
            });
        });
        return function(l,points,text){
            var c=l.containingComp;
            start=Math.max(0,l.inPoint);end=Math.max(start+c.frameDuration,Math.min(l.outPoint,c.duration)-c.frameDuration);
            owner=l.id;current=c.time;data=points;lo=hi=data.length?data[0].v:0;
            for(var i=0;i<data.length;i++){
                lo=Math.min(lo,data[i].v);hi=Math.max(hi,data[i].v);
                start=Math.min(start,data[i].t);end=Math.max(end,data[i].t);
            }
            caption.text=text;plot.visible=false;plot.visible=true;
        };
    }
    paint(w,ink);w.margins=4;w.minimumSize=[365,560];

    function field(g,s){g.add("statictext",undefined,s);var ed=g.add("edittext",undefined,"0");ed.characters=5;return ed;}
    function num(e){var v=Number(e.text);if(!/^-?\d+$/.test(e.text)||Math.abs(v)>1000000)throw Error("Enter a whole frame number.");return v;}
    function effect(l,name,create){
        var group=l.property("ADBE Effect Parade"),found=null;
        for(var i=1;i<=group.numProperties;i++)if(group(i).matchName===name){
            if(found)throw Error("Select a layer with one "+name+" effect.");found=group(i);
        }
        if(!found&&create){
            found=group.addProperty(name);
            // Zero is a saved choice to follow the comp rate, not an unset value.
            if(name===rt&&l.source.frameDuration>0)found(4).setValue(1/l.source.frameDuration);
        }
        if(!found)throw Error("Apply "+name+" first.");
        return found;
    }
    var head=w.add("group");head.orientation="stack";head.alignChildren=["fill","center"];
    var origin=null,job=null,serial=0,sourceName=label(head,"Selected layer",accent);
    sourceName.alignment=["fill","top"];
    var monitor=line(head),meter=monitor.add("progressbar",undefined,0,100),cancel=monitor.add("button",undefined,"Cancel");
    meter.preferredSize=[200,10];cancel.enabled=false;
    monitor.visible=false;
    var status=w.add("statictext",undefined,"Select a Source layer and click Add / Connect.",{multiline:true});
    status.preferredSize=[300,29];status.graphics.foregroundColor=pen(status.graphics,muted);
    var tabs = w.add("tabbedpanel"), motion = tabs.add("tab",undefined,"Motion Align"),
        repair = tabs.add("tab",undefined,"Frame Repair"), retime = tabs.add("tab",undefined,"RIFE Retimer");
    function busy(value){monitor.visible=value;sourceName.visible=!value;tabs.enabled=!value;}
    cancel.onClick=function(){if(job){job.cancelled=true;status.text="Cancelling…";}};
    function repaint(){try{var win=w.window||w;win.update();}catch(e){}}
    function queue(l,f,id,targetId){
        if(job)throw Error("Another action is running.");
        var cmd=app.findMenuCommandId("Shiftloom Panel Action");
        if(!cmd)throw Error("Install Shiftloom Controls and restart After Effects.");
        $.global.shiftloomDock=bridge;
        job={origin:origin,serial:++serial,id:id,layer:l.id,comp:l.containingComp.id,index:f.propertyIndex,target:targetId||0,started:false,cancelled:false};
        busy(true);meter.value=0;cancel.enabled=id===2||id===5||id===6;
        status.text=id===6?"Generating repairs…":id===2||id===5?"Analysing…":"Loading…";
        try{app.executeCommand(cmd);app.scheduleTask("if($.global.shiftloomDock)$.global.shiftloomDock.timeout("+serial+")",4000,false);}
        catch(e){job=null;busy(false);cancel.enabled=false;throw e;}
    }
    function owner(){
        var l=selected();
        if(!job||l.id!==job.layer||l.containingComp.id!==job.comp)throw Error("Layer selection changed. Read settings again.");
        return l;
    }
    var bridge=$.global.shiftloomDock={
        request:function(){
            if(!job||job.started)return "";
            try{owner();}catch(e){return "error:"+e.toString();}job.started=true;
            return [job.id,job.comp,job.layer,job.index,job.target].join(",");
        },
        timeout:function(n){if(job&&job.serial===n&&!job.started)this.finish("AE did not receive the panel command.");},
        progress:function(n,x,y){
            if(job&&job.origin&&x!==undefined){
                var r=cancel.windowBounds;
                x-=job.origin[0];y-=job.origin[1];
                if(r&&x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom)job.cancelled=true;
            }
            if(!job)return "cancel";
            meter.value=n;
            status.text=job.cancelled?"Cancelling…":(job.id===6?"Generating":"Analysing")+"   "+n+"%    ·    Esc to cancel";
            repaint();
            return job.cancelled||ScriptUI.environment.keyboardState.keyName==="Escape"?"cancel":"ok";
        },
        mapping:function(rows){
            var l=owner(),points=[],colors=[accent,blue,amber,[1,.38,.45,1]],count=[0,0,0,0];
            for(var i=0;i<rows.length;i++){
                var d=rows[i];count[d[2]]++;
                points.push({t:d[0],v:d[1],c:colors[d[2]],join:true,target:d[3],kind:["Direct","Interpolated","Manual","Uncertain"][d[2]]});
            }
            graphLayer=l.id;matchGraph(l,points,rows.length?rows.length+" saved   ·   "+count[1]+" interpolated   ·   "+count[2]+" manual"+(count[3]?"   ·   "+count[3]+" uncertain":""):"No saved analysis");
            job.result=rows.length?rows.length+" Target frames    ·    "+count[0]+" direct":"Choose Target and press Analyse.";
        },
        summary:function(text){if(job)job.result=text;},
        repairs:function(rows){
            var l=owner(),f=effect(l,fr);
            repairLayer=l.id;repairRows=rows;refresh(l,f,false,rows);
            var solved=0;
            for(var i=0;i<rows.length;i++)if(rows[i][1])solved++;
            job.result=job.result||solved+" repaired    ·    "+(rows.length-solved)+" unresolved";
        },
        finish:function(error){
            if(!job)return;
            var old=job;
            // ScriptUI must enable the tab strip before switching away from Motion Align.
            busy(false);cancel.enabled=false;
            try{
                if(!error&&old.id===3){var l=owner();tabs.selection=2;readTiming(l,effect(l,rt));}
                if(error)showError(error);else status.text=old.result||(old.id===3?"Retimer created":"Ready");
            }catch(e){showError(e.toString());}
            job=null;meter.value=error?0:100;repaint();
        }
    };
    var targetList,targetOwner,graphLayer,repairLayer,repairRows;
    function populate(l,f){
        var c=l.containingComp,idx=f(1).value;
        targetOwner=l.id;targetList.removeAll();targetList.add("item","Choose Target");targetList.selection=0;
        for(var i=1;i<=c.numLayers;i++){
            var x=c.layer(i);if(x.id===l.id||!x.hasVideo||!x.source)continue;
            var option=targetList.add("item",i+". "+x.name);option.layerID=x.id;
            if(i===idx)targetList.selection=option;
        }
    }
    function targetIndex(l){
        if(targetOwner!==l.id||!targetList.selection||!targetList.selection.layerID)throw Error("Choose Target for this Source.");
        var x=app.project.layerByID(targetList.selection.layerID);
        if(!x||x.containingComp.id!==l.containingComp.id||x.id===l.id)throw Error("Target changed. Read settings again.");
        return x.index;
    }

    function edit(parent,name){
        parent.orientation="column";parent.alignChildren=["fill","top"];parent.spacing=3;paint(parent,ink);
        var top=line(parent);
        btn(top,"Add / Connect",function(l){load(l,true);});
        btn(top,"Read settings",function(l){load(l,false);});
        btn(top,"Storage…",function(l){queue(l,effect(l,name),align?4:7);});
        function load(l,create){var f=effect(l,name,create);sync(f,l);queue(l,f,align?1:8);}
        var settings=card(parent,name===ma?"Alignment":"Repair settings");
        if(name===ma){var row=line(settings);label(row,"Target");targetList=row.add("dropdownlist",undefined,["Choose Target"]);targetList.selection=0;targetList.preferredSize.width=190;}
        var g=line(settings);g.add("statictext",undefined,"Engine");
        var align=name===ma;
        var engine=g.add("dropdownlist",undefined,align?["Automatic","RIFE CPU","RIFE CUDA","Whole frames","FFmpeg"]:["FFmpeg","RIFE CPU","RIFE CUDA"]);
        engine.selection=2;
        g=line(settings);
        var cuts=g.add("checkbox",undefined,align?"Detect cuts":"Protect cuts");cuts.value=!align;
        var whole,follow,priority,hold,at;
        if(align){
            whole=g.add("checkbox",undefined,"Whole frames");follow=g.add("checkbox",undefined,"Follow performance");
            g=line(settings);g.add("statictext",undefined,"Follow priority");priority=g.add("dropdownlist",undefined,["Face","Lips"]);priority.selection=0;
            var priorityRow=g;
            g=line(settings);hold=g.add("checkbox",undefined,"Hold after");at=field(g,"Target frame");
        }
        function visibility(){
            if(!align)return;
            priorityRow.enabled=follow.value;
            hold.enabled=follow.value;
            at.enabled=follow.value&&hold.value;
            engine.enabled=!whole.value;
        }
        if(align){follow.onClick=hold.onClick=whole.onClick=visibility;visibility();}
        function sync(f,l){
            engine.selection=f(align?9:1).value-1;cuts.value=!!f(align?5:7).value;
            if(align){populate(l,f);whole.value=!!f(6).value;follow.value=!!f(7).value;priority.selection=f(8).value-1;hold.value=!!f(34).value;at.text=String(f(35).value);}
            visibility();
            refresh(l,f,align);status.text="Loaded "+f.name;
        }
        function apply(l){
            var n=align&&follow.value&&hold.value?num(at):0,f=effect(l,name,true);
            if(align&&targetList.selection&&targetList.selection.layerID){var idx=targetIndex(l);if(f(1).value!==idx)f(1).setValue(idx);}
            f(align?9:1).setValue(engine.selection.index+1);f(align?5:7).setValue(cuts.value?1:0);
            if(align){f(6).setValue(whole.value?1:0);f(7).setValue(follow.value?1:0);if(follow.value){f(8).setValue(priority.selection.index+1);f(34).setValue(hold.value?1:0);if(hold.value)f(35).setValue(n);}}
            sync(f,l);status.text="Applied to "+l.name+"    ·    "+engine.selection.text;return f;
        }
        var buttons=line(settings);
        btn(buttons,"Apply settings",apply);
        btn(buttons,"Analyse",function(l){
            var id=align?l.containingComp.layer(targetIndex(l)).id:0;
            queue(l,apply(l),align?2:5,id);
        },true);
        if(!align)btn(buttons,"Generate",function(l){queue(l,apply(l),6);},true);
    }
    edit(motion,ma);edit(repair,fr);
    // Keep the effect on the existing outer layer. Only the container grows.
    // The inner layer keeps the real donor interval, including any Source trim.
    var outputRow=line(motion);
    btn(outputRow,"Extend Source to Target",function(l){
        var c=l.containingComp,fx=effect(l,ma),index=targetIndex(l);
        if(fx(1).value!==index)fx(1).setValue(index);
        if(!index||index===l.index)throw Error("Choose a different Target layer.");
        var targetLayer=c.layer(index),end=targetLayer.outPoint,src=l.source;
        if(l.timeRemapEnabled||l.stretch!==100||l.collapseTransformation)
            throw Error("Use 100% stretch with remapping and collapse off on the outer layer.");
        if(l.inPoint>targetLayer.inPoint+0.000001)throw Error("Move Source to cover the start of Target first.");
        if(end>c.duration+0.000001)throw Error("Extend the composition to the Target out-point first.");
        if(end<=l.outPoint+0.000001){status.text="Source already covers Target.";return;}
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
        status.text="Source extended to Target. Press Analyse.";
    },true);
    var matchGraph=graph(motion,"Mapping"),repairGraph=graph(repair,"Repair markers");
    function refresh(l,f,align,saved){
        var points=[],i,summary=[];
        if(align){
            for(i=10;i<34;i+=3)if(f(i).value){
                var t=f(i+1).value,s=f(i+2).value,idx=f(1).value;
                var ref=idx>0?l.containingComp.layer(idx):null;
                if(ref&&ref.source)points.push({t:ref.startTime+t*ref.source.frameDuration,v:s,c:amber});
                summary.push(t+" → "+s);
            }
            if(graphLayer!==l.id){graphLayer=null;matchGraph(l,points,"Read settings to load the saved mapping.");}
            pinSummary.text=summary.length?summary.join("    "):"No manual matches";
        }else{
            var m=l.property("ADBE Marker");
            for(i=1;i<=m.numKeys;i++){
                var time=m.keyTime(i);if(time<l.inPoint||time>=l.outPoint)continue;
                points.push({t:time,v:0,c:amber});
            }
            var markers=points.length;
            if(!saved&&repairLayer===l.id)saved=repairRows;
            if(saved)for(i=0;i<saved.length;i++)points.push({t:l.startTime+(saved[i].length>2?saved[i][2]:saved[i][0]*l.source.frameDuration),v:1,c:saved[i][1]?accent:[1,.38,.45,1]});
            repairGraph(l,points,markers+(markers===1?" marker":" markers")+"    ·    "+(saved?saved.length+" saved":"Click to seek"));
        }
    }
    var markerRow=line(repair);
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
        refresh(l,f,false);
    }
    btn(markerRow,"Mark current frame",function(l){changeMarker(l,false);});
    btn(markerRow,"Remove mark",function(l){changeMarker(l,true);});
    var legendMA=line(motion);
    label(legendMA,"● Direct",accent);label(legendMA,"● Interpolated",blue);label(legendMA,"● Manual",amber);
    var pinSummary=label(motion,"No manual matches",muted);pinSummary.alignment=["fill","top"];
    var pins=motion,g=line(pins);
    var target=field(g,"Target"),source=field(g,"Source");target.characters=source.characters=4;g.spacing=4;
    function pin(l,remove){
        var f=effect(l,ma),t=num(target),s=remove?0:num(source),slot=0;
        if(t<0||s<0)throw Error("Use non-negative frame numbers.");
        for(var i=10;i<34;i+=3){
            if(f(i).value&&f(i+1).value===t){slot=i;break;}
            if(!f(i).value&&!slot&&!remove)slot=i;
        }
        if(!slot)throw Error(remove?"No matching Target frame.":"All eight matches are in use.");
        if(!remove){f(slot+1).setValue(t);f(slot+2).setValue(s);}
        f(slot).setValue(remove?0:1);refresh(l,f,true);status.text="Run Analyse to apply matches.";
    }
    btn(g,"Set",function(l){pin(l,false);}).preferredSize.width=46;btn(g,"Remove",function(l){pin(l,true);}).preferredSize.width=62;
    function hint(p,s){var txt=p.add("statictext",undefined,s,{multiline:true});txt.preferredSize=[315,55];}
    btn(outputRow,"Create RIFE Retimer",function(l){queue(l,effect(l,ma),3);});
    hint(repair,"Gold marks are layer markers. Green frames are repaired. Red frames remain unresolved.");
    btn(repair,"Create RIFE Retimer",function(l){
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
        status.text="Created "+runs.length+" repair spans.";tabs.selection=retime;readTiming(l,fx(idx));
    },true);
    retime.orientation="column";retime.alignChildren=["fill","top"];paint(retime,ink);
    retime.spacing=4;
    var actions=line(retime);
    btn(actions,"Add / Connect",function(l){
        readTiming(l,effect(l,rt,true));
    });
    btn(actions,"Read settings",function(l){readTiming(l,effect(l,rt));});
    var params=card(retime,"RIFE CUDA"),rateRow=line(params),rate=field(rateRow,"Speed %");
    rate.text="100";
    var frameRow=line(params),position=field(frameRow,"Source frame");
    function decimal(field){
        var v=Number(field.text);
        if(!/^-?(\d+\.?\d*|\.\d+)$/.test(field.text)||!isFinite(v)||Math.abs(v)>1000000)throw Error("Enter a valid number.");
        return v;
    }
    function writeTiming(l,index,value){
        var r=effect(l,rt),t=l.containingComp.time;
        if(t<l.inPoint||t>=l.outPoint)throw Error("Move the playhead inside the layer.");
        if(r(index).expressionEnabled)throw Error("Disable the expression first.");
        if(index===3||r(index).numKeys)r(index).setValueAtTime(t,value);
        else r(index).setValue(value);
        r(1).setValue(index-1);readTiming(l,r);
    }
    btn(rateRow,"Use speed",function(l){writeTiming(l,2,decimal(rate));});
    btn(frameRow,"Set frame key",function(l){writeTiming(l,3,decimal(position));},true);
    var fpsRow=line(params),sourceFPS=field(fpsRow,"Source fps");
    sourceFPS.helpTip="0 follows the composition frame rate.";
    btn(fpsRow,"Apply fps",function(l){
        var r=effect(l,rt),v=decimal(sourceFPS);
        if(v<0||v>1000)throw Error("Use 0 for comp rate or enter a positive fps up to 1000.");
        if(r(4).expressionEnabled)throw Error("Disable the rate expression first.");
        if(r(4).numKeys)r(4).setValueAtTime(l.containingComp.time,v);else r(4).setValue(v);
        readTiming(l,r);
    });
    var spanRow=line(params),leftFrame=field(spanRow,"Good before"),rightFrame=field(spanRow,"After");
    btn(spanRow,"Set span",function(l){
        var a=num(leftFrame),b=num(rightFrame),r=effect(l,rt),fps=r(4).value||l.containingComp.frameRate;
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
    });
    var timingGraph=graph(retime,"Timing");
    function readTiming(l,r){
        var points=[],mode=r(1).value,p=r(mode===3?5:mode===2?3:2),i,v;
        leftFrame.text=String(r(5).value);rightFrame.text=String(r(6).value);
        rate.text=String(r(2).value);position.text=String(r(3).value);
        sourceFPS.text=String(r(4).value);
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
            points.push({t:t,v:v,c:repairing?amber:Math.abs(v-Math.round(v))>1e-7?blue:accent,join:true});
            if(i<last&&i+step>last)i=last-step;
        }
        timingGraph(l,points,["Speed","Source frame","Repair spans"][mode-1]+"    ·    "+p.numKeys+(p.numKeys===1?" key":" keys"));
        status.text="Source rate  "+(r(4).value||l.containingComp.frameRate).toFixed(3)+" fps"+(r(4).value?"":" (comp)");
    }
    var legend=line(retime);
    label(legend,"● Direct",accent);label(legend,"● Interpolated",blue);label(legend,"● Repair",amber);
    hint(retime,"Speed is a percentage. Set frame key switches to Source frame mode at the playhead. Source frames start at zero.");
    btn(retime,"Remove current frame key",function(l){
        var r=effect(l,rt),p=r(3),t=l.containingComp.time,k=p.numKeys?p.nearestKeyIndex(t):0;
        if(!k||Math.abs(p.keyTime(k)-t)>0.000001)throw Error("No Source key on this frame.");
        p.removeKey(k);readTiming(l,r);
    });
    tabs.selection=motion;w.onResizing=w.onResize=function(){this.layout.resize();};w.layout.layout(true);
    if(w instanceof Window){w.center();w.show();}
})(this);
