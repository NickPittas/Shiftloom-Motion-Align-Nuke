"""Docked controls for the native Shiftloom nodes. All edits live on the node."""

import json
import math
import os
import subprocess
import sys
import tempfile
import threading
import weakref

import nuke
from nukescripts import panels
from .widgets import C, G, W, Qt, STYLE, SEA, BLUE, GOLD, ROSE, Strip, button, card, number, row
from .results import Snapshot, frames, groups, pairs, span

PANEL_ID = "com.shiftloom.native.controls"
MOTION = "ShiftloomMotionAlign"
REPAIR = "ShiftloomFrameRepairNDK"
_requested = None
_panel = None
_live_docks = weakref.WeakSet()  # every Dock; the motion docks show the live picture of a running Analyse
_live_pending = False            # one main-thread request at a time


# Engine memory warning (MT1). Warn only: a red engine can still be picked; a real out-of-memory keeps its own error.
RED = "#ff6b6b"
WARN = "Not enough graphics memory for "
_GPU_ENGINES = ("GIMM-VFI", "BiM-VFI", "RIFE CUDA")


def free_mib():
    """Free memory of the NVIDIA card in MiB. None = ambiguous (several cards) or the reading failed or timed out;
    -1 = no NVIDIA card or no working driver."""
    try:
        done = subprocess.run(
            ["nvidia-smi", "--query-gpu=memory.free", "--format=csv,noheader,nounits"],
            capture_output=True, text=True, timeout=5,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0) if sys.platform == "win32" else 0)
    except FileNotFoundError:
        return -1
    except Exception:  # timeout or any other start error: never turns everything red
        return None
    lines = [line.strip() for line in done.stdout.splitlines() if line.strip()]
    if not lines:
        return -1
    try:
        values = [int(line) for line in lines]
    except ValueError:
        return -1
    return values[0] if len(values) == 1 else None


def source_size(node):
    # The Source the engine interpolates: Motion Align input 1 (Target is input 0), Frame Repair input 0.
    try:
        src = node.input(1 if node.Class() == MOTION else 0)
        if src is None:
            return None
        w, h = src.width(), src.height()
        return (w, h) if w > 0 and h > 0 else None
    except Exception:
        return None


def rife_reserve_gib():
    base = os.environ.get("SHIFTLOOM_PLUGIN_RUNTIME")
    if not base:
        if sys.platform == "win32":
            base = os.environ.get("LOCALAPPDATA")
        else:
            base = os.environ.get("XDG_DATA_HOME") or (os.path.join(os.environ["HOME"], ".local", "share") if os.environ.get("HOME") else "")
        base = os.path.join(base, "ShiftloomPlugins", "runtime") if base else ""
    try:
        with open(os.path.join(base, "rife-profiles", "cuda.json"), "rb") as f:
            return int(json.load(f)["reserve_bytes"]) / 1024 ** 3
    except Exception:
        return None


