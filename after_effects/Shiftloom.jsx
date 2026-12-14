// Dockable After Effects panel. The effects own rendering and saved results.
(function (host) {
    var w = host instanceof Panel ? host : new Window("palette", "Shiftloom", undefined, {resizeable:true});
    var ma = "Shiftloom Motion Align 2", fr = "Shiftloom Frame Repair", rt = "Shiftloom RIFE Retimer";
    w.orientation = "column"; w.alignChildren = ["fill","top"]; w.spacing = 8;
    var tabs = w.add("tabbedpanel"), motion = tabs.add("tab",undefined,"Motion Align"),
        repair = tabs.add("tab",undefined,"Frame Repair"), retime = tabs.add("tab",undefined,"RIFE Retimer");
    var status = w.add("statictext",undefined,"Select a Source layer.",{multiline:true}); status.preferredSize.height=42;
    function selected(){
        var c=app.project.activeItem;
        if(!(c instanceof CompItem)||c.selectedLayers.length!==1)throw Error("Select one Source layer.");
        var l=c.selectedLayers[0];
        if(l.locked||!l.source)throw Error("Select unlocked footage.");
        return l;
    }
    function run(fn){
        try{status.text="";app.beginUndoGroup("Shiftloom");fn(selected());}
        catch(e){status.text=e.toString();}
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
        c.spacing=6;c.margins=9;paint(c,cardBg);label(c,title,accent);return c;
    }
    function rect(g,x,y,wid,h,c){
        g.newPath();g.rectPath(x,y,wid,h);g.fillPath(brush(g,c));
    }
    function btn(p,title,fn,primary){
        var b=p.add("button",undefined,title);b.preferredSize.height=27;
        b.onClick=function(){run(fn);};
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
        plot.preferredSize=[292,82];plot.alignment=["fill","top"];
        var data=[],lo=0,hi=1,start=0,end=1,current=0,owner=null;
        function x(t,width){return 6+(width-12)*(t-start)/(end-start);}
        plot.onDraw=function(){
            var g=this.graphics,width=this.size.width,h=this.size.height;
            rect(g,0,0,width,h,ink);
            for(var k=1;k<4;k++)rect(g,6,k*15,width-12,1,cardBg);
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
                if(l!==owner)throw Error("Read settings for the selected layer first.");
                var c=l.containingComp,fd=c.frameDuration;
                var t=start+(end-start)*Math.max(0,Math.min(1,(e.clientX-6)/(plot.size.width-12)));
                current=c.time=Math.max(0,Math.min(c.duration-fd,Math.round(t/fd)*fd));
                plot.visible=false;plot.visible=true;
                status.text="Composition frame "+Math.round(current/fd);
            });
        });
        return function(l,points,text){
            var c=l.containingComp;
            start=Math.max(0,l.inPoint);end=Math.max(start+c.frameDuration,Math.min(l.outPoint,c.duration)-c.frameDuration);
            owner=l;current=c.time;data=points;lo=hi=data.length?data[0].v:0;
            for(var i=0;i<data.length;i++){
                lo=Math.min(lo,data[i].v);hi=Math.max(hi,data[i].v);
                start=Math.min(start,data[i].t);end=Math.max(end,data[i].t);
            }
            caption.text=text;plot.visible=false;plot.visible=true;
        };
    }
    paint(w,ink);w.margins=7;w.minimumSize=[365,560];
    status.graphics.foregroundColor=pen(status.graphics,muted);
    function field(g,s){g.add("statictext",undefined,s);var ed=g.add("edittext",undefined,"0");ed.characters=5;return ed;}
    function num(e){var v=Number(e.text);if(!/^-?\d+$/.test(e.text)||Math.abs(v)>1000000)throw Error("Enter a whole frame number.");return v;}
    function effect(l,name,create){
        var group=l.property("ADBE Effect Parade"),found=null;
        for(var i=1;i<=group.numProperties;i++)if(group(i).matchName===name){
            if(found)throw Error("Select a layer with one "+name+" effect.");found=group(i);
        }
        if(!found&&create)found=group.addProperty(name);
        if(!found)throw Error("Apply "+name+" first.");
        return found;
    }
    function show(f){f.selected=true;app.executeCommand(2163);}
    function edit(parent,name){
        parent.orientation="column";parent.alignChildren=["fill","top"];parent.spacing=7;paint(parent,ink);
        var top=line(parent);
        btn(top,"Apply / Open",function(l){var f=effect(l,name,true);sync(f,l);show(f);});
        btn(top,"Read settings",function(l){sync(effect(l,name),l);});
        var settings=card(parent,name===ma?"Alignment":"Repair settings");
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
            if(align){whole.value=!!f(6).value;follow.value=!!f(7).value;priority.selection=f(8).value-1;hold.value=!!f(34).value;at.text=String(f(35).value);}
            visibility();
            refresh(l,f,align);status.text="Loaded "+f.name;
        }
        btn(settings,"Apply settings",function(l){
            var n=align&&follow.value&&hold.value?num(at):0,f=effect(l,name,true);
            f(align?9:1).setValue(engine.selection.index+1);f(align?5:7).setValue(cuts.value?1:0);
            if(align){f(6).setValue(whole.value?1:0);f(7).setValue(follow.value?1:0);if(follow.value){f(8).setValue(priority.selection.index+1);f(34).setValue(hold.value?1:0);if(hold.value)f(35).setValue(n);}}
            sync(f,l);show(f);
        },true);
    }
    edit(motion,ma);edit(repair,fr);
    // Keep the effect on the existing outer layer. Only the container grows.
    // The inner layer keeps the real donor interval, including any Source trim.
    btn(motion,"Extend Source to Target",function(l){
        var c=l.containingComp,fx=effect(l,ma),index=fx(1).value;
        if(!index||index===l.index)throw Error("Choose a different Target layer in Effect Controls.");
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
        status.text="Source extended to Target. Run Analyse in Effect Controls.";
    },true);
    var matchGraph=graph(motion,"Manual matches"),repairGraph=graph(repair,"Repair markers");
    function refresh(l,f,align){
        var points=[],i,summary=[];
        if(align){
            for(i=10;i<34;i+=3)if(f(i).value){
                var t=f(i+1).value,s=f(i+2).value,idx=f(1).value;
                var ref=idx>0?l.containingComp.layer(idx):null;
                if(ref&&ref.source)points.push({t:ref.startTime+t*ref.source.frameDuration,v:s,c:amber});
                summary.push(t+" → "+s);
            }
            matchGraph(l,points,summary.length?summary.join("    "):"No manual matches");
        }else{
            var m=l.property("ADBE Marker");
            for(i=1;i<=m.numKeys;i++){
                var time=m.keyTime(i);if(time<l.inPoint||time>=l.outPoint)continue;
                points.push({t:time,v:0,c:amber});
            }
            repairGraph(l,points,points.length+" markers in range    ·    Click to seek");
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
    var pins=motion,g=line(pins);
    var target=field(g,"Target"),source=field(g,"Source");g=line(pins);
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
    btn(g,"Set",function(l){pin(l,false);});btn(g,"Remove",function(l){pin(l,true);});
    function hint(p,s){var txt=p.add("statictext",undefined,s,{multiline:true});txt.preferredSize=[315,55];}
    hint(motion,"In Effect Controls choose Target and Effects & Masks, then Analyse. Create RIFE Retimer exports the saved timing as editable Source frame keys.");
    hint(repair,"Analyse in Effect Controls adds layer markers. Generate bakes repairs. Create RIFE Retimer uses the current marker frames instead.");
    btn(repair,"Create RIFE Retimer",function(l){
        var original=effect(l,fr),idx=original.propertyIndex,markers=l.property("ADBE Marker"),fd=l.source.frameDuration;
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
        status.text="Created "+runs.length+" repair spans.";show(fx(idx));
    },true);
    retime.orientation="column";retime.alignChildren=["fill","top"];paint(retime,ink);
    var actions=line(retime);
    btn(actions,"Apply / Open",function(l){
        var r=effect(l,rt,true);if(!r(4).value)r(4).setValue(1/l.source.frameDuration);
        readTiming(l,r);show(r);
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
    var timingGraph=graph(retime,"Timing");
    function readTiming(l,r){
        var points=[],mode=r(1).value,p=r(mode===3?5:mode===2?3:2),i,v;
        rate.text=String(r(2).value);position.text=String(r(3).value);
        for(i=1;i<=p.numKeys;i++){
            v=p.keyValue(i);
            points.push({t:p.keyTime(i),v:v,c:mode===3?amber:mode===2&&Math.abs(v-Math.round(v))>1e-7?blue:accent,join:mode!==3});
        }
        timingGraph(l,points,["Speed","Source frame","Repair spans"][mode-1]+"    ·    "+points.length+" keys");
        status.text="Source rate  "+(r(4).value||l.containingComp.frameRate).toFixed(3)+" fps";
    }
    var legend=line(retime);
    label(legend,"● Direct",accent);label(legend,"● Interpolated",blue);label(legend,"● Repair",amber);
    hint(retime,"Speed is a percentage. Set frame key switches to Source frame mode at the playhead. Source frames start at zero.");
    tabs.selection=motion;w.onResizing=w.onResize=function(){this.layout.resize();};w.layout.layout(true);
    if(w instanceof Window){w.center();w.show();}
})(this);
