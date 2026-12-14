import nuke

toolbar = nuke.menu("Nodes").addMenu("Shiftloom")
toolbar.addCommand("Motion Align", "nuke.createNode('ShiftloomMotionAlign')")
toolbar.addCommand("Frame Repair", "nuke.createNode('ShiftloomFrameRepairNDK')")
toolbar.addCommand("RIFE Retimer", "nuke.createNode('ShiftloomRetime')")
