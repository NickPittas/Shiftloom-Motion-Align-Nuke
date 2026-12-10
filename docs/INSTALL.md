# Install Shiftloom Motion Align for Nuke 17.1 on Linux

This package is for Linux x86-64. The plug-in was built and verified in Nuke 17.1v1.

## 1. Extract the plug-in

Download `ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-136c57f4.zip` to the destination PC. From the directory containing the ZIP, run:

```sh
mkdir -p "$HOME/.nuke"
unzip -n ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-136c57f4.zip -d "$HOME/.nuke"
```

The module should now be at `~/.nuke/ShiftloomMotionAlign/ShiftloomMotionAlignNuke17_1.so`. Keep the three bundled OpenCV libraries beside it. To verify the installed files, run:

```sh
(cd "$HOME/.nuke/ShiftloomMotionAlign" && sha256sum -c SHA256SUMS)
```

## 2. Load the plug-in at startup

Append the following to `~/.nuke/init.py`. Create the file if needed, and keep any existing settings. Loading the module here registers the node when a saved script reopens.

```python
import os
import nuke

nuke.load(os.path.expanduser("~/.nuke/ShiftloomMotionAlign/ShiftloomMotionAlignNuke17_1.so"))
```

## 3. Add it to the Nodes menu and Tab search

Append the following to `~/.nuke/menu.py`. Create the file if needed.

```python
import nuke

nuke.menu("Nodes").addCommand(
    "Shiftloom/Motion Align",
    lambda: nuke.createNode("ShiftloomMotionAlign"),
)
```

Restart Nuke. Choose **Shiftloom → Motion Align** in the Nodes menu, or press **Tab** in the Node Graph and type **Motion Align**.

## 4. Connect and analyze

Connect the original footage to **Target** (input 0) and the generated footage to **Source** (input 1). The verified setup uses full-resolution, directly connected Reads with their input colorspaces set correctly, Raw disabled, and the project's color management set to **Nuke** with a **linear** working space. Click **Analyze** over the full Target range, then use an ordinary Write node for the result.

For a one-session load, run the `init.py` snippet in Nuke's Script Editor and then run `nuke.createNode("ShiftloomMotionAlign")`.
