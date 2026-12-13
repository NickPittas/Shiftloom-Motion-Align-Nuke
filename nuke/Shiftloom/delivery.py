"""One Nuke Group. The solver works in Target time, Retime owns delivery."""

import nuke

CLASS = "OFXcom.shiftloom.MotionAlign_v1"
MODES = ["Source", "Target", "User Defined"]


def solver(node):
    if node.Class() == "Group" and node.knob("shiftloomRange"):
        op = node.node("Solve")
        if op and op.Class() == CLASS:
            return op
    return node


# Keep an empty optional Group input physically disconnected from the OFX.
# Nuke can otherwise report it as connected during a background render.
# Persist this short callback in the group so saved scripts remain portable.
INPUT_CHANGE = """if nuke.thisKnob().name() == 'inputChange':
    group = nuke.thisNode()
    op = group.node('Solve')
    if op is not None:
        mask = group.node('Mask') if group.input(2) is not None else None
        if op.input(2) != mask:
            with group:
                op.setInput(2, mask)
"""


def bind_ranges(op):
    for role in ("Source", "Target"):
        for end in ("first", "last"):
            op[role.lower() + end.title()].setExpression(f"{role}.{end}_frame")


def create_repair():
    undo = nuke.Undo()
    undo.begin("Create Frame Repair")
    try:
        node = nuke.createNode("OFXcom.shiftloom.FrameRepair_v1", inpanel=False)
        node["sourceFirst"].setExpression("input.first_frame")
        node["sourceLast"].setExpression("input.last_frame")
        return node
    finally:
        undo.end()


def create():
    undo = nuke.Undo()
    undo.begin("Create Motion Align")
    try:
        group = nuke.createNode("Group", inpanel=False)
        try:
            group.setName("ShiftloomMotionAlign", uncollide=True)
            group.addKnob(nuke.Tab_Knob("shiftloom", "Motion Align"))
            mode = nuke.Enumeration_Knob("shiftloomRange", "Output range", MODES)
            group.addKnob(mode)
            mode.setValue("Target")
            for key, label, initial in (
                ("rangeStart", "Start", nuke.root().firstFrame()),
                ("rangeEnd", "End", nuke.root().lastFrame()),
            ):
                field = nuke.Int_Knob(key, label)
                group.addKnob(field)
                field.setValue(int(initial))
                field.setTooltip("Used only for User Defined output.")
            with group:
                inputs = [
                    nuke.nodes.Input(name=name, number=i)
                    for i, name in enumerate(("Source", "Target", "Mask"))
                ]
                op = nuke.createNode(CLASS, inpanel=False)
                op.setName("Solve")
                for i, link in enumerate(inputs[:2]):
                    op.setInput(i, link)
                op.setInput(2, inputs[2] if group.input(2) else None)
                bind_ranges(op)
                delivery = nuke.nodes.Retime(name="Delivery", inputs=[op])
                # OFX rows are discrete, even when the solver synthesized a donor.
                delivery["filter"].setValue("nearest")
                delivery["disable"].setExpression(
                    "![string length [value Solve.manifest]]"
                )
                for end, custom in (("first", "rangeStart"), ("last", "rangeEnd")):
                    for side in ("input", "output"):
                        key = side + "." + end
                        delivery[key + "_lock"].setValue(True)
                        expr = f"Target.{end}_frame"
                        if side == "output":
                            expr = (
                                f"parent.shiftloomRange==0 ? Source.{end}_frame : "
                                f"parent.shiftloomRange==1 ? {expr} : parent.{custom}"
                            )
                        delivery[key].setExpression(expr)
                nuke.nodes.Output(inputs=[delivery])
            for key in (
                "analyse",
                "status",
                "sampling",
                "detectCuts",
                "followPerformance",
                "priority",
                "pairs",
                "holdEnabled",
                "holdFrame",
                "resultsFolder",
            ):
                link = nuke.Link_Knob(key, op[key].label())
                link.makeLink("Solve", key)
                group.addKnob(link)
            group["knobChanged"].setValue(INPUT_CHANGE)
            group.setSelected(True)
            return group
        except Exception:
            nuke.delete(group)
            raise
    finally:
        undo.end()
