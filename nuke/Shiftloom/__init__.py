"""Install the dock only in interactive Nuke."""


def register():
    import nuke

    if not nuke.GUI:
        return
    from nukescripts import panels

    from . import delivery

    tools = nuke.menu("Nodes")
    for name, create in (
        ("MotionAlign", delivery.create),
        ("FrameRepair", delivery.create_repair),
    ):
        path = "Shiftloom/Shiftloom" + name
        if tools.findItem(path):
            tools.removeItem(path)
        tools.addCommand(path, create)
    identifier = "com.shiftloom.NukePanel"
    panels.registerWidgetAsPanel(
        "__import__('Shiftloom.panel', fromlist=['Panel']).Panel",
        "Shiftloom",
        identifier,
    )

    def show():
        return panels.restorePanel(identifier)

    nuke.menu("Nuke").addCommand("Shiftloom/Open selected node panel", show)
    nuke.menu("Nodes").addCommand("Shiftloom/Open selected node panel", show)
