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
