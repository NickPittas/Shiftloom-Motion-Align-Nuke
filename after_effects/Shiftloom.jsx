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
    function btn(p,label,fn){var b=p.add("button",undefined,label);b.onClick=function(){run(fn);};return b;}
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
        parent.orientation="column";parent.alignChildren=["fill","top"];parent.spacing=9;
        var top=line(parent);
        btn(top,"Apply / Open",function(l){var f=effect(l,name,true);sync(f);show(f);});
        btn(top,"Read settings",function(l){sync(effect(l,name));});
        var g=line(parent);g.add("statictext",undefined,"Engine");
        var align=name===ma;
        var engine=g.add("dropdownlist",undefined,align?["Automatic","RIFE CPU","RIFE CUDA","Whole frames","FFmpeg"]:["FFmpeg","RIFE CPU","RIFE CUDA"]);
        engine.selection=2;
        g=line(parent);
        var cuts=g.add("checkbox",undefined,align?"Detect cuts":"Protect cuts");cuts.value=!align;
        var whole,follow,priority,hold,at;
        if(align){
            whole=g.add("checkbox",undefined,"Whole frames");follow=g.add("checkbox",undefined,"Follow performance");
            g=line(parent);g.add("statictext",undefined,"Follow priority");priority=g.add("dropdownlist",undefined,["Face","Lips"]);priority.selection=0;
            var priorityRow=g;
            g=line(parent);hold=g.add("checkbox",undefined,"Hold after");at=field(g,"Target frame");
        }
        function visibility(){
            if(!align)return;
            priorityRow.enabled=follow.value;
            hold.enabled=follow.value;
            at.enabled=follow.value&&hold.value;
            engine.enabled=!whole.value;
        }
        if(align){follow.onClick=hold.onClick=whole.onClick=visibility;visibility();}
        function sync(f){
            engine.selection=f(align?9:1).value-1;cuts.value=!!f(align?5:7).value;
            if(align){whole.value=!!f(6).value;follow.value=!!f(7).value;priority.selection=f(8).value-1;hold.value=!!f(34).value;at.text=String(f(35).value);}
            visibility();
            status.text="Loaded "+f.name;
        }
        btn(parent,"Apply settings",function(l){
            var n=align&&follow.value&&hold.value?num(at):0,f=effect(l,name,true);
            f(align?9:1).setValue(engine.selection.index+1);f(align?5:7).setValue(cuts.value?1:0);
            if(align){f(6).setValue(whole.value?1:0);f(7).setValue(follow.value?1:0);if(follow.value){f(8).setValue(priority.selection.index+1);f(34).setValue(hold.value?1:0);if(hold.value)f(35).setValue(n);}}
            sync(f);show(f);
        });
    }
    edit(motion,ma);edit(repair,fr);
    var pins=motion.add("panel",undefined,"Manual matches"),g=line(pins);
    var target=field(g,"Target"),source=field(g,"Source");g=line(pins);
    function pin(l,remove){
        var f=effect(l,ma),t=num(target),s=num(source),slot=0;
        for(var i=10;i<34;i+=3){
            if(f(i).value&&f(i+1).value===t){slot=i;break;}
            if(!f(i).value&&!slot&&!remove)slot=i;
        }
        if(!slot)throw Error(remove?"No matching Target frame.":"All eight matches are in use.");
        if(!remove){f(slot+1).setValue(t);f(slot+2).setValue(s);}
        f(slot).setValue(remove?0:1);status.text="Run Analyse to apply matches.";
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
    });
    retime.orientation="column";retime.alignChildren=["fill","top"];
    btn(retime,"Apply RIFE Retimer",function(l){var r=effect(l,rt,true);if(!r(4).value)r(4).setValue(1/l.source.frameDuration);show(r);});
    hint(retime,"Use Speed for a constant rate or animate Source frame for a time remap. Source frames start at zero. Fractional frames use RIFE CUDA.");
    tabs.selection=motion;w.onResizing=w.onResize=function(){this.layout.resize();};w.layout.layout(true);
    if(w instanceof Window){w.center();w.show();}
})(this);
