# Remove the retired Nuke plug-ins on Linux

1. Let all jobs finish, save your work and close Nuke.
2. In `/usr/OFX/Nuke`, remove only `ShiftloomMotionAlign.ofx.bundle` and `ShiftloomFrameRepair.ofx.bundle`. If you installed into a custom OFX folder, remove those two bundles there. Leave other plug-ins and search paths alone.
3. If you installed the artist panel, remove only the following registration line from `~/.nuke/menu.py`.

   ```python
   import Shiftloom; Shiftloom.register()  # Shiftloom artist panel
   ```

4. Check for the installer marker `~/.nuke/Shiftloom/.shiftloom-panel`. Only if present, remove the installer’s files from that directory — `__init__.py`, `delivery.py`, `panel.py`, `preview.py`, `results.py`, `widgets.py` and the marker. Leave unrelated files intact.

Old scripts may open with missing nodes. Keep the originals and avoid saving over them. Preserve your media and Shiftloom result folders. A native replacement installer is still in development.