def need_gib(engine, w, h):
    # Fits through the measured peak-reserved points (docs/notes/vfi-gimm-memory-result.md); same padding and tile rule as vfi_worker.py.
    if engine == "GIMM-VFI":
        pad = 32  # GIMM_PAD
        return 5.40 + 0.42 * (-(-w // pad) * pad) * (-(-h // pad) * pad) / 1e6
    if engine == "BiM-VFI":
        pad = 128  # 2 ** (BIM_PYR_LEVEL + 1)
        pw, ph = -(-w // pad) * pad, -(-h // pad) * pad
        n = 1
        while n * n * (1920 * 1152) < pw * ph:  # BIM_REF_PIXELS
            n += 1
        mpx = pw * ph / 1e6
        return 3.92 * mpx if n == 1 else 0.73 + 2.40 * mpx
    if engine == "RIFE CUDA":
        return rife_reserve_gib()
    return None


def is_red(engine, w, h, free):
    if engine not in _GPU_ENGINES:
        return False
    if free is None:
        return False
    if free < 0:
        return True
    if w is None or h is None:
        need = rife_reserve_gib() if engine == "RIFE CUDA" else None
    else:
        need = need_gib(engine, w, h)
    if need is None:
        return False
    return free / 1024 < need * (1.0 if engine == "RIFE CUDA" else 1.05)


def node_red(node, engine, free):
    size = source_size(node)
    return is_red(engine, size[0] if size else None, size[1] if size else None, free)


def warn_text(engine):
    return WARN + engine + "."


def paint(combo, node, free):
    """Red items in the engine list; the closed combo is red only while a red engine is selected (selector-scoped, popup stays normal)."""
    brush = G.QBrush(G.QColor(RED))
    selected = False
    for i in range(combo.count()):
        red = node_red(node, combo.itemText(i), free)
        combo.setItemData(i, brush if red else None, Qt.ForegroundRole)
        if red and i == combo.currentIndex():
            selected = True
    style = "QComboBox { color: %s; } QComboBox QAbstractItemView { color: #ebeff3; }" % RED if selected else ""
    if combo.styleSheet() != style:
        combo.setStyleSheet(style)


def apply_status(node, free):
    # Only an engine change writes or clears the line; nothing else touches the status.
    engine = node["engine"].value()
    status = node["status"]
    if node_red(node, engine, free):
        text = warn_text(engine)
        if status.value() != text:
            status.setValue(text)
    elif status.value().startswith(WARN):
        status.setValue("")


def open_panel(node):
    global _requested, _panel
    _requested = node
    pane = nuke.getPaneFor(PANEL_ID) or nuke.getPaneFor("Properties.1")
    if _panel is None:
        _panel = panels.registerWidgetAsPanel(
            "__import__('shiftloom_native.native', fromlist=['Dock']).Dock",
            "Shiftloom", PANEL_ID, True)
    _panel.addToPane(pane)


def playhead():
    frame = nuke.root().knob("frame")
    return int(frame.value()) if frame is not None else nuke.frame()


def label(text="", name="", wrap=False):
    w = W.QLabel(text)
    w.setObjectName(name)
    w.setTextFormat(Qt.PlainText)
    w.setWordWrap(wrap)
    if wrap:
        w.setMinimumWidth(1)
    return w


def motion_mapping(node, active_view=1):
    node["shiftloomReadMapping"].execute()
    mapping = {}
    keys = {}
    has_keys = False
    source_range = None
    source = None
    for line in node["shiftloomRows"].getText().splitlines():
        if line.startswith("@ "):
            _, start, end, view = line.split(" ", 3)
            source = int(start), int(end)
            continue
        index, t, a, b, method, flag, fraction, keyed, key_time = line.split()
        if int(index) != active_view:
            continue
        source_range = source
        mapping[int(t)] = int(a) + (int(b) - int(a)) * float(fraction)
        if keyed != "-1":
            has_keys = True
            if keyed == "1":
                keys[int(t)] = float(key_time)
    return mapping, source_range, keys if has_keys else None


def analysed_interpolator(node, active_view=1):
    # The engine the saved record was analysed with: the per-row method name of the active view (Direct and Manual rows carry none).
    # A view with a key list (column 8 is not -1) names no method per row, so the engine knob decides.
    for line in node["shiftloomRows"].getText().splitlines():
        parts = line.split()
        if len(parts) == 9 and parts[0] == str(active_view) and parts[7] != "-1":
            engine = node.knob("engine")
            engine = engine.value() if engine is not None else ""
            return engine if engine in ("GIMM-VFI", "BiM-VFI") else "RIFE"
        if len(parts) == 9 and parts[0] == str(active_view) and parts[4] in ("GIMM-VFI", "BiM-VFI"):
            return parts[4]
    return "RIFE"


def retimer_times(node, mapping, source_range, keys=None):
    first, last = min(mapping), max(mapping)
    mode = node["shiftloomRange"].value()
    if mode == "Source" and source_range:
        lo, hi = source_range
    elif mode == "User Defined":
        lo, hi = int(node["rangeStart"].value()), int(node["rangeEnd"].value())
    else:
        lo, hi = first, last
    if hi < lo or hi - lo > 1000000:
        raise ValueError("Check the output range.")
    width = hi - lo
    if keys is None:
        times = [(f, mapping[first + ((f-lo)*(last-first)+width//2)//width if width else first])
                 for f in range(lo, hi+1)]
        return lo, hi, times
    # Keys: each keyed Target row goes to its output frame. Two keys on one frame keep the first, except that the last key always wins.
    def key_frame(row):
        if last == first:
            return lo
        return lo + ((row - first) * width + (last - first) // 2) // (last - first)
    ordered = sorted(keys)
    placed = {}
    for row in ordered:
        frame = key_frame(row)
        if frame not in placed or row == ordered[-1]:
            placed[frame] = keys[row]
    return lo, hi, sorted(placed.items())


def place_retimer(node, update, active_view=1):
    owner = node
    source = owner.input(1)
    if source is None:
        raise ValueError("Connect Source first.")
    mapping, source_range, keys = motion_mapping(owner, active_view)
    if not mapping:
        return None
    lo, hi, times = retimer_times(owner, mapping, source_range, keys)
    with (nuke.toNode(owner.fullName().rsplit(".", 1)[0]) if "." in owner.fullName() else nuke.root()):
        nuke.Undo.begin("Update Retimer from analysis" if update else "Create Retimer")
        try:
            node = None
            if update:
                for candidate in nuke.allNodes("ShiftloomRetime"):
                    tag = candidate.knob("shiftloomOwner")
                    if tag is not None and tag.value() == owner.fullName():
                        node = candidate
                        break
            if node is None:
                node = nuke.nodes.ShiftloomRetime(inputs=[source], xpos=owner.xpos()+150, ypos=owner.ypos())
                if update:
                    tag = nuke.String_Knob("shiftloomOwner", "")
                    tag.setFlag(nuke.INVISIBLE)
                    node.addKnob(tag)
                    tag.setValue(owner.fullName())
            else:
                node.setInput(0, source)
            node["mode"].setValue(1)
            node["interpolator"].setValue(analysed_interpolator(owner, active_view))
            node["first"].setValue(lo)
            node["last"].setValue(hi)
            node["useRange"].setValue(True)
            curve = node["sourceFrame"]
            curve.clearAnimated()
            curve.setAnimated()
            for frame, at in times:
                curve.setValueAt(at, frame)
            if keys is not None:
                anim = curve.animation(0)
                anim.changeInterpolation(anim.keys(), nuke.LINEAR)
        except Exception:
            nuke.Undo.cancel()
            raise
        else:
            nuke.Undo.end()
    return node


def auto_retimer(node_name):
    # Called from the end of the analysis, while Nuke still counts as executing: in the window, wait until it is done.
    if nuke.GUI and nuke.executing():
        C.QTimer.singleShot(100, lambda: auto_retimer(node_name))
        return
    try:
        node = nuke.toNode(node_name)
        if node is not None:
            place_retimer(node, True)
    except Exception as error:
        nuke.tprint("Motion Align: Retimer not updated: %s" % error)


def _live_path():
    # Same name as the Motion Align plug-in writes: the temp folder and the Nuke process id.
    return os.path.join(tempfile.gettempdir(), "shiftloom-live-%d.bmp" % os.getpid())


def _live_show():
    global _live_pending
    _live_pending = False
    for dock in list(_live_docks):
        try:
            if getattr(dock, "motion", False) and dock.isVisible():
                dock.show_live()
        except Exception:  # a deleted dock or an unreadable picture never reaches the analysis
            pass


def _live():
    # Render progress callback. The analysis may call it on its render thread; the widgets are touched on the main thread only.
    global _live_pending
    try:
        if threading.current_thread() is threading.main_thread():
            _live_show()
        elif not _live_pending:
            _live_pending = True
            nuke.executeInMainThread(_live_show)
    except Exception:
        _live_pending = False


class Dock(W.QScrollArea):
    def __init__(self):
        super().__init__()
        self.setWidgetResizable(True)
        self.setMinimumSize(300, 360)
        self.setFrameShape(W.QFrame.NoFrame)
        self.node = None
        self.busy = False
        self.free = None
        self.painted_size = False
        self.live = None
        _live_docks.add(self)
        self.timer = C.QTimer(self)
        self.timer.timeout.connect(self.refresh)
        self.timer.start(350)
        self.setWidget(label("Select a Motion Align or Frame Repair node."))
        C.QTimer.singleShot(0, self.refresh)

    def refresh(self):
        global _requested
        if self.busy or (self.node is not None and not self.isVisible()):
            return
        try:
            selected = [n for n in nuke.selectedNodes() if n.Class() in (MOTION, REPAIR)]
            node = _requested or (selected[0] if len(selected) == 1 else self.node)
            _requested = None
            if node is None:
                return
            if node != self.node:
                self.build(node)
            self.sync()
        except Exception as error:
            if isinstance(self.widget(), W.QLabel):
                self.widget().setText(str(error))
            if hasattr(self, "message"):
                self.message.show()
                self.message.setText(str(error))
            try:
                self.node.name()
            except (ValueError, RuntimeError, ReferenceError, AttributeError):
                self.node = None
                self.widget().setEnabled(False)

    def invoke(self, action):
        if self.busy:
            return
        self.busy = True
        self.message.clear()
        self.message.hide()
        try:
            action()
            self.sync()
        except Exception as error:
            self.message.show()
            self.message.setText(str(error))
        finally:
            self.hide_live()
            self.busy = False

    def show_live(self):
        # The picture of the running Analyse, read from the live file. No file, or a file that is not a picture, shows nothing.
        if self.live is None:
            return
        try:
            with open(_live_path(), "rb") as handle:
                data = handle.read()
        except OSError:
            return
        pixmap = G.QPixmap()
        if not data or not pixmap.loadFromData(data):
            return
        width = self.viewport().width() - 24
        if 0 < width < pixmap.width():
            pixmap = pixmap.scaledToWidth(width, Qt.SmoothTransformation)
        caption = data[-48:].decode("ascii", "ignore").strip()
        self.live_picture.setPixmap(pixmap)
        self.live_picture.setFixedHeight(pixmap.height())
        self.live_caption.setText(caption.replace(" - AI ", " \u00b7 AI ") if caption.startswith("Plate") else "")
        self.live.show()
        self.widget().layout().activate()  # place it now: the event loop does not run during the analysis
        self.live.repaint()

    def hide_live(self):
        if self.live is None:
            return
        try:
            self.live_picture.clear()
            self.live_caption.setText("")
            self.live.hide()
        except RuntimeError:
            pass  # the Qt widgets are already deleted

    def action(self, title, action, style=""):
        return button(title, lambda: self.invoke(action), style)

    def command(self, title, key, style=""):
        def run():
            if key in ("analyze", "analyse", "generate"):
                self.measure()  # right before the run starts
                self.status.setText("Analysing\u2026" if key != "generate" else "Generating\u2026")  # sync() puts the final line back
                self.status.repaint()
            self.node[key].execute()

        b = self.action(title, run, style)
        b.setVisible(self.node.knob(key) is not None)
        return b

    def measure(self):
        self.free = free_mib()
        self.painted_size = source_size(self.node)
        self.paint_engine()

    def paint_engine(self):
        combo = self.controls.get("engine")
        if combo is not None:
            paint(combo, self.node, self.free)

    def write(self, key, value):
        k = self.node[key]
        if k.value() != value:
            k.setValue(value)

    def control(self, key, title):
        owner = self.node
        k = owner.knob(key)
        if k is None:
            return None
        if k.Class() == "Enumeration_Knob":
            w = W.QComboBox()
            w.addItems(k.values())
            w.textActivated.connect(lambda value: self.invoke(lambda: self.write(key, value)))
        elif k.Class() == "Boolean_Knob":
            w = W.QCheckBox(title)
            w.clicked.connect(lambda value: self.invoke(lambda: self.write(key, value)))
        elif key in ("hold_frame", "rangeStart", "rangeEnd"):
            w = number(-2147483648, 2147483647, 1, title)
            w.editingFinished.connect(lambda: owner == self.node and self.invoke(lambda: self.write(key, w.value())))
        else:
            w = W.QLineEdit()
            w.setPlaceholderText(title)
            w.editingFinished.connect(lambda: owner == self.node and w.isModified() and self.invoke(lambda: self.write(key, w.text())))
        w.setAccessibleName(title)
        w.setToolTip(k.tooltip())
        self.controls[key] = w
        return w

    def build(self, node):
        self.hide_live()
        self.node = node
        self.motion = node.Class() == MOTION
        self.controls = {}
        self.record = None
        self.view = None
        self.source = None
        self.rows = {}
        body = W.QWidget()
        body.setObjectName("loom")
        body.setStyleSheet(STYLE + """
#loom QSpinBox:disabled {color:#82919b;border:1px solid #303a41}
#loom QCheckBox:disabled {color:#5c6a73}
#loom QCheckBox::indicator {width:12px;height:12px;border:1px solid #536474;background:#141c21;border-radius:3px}
#loom QCheckBox::indicator:checked {background:#47daca;border-color:#47daca}
""")
        layout = W.QVBoxLayout(body)
        layout.setContentsMargins(8, 8, 8, 8)
        layout.setSpacing(7)
        self.name = label(wrap=True)
        row(layout, label("Motion Align" if self.motion else "Frame Repair", "heading"), None, self.name)
        main = card(layout)
        engine = self.control("engine", "Engine")
        if self.motion:
            form = W.QGridLayout()
            form.setHorizontalSpacing(12)
            form.setVerticalSpacing(8)
            form.setColumnStretch(1, 1)
            main.addLayout(form)
            if engine:
                form.addWidget(label("Engine"), 0, 0)
                form.addWidget(engine, 0, 1)

            options = W.QHBoxLayout()
            options.addWidget(self.control("detect_cuts", "Detect cuts"))
            options.addStretch()
            options.addWidget(self.control("whole_frames", "Whole frames"))
            self.analysis = None
            self.mask_channel = None
            output_row = 4
            if node.knob("analysis"):
                # Analysis mode (T13e). The legacy follow/priority knobs stay in the script but are not shown.
                output_row = 6
                self.analysis = W.QComboBox()
                self.analysis.addItems(node["analysis"].values())
                self.analysis.setAccessibleName("Analysis")
                self.analysis.setToolTip(node["analysis"].tooltip())
                self.analysis.activated.connect(lambda index: self.invoke(lambda: self.choose_analysis(index)))
                self.analysis_active = label()
                selector = W.QHBoxLayout()
                selector.addWidget(self.analysis, 1)
                selector.addWidget(self.analysis_active)
                form.addWidget(label("Analysis"), 2, 0)
                form.addLayout(selector, 2, 1)
                line_up = self.control("line_up", "Line up by body tracking")
                if line_up is not None:
                    form.addWidget(line_up, 3, 1)
                self.mask_channel = self.control("mask_channel", "Mask channel")
                if self.mask_channel is not None:
                    self.mask_label = label("Mask channel")
                    form.addWidget(self.mask_label, 4, 0)
                    form.addWidget(self.mask_channel, 4, 1)
                form.addWidget(self.control("hold_enabled", "Hold after"), 5, 0)
                form.addWidget(self.control("hold_frame", "Target frame"), 5, 1, Qt.AlignLeft)
            else:
                follow = self.control("follow_performance", "Follow performance")
                if follow:
                    options.addStretch()
                    options.addWidget(follow)
                if node.knob("priority"):
                    self.priority_label = label("Follow priority")
                    form.addWidget(self.priority_label, 2, 0)
                    form.addWidget(self.control("priority", "Follow priority"), 2, 1)
                    form.addWidget(self.control("hold_enabled", "Hold after"), 3, 0)
                    form.addWidget(self.control("hold_frame", "Target frame"), 3, 1, Qt.AlignLeft)
            form.addLayout(options, 1, 0, 1, 2)

            form.addWidget(label("Output range"), output_row, 0)
            output = W.QHBoxLayout()
            output.addWidget(self.control("shiftloomRange", "Output range"), 1)
            output.addWidget(self.control("rangeStart", "Output start"))
            output.addWidget(self.control("rangeEnd", "Output end"))
            form.addLayout(output, output_row, 1)
            main.addWidget(self.command("Analyze", "analyze", "main"))
        else:
            row(main, "Engine", engine, None, self.control("protectCuts", "Protect cuts"))
            row(main, self.command("Analyze", "analyse"), self.command("Generate", "generate", "main"))
        if node.knob("generate") or node.knob("follow_performance"):
            main.addWidget(self.action("Create Retimer", self.create_retimer))
        if self.motion and node.knob("follow_performance"):
            main.addWidget(self.action("Reset to analysis", self.reset_retimer))
        self.status = label(wrap=True)
        main.addWidget(self.status)
        self.live = None
        if self.motion:
            # Picture of the running Analyse (show_live). Hidden except while it runs, so the dock is unchanged otherwise.
            self.live = W.QWidget()
            live = W.QVBoxLayout(self.live)
            live.setContentsMargins(0, 0, 0, 0)
            self.live_picture = W.QLabel()
            self.live_picture.setAlignment(Qt.AlignCenter)
            self.live_caption = label()
            self.live_caption.setAlignment(Qt.AlignCenter)
            live.addWidget(self.live_picture)
            live.addWidget(self.live_caption)
            self.live.hide()
            main.addWidget(self.live)
        self.message = label(wrap=True)
        self.message.hide()
        self.message.setStyleSheet("color:" + ROSE)
        layout.addWidget(self.message)
        result = card(layout)
        self.summary = label()
        row(result, "Mapping" if self.motion else "Repairs", None, self.summary)
        self.strip = Strip(self.motion)
        self.strip.seek.connect(lambda value: self.invoke(lambda: self.seek(value)))
        result.addWidget(self.strip)
        if self.motion:
            legend = label()
            legend.setTextFormat(Qt.RichText)
            legend.setText(f'<font color="{SEA}">● Direct</font>　<font color="{BLUE}">● Interpolated</font>　<font color="{GOLD}">● Manual</font>')
            result.addWidget(legend)
        self.current = label(wrap=True)
        result.addWidget(self.current)
        row(result, self.action("Target" if self.motion else "Original", lambda: self.preview(0)),
            self.action("Source", lambda: self.preview(1)) if self.motion else None,
            self.action("Output", lambda: self.preview(None)))
        edits = card(layout)
        self.field = "pairs" if self.motion else "frames"
        if self.motion:
            # Manual matches folds: header always shown; list and Set/Remove open only on click.
            toggle = W.QToolButton()
            toggle.setText("Manual matches")
            toggle.setToolButtonStyle(Qt.ToolButtonTextBesideIcon)
            toggle.setArrowType(Qt.RightArrow)
            toggle.setCheckable(True)
            toggle.setAutoRaise(True)
            toggle.setAccessibleName("Manual matches")
            pairs_body = W.QWidget()
            pairs_body.setVisible(False)

            def fold(shown):
                pairs_body.setVisible(shown)
                toggle.setArrowType(Qt.DownArrow if shown else Qt.RightArrow)

            toggle.toggled.connect(fold)
            edits.addWidget(toggle)
            edits.addWidget(pairs_body)
            edits = W.QVBoxLayout(pairs_body)
            edits.setContentsMargins(0, 0, 0, 0)
        else:
            edits.addWidget(label("Repair frames"))
        self.edit = self.control(self.field, "Target:Source pairs" if self.motion else "Frames or ranges")
        edits.addWidget(self.edit)
        self.a = number(-2147483648, 2147483647, playhead(), "Target frame" if self.motion else "First frame")
        self.b = number(-2147483648, 2147483647, playhead(), "Source frame" if self.motion else "Last frame")
        row(edits, "Target" if self.motion else "From", self.a, "Source" if self.motion else "To", self.b,
            self.action("Set" if self.motion else "Add", lambda: self.change(False)),
            self.action("Remove", lambda: self.change(True)))
        if self.motion or node.knob("generate"):
            edits.addWidget(label("Analyze to apply manual matches." if self.motion else "Generate to apply changes."))
        if node.knob("resultsFolder"):
            edits.addWidget(self.control("resultsFolder", "Legacy results folder"))
        row(layout, self.command("Storage…", "shiftloomStorage"),
            self.command("Clear memory cache", "clearMotionCache") if self.motion else None)
        layout.addStretch()
        self.setWidget(body)
        self.measure()  # dock open or node change

    def create_retimer(self):
        self.sync()
        owner = self.node
        source = owner.input(1 if self.motion else 0)
        if source is None:
            raise ValueError("Connect Source first.")
        if self.motion:
            if not self.rows:
                raise ValueError("Analyze first.")
            node = place_retimer(owner, False, self.view)
            if node is not None:
                node.showControlPanel()
            return
        runs = groups(frames(owner["frames"].getText()))
        if not runs:
            raise ValueError("Analyze or enter frames first.")
        if any(a <= source.firstFrame() or b >= source.lastFrame() for a, b in runs):
            raise ValueError("Each repair needs a good frame on both sides.")
        with (nuke.toNode(owner.fullName().rsplit(".", 1)[0]) if "." in owner.fullName() else nuke.root()):
            nuke.Undo.begin("Create Retimer")
            try:
                node = nuke.nodes.ShiftloomRetime(inputs=[source], xpos=owner.xpos()+150, ypos=owner.ypos())
                node["mode"].setValue(2)
                engine = owner["engine"].value()
                node["interpolator"].setValue(engine if engine in ("GIMM-VFI", "BiM-VFI") else "RIFE")
                for key, offset in (("before", -1), ("after", 1)):
                    curve = node[key]
                    curve.setAnimated()
                    for a, b in runs:
                        curve.setValueAt((a if offset < 0 else b) + offset, a)
                    anim = curve.animation(0)
                    anim.changeInterpolation(anim.keys(), nuke.CONSTANT)
                percent = node["repairPercent"]
                percent.setAnimated()
                for a, b in runs:
                    for frame in range(a, b + 1):
                        percent.setValueAt(-1, frame)
                anim = percent.animation(0)
                anim.changeInterpolation(anim.keys(), nuke.CONSTANT)
                node.showControlPanel()
            except Exception:
                nuke.Undo.cancel()
                raise
            else:
                nuke.Undo.end()

    def reset_retimer(self):
        self.sync()
        node = place_retimer(self.node, True, self.view)
        if node is None:
            raise ValueError("Analyze first.")
        node.showControlPanel()

    def choose_analysis(self, index):
        # Use saved settings (index 0) changes nothing: refresh the dock from the node and do not write knobs.
        if index == 0:
            self.sync_analysis()
            return
        self.node["analysis"].setValue(index)
        self.node["analysis_set"].setValue(True)

    def sync_analysis(self):
        n = self.node
        choice = int(n["analysis"].getValue())
        active = n["analysis_active"].getText() if n.knob("analysis_active") else ""
        names = n["analysis"].values()
        name = active.partition(": ")[2]
        derived = names.index(name) if name in names[1:] else 0
        mode = choice or derived  # 1 General, 2 People, 3 Face, 4 Lips, 5 Custom Mask; 0 = unknown
        self.analysis.blockSignals(True)
        try:
            if self.analysis.currentIndex() != choice:
                self.analysis.setCurrentIndex(choice)
        finally:
            self.analysis.blockSignals(False)
        self.analysis_active.setText(active)
        self.analysis_active.setVisible(choice == 0)
        if self.mask_channel is not None:
            self.mask_label.setVisible(mode == 5)
            self.mask_channel.setVisible(mode == 5)
        for key in ("hold_enabled", "hold_frame"):
            self.controls[key].setVisible(mode in (3, 4))
        self.controls["hold_frame"].setEnabled(bool(n["hold_enabled"].value()))
        if "line_up" in self.controls:
            self.controls["line_up"].setEnabled(mode in (1, 5))

    def change(self, remove):
        a, b = self.a.value(), self.b.value()
        text = self.node[self.field].getText()
        if self.motion:
            values = pairs("\n".join(text.split()))
            if remove:
                values.pop(a, None)
            else:
                values[a] = b
            value = " ".join(f"{t}:{s}" for t, s in sorted(values.items()))
        else:
            if b < a or b - a >= 4096:
                raise ValueError("Choose an ordered range of up to 4096 frames.")
            values = frames(text)
            if remove:
                values.difference_update(range(a, b + 1))
            else:
                values.update(range(a, b + 1))
            if len(values) > 4096:
                raise ValueError("Choose up to 4096 frames.")
            value = " ".join(span(*g) for g in groups(values))
        self.write(self.field, value)

    def preview(self, index):
        # Use the real Viewer and its colour pipeline. Never replace a connected input.
        viewer = nuke.activeViewer()
        source = self.node if index is None else self.node.input(index)
        if not viewer or source is None:
            raise ValueError("Open a Viewer and connect the requested input.")
        target = viewer.node()
        slot = next((i for i in range(10) if target.input(i) == source), None)
        if slot is None:
            slot = next((i for i in range(10) if target.input(i) is None), None)
            if slot is None or not target.setInput(slot, source):
                raise ValueError("No free Viewer input in this graph.")
        viewer.activateInput(slot)

    def seek(self, frame):
        if self.motion and frame in self.rows:
            self.a.setValue(frame)
            self.b.setValue(self.rows[frame][0][0])
        else:
            self.a.setValue(frame)
            self.b.setValue(frame)
        if self.motion and self.rows:
            lo, hi = self.output_range()
            width = self.strip.hi - self.strip.lo
            if hi < lo:
                raise ValueError("Check the output range.")
            frame = lo + ((frame - self.strip.lo) * (hi - lo) + width // 2) // width if width else lo
        nuke.frame(frame)

    def output_range(self):
        mode = self.node["shiftloomRange"].value()
        if mode == "Source" and self.source:
            return self.source
        if mode == "User Defined":
            return int(self.node["rangeStart"].value()), int(self.node["rangeEnd"].value())
        return self.strip.lo, self.strip.hi

    def read_rows(self, record, active_view):
        if not record:
            return {}
        if not self.motion:
            return Snapshot(record, False).rows
        self.node["shiftloomReadMapping"].execute()
        rows = {}
        source = None
        for line in self.node["shiftloomRows"].getText().splitlines():
            if line.startswith("@ "):
                _, start, end, view = line.split(" ", 3)
                source = int(start), int(end)
                continue
            index, t, a, b, method, flag, fraction, _keyed, _key_time = line.split()
            if int(index) != active_view:
                continue
            self.source = source
            donors = (int(a),) if a == b else (int(a), int(b))
            self.strip.mapping[int(t)] = int(a) + (int(b) - int(a)) * float(fraction)
            rows.setdefault(int(t), (donors, method, flag == "0"))
        if not rows:
            raise ValueError("No saved mapping for this view.")
        return rows

    def sync(self):
        n = self.node
        self.name.setText(self.name.fontMetrics().elidedText(n.name(), Qt.ElideLeft, 200))
        self.status.setText(n["status"].getText())
        if self.live is not None and self.live.isVisible() and not os.path.exists(_live_path()):
            self.hide_live()  # the analysis ended, also one started on this node outside the dock
        for key, w in self.controls.items():
            k = n[key]
            if isinstance(w, W.QCheckBox):
                w.setChecked(bool(k.value()))
            elif isinstance(w, W.QComboBox):
                w.setCurrentText(k.value())
                if key == "engine" and self.painted_size == source_size(n):
                    self.paint_engine()  # colour follows the selected engine from the cached reading
            elif not w.hasFocus():
                if isinstance(w, W.QSpinBox):
                    w.setValue(int(k.value()))
                else:
                    value = " ".join(k.getText().split()) if key == "frames" else k.getText()
                    if w.text() != value:
                        w.setText(value)
        if self.motion:
            if self.analysis is not None:
                self.sync_analysis()
            elif "priority" in self.controls:
                follow = bool(n.knob("follow_performance") and n["follow_performance"].value())
                self.priority_label.setVisible(follow)
                for key in ("priority", "hold_enabled", "hold_frame"):
                    self.controls[key].setVisible(follow)
                self.controls["hold_frame"].setEnabled(bool(n["hold_enabled"].value()))
            for key in ("rangeStart", "rangeEnd"):
                self.controls[key].setVisible(n["shiftloomRange"].value() == "User Defined")
            if "engine" in self.controls:
                self.controls["engine"].setEnabled(not n["whole_frames"].value())
        if "engine" in self.controls and self.painted_size != source_size(n):
            self.measure()  # Source size changed
        k = n.knob("recipe" if self.motion else "repairRecord")
        record = k.getText() if k else ""
        viewer = nuke.activeViewer() if self.motion else None
        views = nuke.views() if self.motion else []
        active_view = views.index(viewer.view()) + 1 if viewer and len(views) > 1 else 1
        first_sync = self.record is None
        if self.record != record or self.view != active_view:
            self.rows = {}
            self.strip.mapping = {}
            self.strip.colors = {}
            self.view = active_view
            self.record = record
            self.message.hide()
            self.rows = self.read_rows(record, active_view)
        requested = set() if self.motion else frames(n["frames"].getText())
        self.strip.colors = {
            f: (GOLD if m == "Manual" else BLUE if m in ("Warp", "RIFE", "FFmpeg", "GIMM-VFI", "BiM-VFI", "Interpolated") or len(d) > 1 else SEA)
            for f, (d, m, _) in self.rows.items()
        }
        for f in requested - self.rows.keys():
            self.strip.colors[f] = GOLD
        keys = self.strip.colors
        self.strip.lo = min(keys) if self.motion and keys else min([int(nuke.root().firstFrame()), *keys])
        self.strip.hi = max(keys) if self.motion and keys else max([int(nuke.root().lastFrame()), *keys])
        frame = playhead()
        if self.motion and self.rows:
            lo, hi = self.output_range()
            width = hi - lo
            if lo <= frame <= hi:
                frame = self.strip.lo + ((frame - lo) * (self.strip.hi - self.strip.lo) + width // 2) // width if width else self.strip.lo
            else:
                frame = self.strip.lo - 1
        self.strip.frame = frame
        self.strip.update()
        self.summary.setText(f"{len(self.rows)} saved" + ("" if self.motion else f"  ·  {len(requested)} selected"))
        if self.motion and self.rows and frame < self.strip.lo:
            self.current.setText("Outside output range")
            return
        donors, method, ok = self.rows.get(frame, ((), "No saved match" if self.motion else "Original", False))
        if first_sync and self.motion and donors:
            self.a.setValue(frame)
            self.b.setValue(donors[0])
        text = f"{frame}   ·   {method}"
        if donors:
            text += "   ←   " + " / ".join(map(str, donors))
            if not ok and method != "Manual":
                text += "   ·   Flagged"
        self.current.setText(text)


nuke.addRenderProgress(_live, nodeClass=MOTION)
