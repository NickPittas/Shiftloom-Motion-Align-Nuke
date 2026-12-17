import nuke

toolbar = nuke.menu("Nodes").addMenu("Shiftloom")
toolbar.addCommand("Motion Align", "nuke.createNode('ShiftloomMotionAlign')")
toolbar.addCommand("Frame Repair", "nuke.createNode('ShiftloomFrameRepairNDK')")
toolbar.addCommand("RIFE Retimer", "nuke.createNode('ShiftloomRetime')")


def _shiftloom_speed_curve():
    node = nuke.thisNode()
    # Store on the node so command-line renders use the same time map.
    node["mappedTime"].setExpression("pivot + speed.integrate(pivot, frame)")


nuke.addOnUserCreate(_shiftloom_speed_curve, nodeClass="ShiftloomRetime")


def _shiftloom_motion_align_defaults():
    # Interactive creation only (Nuke does not run onUserCreate when a script loads). Older scripts have no
    # analysis knob and keep "Use saved settings"; a new Motion Align node starts on General.
    node = nuke.thisNode()
    node["analysis"].setValue("General")
    node["analysis_set"].setValue(True)
    node["analysis_last"].setValue(1)


nuke.addOnUserCreate(_shiftloom_motion_align_defaults, nodeClass="ShiftloomMotionAlign")


def _shiftloom_engine_pick():
    # An engine change (dock or the node's own Properties, dock open or closed) writes or clears the memory line in the status.
    if nuke.thisKnob().name() != "engine":
        return
    native = __import__("shiftloom_native.native", fromlist=["apply_status"])
    node = nuke.thisNode()
    native.apply_status(node, native.free_mib())


nuke.addKnobChanged(_shiftloom_engine_pick, nodeClass="ShiftloomMotionAlign")
nuke.addKnobChanged(_shiftloom_engine_pick, nodeClass="ShiftloomFrameRepairNDK")
