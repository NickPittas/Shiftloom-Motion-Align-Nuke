"""Dockable Nuke 17.1 controls. The OFX knobs remain the script's source of truth."""

import os
from collections import OrderedDict
from pathlib import Path

import nuke

from .delivery import MODES, solver
from .preview import capture
from .results import Snapshot, frames, groups, pairs, span
from .widgets import (
    BLUE,
    GOLD,
    ROSE,
    SEA,
    STYLE,
    Bound,
    C,
    Compare,
    G,
    Qt,
    Strip,
    W,
    button,
    card,
    number,
    row,
)

KINDS = {
    "OFXcom.shiftloom.MotionAlign_v1": "MotionAlign",
    "OFXcom.shiftloom.FrameRepair_v1": "FrameRepair",
}
METHODS = ["Automatic", "RIFE CPU", "RIFE CUDA", "Whole Frames"]


def default_root():
    base = Path(os.getenv("XDG_DATA_HOME", ""))
    return (
        base if base.is_absolute() else Path.home() / ".local/share"
    ) / "Shiftloom/PluginResults"


def selected():
    choices = [n for n in nuke.selectedNodes() if solver(n).Class() in KINDS]
    return choices[0] if len(choices) == 1 else None


class Panel(W.QScrollArea):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.setWidgetResizable(True)
        self.node = None
        self.busy = False
        self.cache = OrderedDict()
        self.timer = C.QTimer(self)
        self.timer.timeout.connect(self.refresh)
        self.timer.start(250)
        self.pending = C.QTimer(self)
        self.pending.setSingleShot(True)
        self.pending.timeout.connect(self.preview)
        self.bind(selected())

    def bind(self, node):
        self.pending.stop()
        self.cache.clear()
        self.owner = node
        self.node = node = solver(node) if node else None
        self.invalid = self.signature = self.text = None
        self.history = []
        self.match_dirty = True
        self.controls = {}
        self.body = W.QWidget()
        self.body.setObjectName("loom")
        self.body.setStyleSheet(STYLE)
        self.setWidget(self.body)
        self.layout_ = layout = W.QVBoxLayout(self.body)
        layout.setAlignment(Qt.AlignTop)
        layout.setSpacing(9)
        self.status = W.QLabel()
        self.status.setWordWrap(True)
        if node is None:
            layout.addWidget(W.QLabel("Select one Shiftloom node in the Node Graph."))
            return
        self.kind = KINDS[node.Class()]
        self.ma = self.kind == "MotionAlign"
        self.snap = Snapshot("", self.ma)
        self.title = W.QLabel("Motion Align" if self.ma else "Frame Repair")
        self.title.setObjectName("heading")
        self.name = W.QLabel()
        self.name.setWordWrap(True)
        self.name.setMinimumWidth(0)
        self.name.setSizePolicy(W.QSizePolicy.Ignored, W.QSizePolicy.Preferred)
        self.pin = W.QCheckBox("Pin node")
        row(layout, self.title, None, self.pin)
        self.analyse = button(
            "Analyse", lambda: self.run("analyse"), "main" if self.ma else ""
        )
        self.generate = button("Generate", lambda: self.run("generate"), "main")
        self.generate.setVisible(not self.ma)
        row(layout, self.name, None, self.analyse, self.generate)
        self.method = W.QComboBox()
        self.method.addItems(
            METHODS if self.ma else ["FFmpeg", "RIFE CPU", "RIFE CUDA"]
        )
        self.method.activated.connect(self.method_changed)
        row(layout, "Retime method" if self.ma else "Engine", self.method, None)
        if self.ma and self.owner == self.node:
            legacy = W.QLabel(
                "Legacy OFX node · Create Motion Align from Shiftloom for selectable output ranges."
            )
            legacy.setWordWrap(True)
            layout.addWidget(legacy)
        if self.owner != self.node:
            self.delivery = W.QComboBox()
            self.delivery.addItems(MODES)
            self.delivery.activated.connect(
                lambda i: self.edit({"shiftloomRange": i}, owner=True)
            )
            self.duration = W.QLabel()
            row(layout, "Output range", self.delivery, self.duration, None)
            self.bounds = [
                number(-2147483647, 2147483647, 1, k) for k in ("Start", "End")
            ]
            for field in self.bounds:
                field.editingFinished.connect(self.set_bounds)
            row(layout, "Start", self.bounds[0], "End", self.bounds[1], None)
            self.extents = W.QLabel()
            self.extents.setWordWrap(True)
            layout.addWidget(self.extents)
        self.check(layout)
        view = card(layout)
        self.play = number(-2147483647, 2147483647, nuke.frame(), "Frame")
        self.play.editingFinished.connect(lambda: self.seek(self.play.value()))
        self.info = W.QLabel()
        self.prev = button("‹", lambda: self.jump(-1))
        self.next = button("›", lambda: self.jump(1))
        row(view, "Target" if self.ma else "Frame", self.play, self.info, None)
        row(view, self.prev, "Repeat" if self.ma else "Repair", self.next, None)
        self.strip = Strip(self.ma)
        self.strip.seek.connect(self.seek)
        view.addWidget(self.strip)
        self.legend = W.QLabel()
        self.legend.setWordWrap(True)
        view.addWidget(self.legend)
        self.views = W.QComboBox()
        self.views.addItems(
            ["Source", "Aligned", "Target", "Wipe"]
            if self.ma
            else ["Original", "Repaired", "Wipe"]
        )
        self.views.setCurrentIndex(1 if self.ma else 2)
        self.views.activated.connect(lambda *_: self.update_frame())
        self.output = Compare()
        self.disclose = button("Output preview", lambda: self.fold_preview(), "fold")
        self.disclose.setCheckable(True)
        self.disclose.setChecked(not self.ma)
        row(view, self.disclose, self.views)
        view.addWidget(self.output)
        self.output.setVisible(not self.ma)
        if self.ma:
            self.matcher(layout)
        self.fold = button("Mapping" if self.ma else "Repairs", self.expand, "fold")
        self.fold.setCheckable(True)
        layout.addWidget(self.fold)
        self.counts = W.QLabel()
        self.counts.setWordWrap(True)
        layout.addWidget(self.counts)
        self.tabs = W.QTabWidget()
        self.tables = []
        for label in (
            ["Mapping", "Repeats", "Manual matches"]
            if self.ma
            else ["Repairs", "Outside scan"]
        ):
            table = W.QTableWidget()
            table.setEditTriggers(W.QAbstractItemView.NoEditTriggers)
            table.setSelectionBehavior(W.QAbstractItemView.SelectRows)
            table.verticalHeader().hide()
            table.horizontalHeader().setSectionResizeMode(W.QHeaderView.Stretch)
            table.cellClicked.connect(self.pick)
            table.cellActivated.connect(self.pick)
            self.tables.append(table)
            self.tabs.addTab(table, label)
        self.tabs.setFixedHeight(206)
        layout.addWidget(self.tabs)
        self.tabs.hide()
        if not self.ma:
            self.repairs(layout)
        layout.addWidget(self.status)
        self.path = W.QLabel()
        self.path.setTextInteractionFlags(Qt.TextSelectableByMouse)
        self.path.setWordWrap(True)
        self.path.setMinimumWidth(0)
        self.path.setSizePolicy(W.QSizePolicy.Ignored, W.QSizePolicy.Preferred)
        layout.addWidget(self.path)
        row(
            layout,
            button("Open folder", self.open_folder),
            button("Destination…", self.choose),
            button("Clear previews", self.purge),
        )
        self.destination = W.QLabel()
        self.destination.setWordWrap(True)
        self.destination.setSizePolicy(W.QSizePolicy.Ignored, W.QSizePolicy.Preferred)
        layout.addWidget(self.destination)
        self.sync()

    def resizeEvent(self, event):
        super().resizeEvent(event)
        if hasattr(self, "body"):
            self.reflow()

    def reflow(self):
        # Let Qt stack only the rows that do not fit the active Nuke dock.
        available = self.viewport().width() - 42
        for layout in self.body.findChildren(W.QBoxLayout, "responsive"):
            controls = [layout.itemAt(i).widget() for i in range(layout.count())]
            width = sum(
                w.sizeHint().width() + 5 for w in controls if w and not w.isHidden()
            )
            layout.setDirection(
                W.QBoxLayout.TopToBottom
                if width > available
                else W.QBoxLayout.LeftToRight
            )

    def check(self, layout):
        def toggle(key, label):
            box = W.QCheckBox(label)
            box.clicked.connect(lambda value: self.edit({key: value}))
            self.controls[key] = box
            return box

        if not self.ma:
            row(layout, toggle("protectCuts", "Protect cuts"), None)
            return
        row(
            layout,
            toggle("detectCuts", "Detect cuts"),
            toggle("followPerformance", "Follow Performance"),
            None,
        )
        self.drawer = W.QWidget()
        layout.addWidget(self.drawer)
        opts = W.QVBoxLayout(self.drawer)
        self.priority = W.QComboBox()
        self.priority.addItems(["Face", "Lips"])
        self.priority.activated.connect(lambda i: self.edit({"priority": i}))
        self.hold = number(-2147483647, 2147483647, 0, "Hold frame")
        self.hold.editingFinished.connect(
            lambda: self.edit({"holdFrame": self.hold.value()})
        )
        row(opts, self.priority, toggle("holdEnabled", "Hold after"), self.hold)

    def method_changed(self, i):
        self.edit({"wholeFrames": False, "sampling": i} if self.ma else {"engine": i})

    def set_bounds(self):
        a, b = [w.value() for w in self.bounds]
        if a > b:
            self.duration.setText("End precedes Start")
            return
        self.edit({"rangeStart": a, "rangeEnd": b}, owner=True)

    def edit(self, values, remember=False, owner=False):
        if self.busy or not self.node:
            return
        target = self.owner if owner else self.node
        old = {k: target[k].value() for k in values}
        undo = nuke.Undo()
        undo.begin("Shiftloom • " + ", ".join(values))
        try:
            for k, v in values.items():
                target[k].setValue(v)
        except (ValueError, RuntimeError, TypeError, KeyError, OSError) as e:
            for k, v in old.items():
                target[k].setValue(v)
            self.status.setText(str(e))
            return
        finally:
            undo.end()
        if remember:
            self.history.append((old, values))
        self.sync()

    def undo_edit(self):
        if self.history:
            old, after = self.history.pop()
            if all(self.node[k].value() == v for k, v in after.items()):
                self.edit(old)
            else:
                self.history.clear()
                self.sync()

    def run(self, key):
        if self.busy:
            return
        self.busy = True
        self.pending.stop()
        self.body.setEnabled(False)
        self.status.setText("Analysing…" if key == "analyse" else "Generating repairs…")
        self.status.repaint()
        try:
            self.node[key].execute()
        except (RuntimeError, ValueError, OSError) as exc:
            self.status.setText(str(exc))
        finally:
            self.busy = False
            self.body.setEnabled(True)
            self.cache.clear()
            self.signature = None
            self.refresh()

    def refresh(self):
        if self.busy or not self.isVisible():
            return
        try:
            n = selected()
            if self.node and not self.node.name():
                self.bind(None)
            elif n and n != self.owner and (not self.node or not self.pin.isChecked()):
                self.bind(n)
            elif self.node:
                self.sync()
        except (ValueError, RuntimeError, KeyError, IndexError, AttributeError) as e:
            if "deleted" in str(e).lower() or "no longer" in str(e).lower():
                self.bind(None)
            else:
                self.status.setText(str(e))

    def sync(self):
        n = self.node
        self.name.setText(self.owner.name())
        keys = (
            ["sampling", "wholeFrames", "priority", "pairs", "holdFrame"]
            if self.ma
            else ["engine", "frames"]
        )
        values = {
            k: n[k].value()
            for k in keys
            + list(self.controls)
            + ["manifest", "status", "resultsFolder"]
        }
        links = [self.owner.input(i) for i in range(2 if self.ma else 1)]

        def extent(link):
            return (
                (int(link.firstFrame()), int(link.lastFrame()))
                if link
                else (int(nuke.root().firstFrame()), int(nuke.root().lastFrame()))
            )

        ranges = [extent(link) for link in links]
        if self.owner != n:
            mode = int(self.owner["shiftloomRange"].getValue())
            bounds = (
                ranges[mode]
                if mode < 2
                else tuple(
                    int(self.owner[k].value()) for k in ("rangeStart", "rangeEnd")
                )
            )
            values["delivery"] = (mode, bounds)
            self.delivery.setCurrentIndex(mode)
            self.duration.setText(
                f"{bounds[1] - bounds[0] + 1} frames"
                if bounds[1] >= bounds[0]
                else "End precedes Start"
            )
            for field, v in zip(self.bounds, bounds):
                field.setReadOnly(mode != 2)
                if not field.hasFocus():
                    field.setValue(v)
            self.extents.setText(
                "    ·    ".join(
                    f"{MODES[i]}  {a}–{b}" if links[i] else f"{MODES[i]} disconnected"
                    for i, (a, b) in enumerate(ranges)
                )
            )
        signature = (
            values,
            ranges,
            [link.fullName() if link else None for link in links],
        )
        if signature == self.invalid:
            return
        if self.invalid is not None:
            self.invalid = self.signature = None
            self.body.setEnabled(True)
        if signature == self.signature:
            if self.strip.frame != nuke.frame():
                self.update_frame()
            return
        self.cache.clear()
        self.match_dirty = True
        try:
            self.populate(n, keys, values, ranges, signature)
        except (ValueError, KeyError, IndexError, OverflowError) as error:
            self.pending.stop()
            self.invalid = signature
            self.body.setEnabled(False)
            self.status.setText(f"Check node Properties · {error}")

    def populate(self, n, keys, values, ranges, signature):
        if self.text != values["manifest"]:
            self.snap = Snapshot(values["manifest"], self.ma)
            self.text = values["manifest"]
        s = self.snap
        self.ranges = ranges
        self.strip.lo, self.strip.hi = ranges[-1]
        self.saved = {f for f, r in s.rows.items() if r[2]}
        for k, w in self.controls.items():
            w.setChecked(bool(values[k]))
        self.method.setCurrentIndex(int(n[keys[0]].getValue()))
        if self.ma:
            if not self.method.currentIndex() and values["wholeFrames"]:
                self.method.setCurrentIndex(3)
            self.drawer.setVisible(bool(values["followPerformance"]))
            self.priority.setCurrentIndex(int(n["priority"].getValue()))
            self.hold.setEnabled(bool(values["holdEnabled"]))
            if not self.hold.hasFocus():
                self.hold.setValue(int(values["holdFrame"]))
            self.manual = pairs(values["pairs"])
            self.align_data()
        else:
            self.requested = frames(values["frames"])
            self.repair_data()
        self.folder = (
            Path(values["resultsFolder"]) if values["resultsFolder"] else default_root()
        )
        self.active = s.path or self.folder
        self.path.setText(str(self.active))
        self.destination.setText(
            "Next result  " + str(self.folder)
            if s.path and self.folder != s.path.parent.parent
            else ""
        )
        self.destination.setVisible(bool(self.destination.text()))
        size = sum(s.files.values())
        state = values["status"] or ""
        if self.saved and state in (
            "Not analysed yet",
            "Result ready.",
            "Saved repairs active",
            "",
        ):
            state = f"{len(self.saved)} " + (
                "mapped frames" if self.ma else "saved repairs"
            )
        if s.path:
            state += (
                f"  ·  {size / 1048576:.1f} MB"
                if size >= 1048576
                else f"  ·  {size / 1024:.1f} KB"
            )
            if any(
                not (s.path / f).is_file() or (s.path / f).is_symlink() for f in s.files
            ):
                state = "Missing or invalid saved payload · " + state
        self.status.setText(state)
        self.undo.setEnabled(
            bool(
                self.history
                and all(n[k].value() == v for k, v in self.history[-1][1].items())
            )
        )
        self.signature = signature
        self.update_frame()
        self.reflow()

    def open_folder(self):
        if not self.active.is_dir() or not G.QDesktopServices.openUrl(
            C.QUrl.fromLocalFile(str(self.active))
        ):
            self.status.setText("Folder not available yet · " + str(self.active))

    def choose(self):
        dest = W.QFileDialog.getExistingDirectory(
            self, "Save future results here", str(self.folder)
        )
        if dest:
            self.edit({"resultsFolder": dest})

    def purge(self):
        self.match_dirty = True
        self.cache.clear()
        self.update_frame()

    def seek(self, f):
        if not self.busy:
            nuke.frame(f)
            self.update_frame()

    def jump(self, d):
        choices = sorted(self.repeats if self.ma else self.requested, reverse=d < 0)
        if choices:
            self.seek(
                next((v for v in choices if d * (v - nuke.frame()) > 0), choices[0])
            )

    def expand(self):
        self.tabs.setVisible(self.fold.isChecked())
        if not self.ma:
            self.clear.setVisible(self.fold.isChecked())
        self.fold.setText(
            ("▾ " if self.fold.isChecked() else "▸ ") + self.summary.split("   ")[0]
        )
        self.counts.setText(self.summary.split("   ", 1)[-1])

    def fold_preview(self):
        self.output.setVisible(self.disclose.isChecked())
        self.update_frame()

    def table(self, i, headers, rows):
        table = self.tables[i]
        table.setColumnCount(len(headers))
        table.setHorizontalHeaderLabels(headers)
        table.setRowCount(len(rows))
        for r, (frame, cells) in enumerate(rows):
            for col, value in enumerate(cells):
                cell = W.QTableWidgetItem(str(value))
                cell.setData(Qt.UserRole, frame)
                cell.setToolTip(str(value))
                table.setItem(r, col, cell)

    def pick(self, r, col):
        i = self.tabs.currentIndex()
        f = self.tables[i].item(r, col).data(Qt.UserRole)
        if self.ma and i == 2:
            self.load_match(f, self.manual[f])
        else:
            self.seek(f)

    def update_frame(self):
        f = nuke.frame()
        if not self.play.hasFocus():
            self.play.setValue(f)
        self.strip.frame = f
        if self.ma:
            self.info.setText("→  Saved Source  " + self.donor(f))
            self.use.setText(f"Use Target {f}")
            self.use.setEnabled(
                self.rails[0][0].value() != f and self.strip.lo <= f <= self.strip.hi
            )
            states = [
                self.ranges[0][0] <= f <= self.ranges[0][1],
                f in self.saved,
                True,
                f in self.saved,
            ]
            jumps = self.repeats
        else:
            self.quick.setText(
                ("Remove" if f in self.requested else "+ Add") + f" · {f}"
            )
            self.group = next(
                ((a, b) for a, b in groups(self.requested) if a <= f <= b), None
            )
            self.rmgroup.setEnabled(bool(self.group))
            self.rmgroup.setText(
                "Remove group" + (" " + span(*self.group) if self.group else "")
            )
            self.info.setText(
                ("Repaired" if f in self.requested else "Removal pending")
                if f in self.saved
                else (
                    "Unresolved"
                    if f in self.requested and f in self.snap.rows
                    else "Queued"
                    if f in self.requested
                    else "Original"
                )
            )
            states = [True, f in self.saved, f in self.saved]
            jumps = self.requested
            self.range_state()
        for i, state in enumerate(states):
            self.views.model().item(i).setEnabled(state)
        self.prev.setEnabled(bool(jumps))
        self.next.setEnabled(bool(jumps))
        self.mode = (
            self.views.currentText()
            if states[self.views.currentIndex()]
            else ("Target" if self.ma else "Original")
        )
        label = (
            "Target time · "
            if self.ma and self.owner != self.node and self.delivery.currentIndex() != 1
            else ""
        )
        self.disclose.setText(
            ("▾ " if self.disclose.isChecked() else "▸ ")
            + label
            + self.mode
            + f" · {f}"
        )
        self.strip.update()
        self.schedule()

    def schedule(self):
        # Never pull a full upstream frame for every timer tick during playback.
        self.pending.start(
            120 if self.ma and self.match_dirty and self.match.isVisible() else 300
        )

    def preview(self):
        if (
            self.busy
            or not self.isVisible()
            or not self.node
            or self.invalid is not None
        ):
            return
        if self.strip.frame != nuke.frame():
            self.update_frame()
            return
        self.busy = True
        node = self.node

        def image(role, frame):
            link = node if role == 2 else self.owner.input(role)
            if link is None:
                raise ValueError("Connect the input to preview")
            hashes = (
                tuple(map(str, link.opHashes())) if hasattr(link, "opHashes") else ()
            )
            # Nuke hashes the current context, not independent scrub positions.
            playhead = nuke.frame()
            cacheable = hashes and frame == playhead
            key = (role, frame, hashes, self.text if role == 2 else "")
            if not cacheable or key not in self.cache:
                pix = capture(node, self.kind, role, frame)
                current = node if role == 2 else self.owner.input(role)
                if (
                    self.node != node
                    or node["manifest"].value() != self.text
                    or current != link
                    or nuke.frame() != playhead
                    or (hashes and tuple(map(str, link.opHashes())) != hashes)
                ):
                    raise ValueError("Preview changed")
                if not cacheable:
                    return pix
                self.cache[key] = pix
                if len(self.cache) > 16:
                    self.cache.popitem(last=False)
            self.cache.move_to_end(key)
            return self.cache[key]

        def display(box, mode, items):
            if not box.isVisible():
                return
            box.left = box.right = None
            try:
                pictures = [image(role, f) for role, f, label in items]
                box.labels = [f"{label} · {f}" for role, f, label in items]
                box.left = pictures[0]
                box.right = pictures[1] if len(pictures) > 1 else None
                box.set_mode(mode)
            except (ValueError, RuntimeError, TypeError, KeyError, OSError) as e:
                box.message = str(e)
                box.update()

        try:
            f = nuke.frame()
            if self.ma and self.match_dirty and self.match.isVisible():
                self.match_dirty = False
                t, s = (rail[0].value() for rail in self.rails)
                display(
                    self.match,
                    self.compare.currentText(),
                    [(1, t, "Target"), (0, s, "Source")],
                )
            raw = (int(self.ma), f, "Target" if self.ma else "Original")
            result = (2, f, "Aligned" if self.ma else "Repaired")
            if self.mode == "Wipe":
                items = [raw, result]
            elif self.mode == "Source":
                items = [(0, f, "Source")]
            elif self.mode in ("Aligned", "Repaired"):
                items = [result]
            else:
                items = [raw]
            display(self.output, self.mode, items)
        finally:
            self.busy = False

    def matcher(self, layout):
        self.open_match = button("Match frames", self.toggle_match, "fold")
        self.open_match.setCheckable(True)
        self.open_match.setChecked(True)
        layout.addWidget(self.open_match)
        self.match_body = W.QWidget()
        layout.addWidget(self.match_body)
        opts = W.QVBoxLayout(self.match_body)
        opts.setContentsMargins(0, 0, 0, 0)
        self.match = Compare()
        opts.addWidget(self.match)
        self.compare = W.QComboBox()
        self.compare.addItems(["Overlay", "Wipe", "Difference", "Blink"])
        self.blend = W.QSlider(Qt.Horizontal)
        self.blend.setRange(0, 100)
        self.blend.setValue(50)
        self.blend.setAccessibleName("Source opacity or wipe position")
        self.blend.valueChanged.connect(self.match.change)
        self.match.moved.connect(self.blend.setValue)
        self.percent = W.QLabel("50%")
        self.match.moved.connect(lambda v: self.percent.setText(f"{v}%"))
        row(opts, self.compare, self.blend, self.percent)
        self.compare.activated.connect(self.compare_mode)
        self.rails = []
        for i, label in enumerate(["Target", "Source"]):
            frame = number(-2147483647, 2147483647, nuke.frame(), label)
            lock = W.QPushButton("Lock")
            lock.setCheckable(True)
            lock.setObjectName("pin")
            lock.setChecked(i == 0)
            slider = W.QSlider(Qt.Horizontal)
            slider.setAccessibleName(label + " frame")
            left = button("‹", frame.stepDown)
            right = button("›", frame.stepUp)
            row(opts, label, frame, lock, slider, left, right)
            self.rails.append((frame, lock, slider, left, right))
            slider.valueChanged.connect(frame.setValue)
            frame.valueChanged.connect(slider.setValue)
            frame.valueChanged.connect(self.match_state)
            lock.clicked.connect(self.match_state)
        self.back = button("‹", lambda: self.hop(-1))
        self.forward = button("›", lambda: self.hop(1))
        self.count = W.QLabel()
        self.use = button(
            "Use Target",
            lambda: self.load_match(nuke.frame(), self.rails[1][0].value()),
        )
        row(opts, self.back, self.count, self.forward, None, self.use)
        self.undo = button("Undo", self.undo_edit)
        self.remove = button("Remove match", lambda: self.commit_match(True))
        self.add = button("Add match", lambda: self.commit_match(False), "main")
        row(opts, self.remove, self.undo, None, self.add)

    def toggle_match(self):
        self.match_body.setVisible(self.open_match.isChecked())
        self.match_state()

    def compare_mode(self, i):
        self.blend.setEnabled(i < 2)
        self.percent.setVisible(i < 2)
        self.match.set_mode(self.compare.currentText())

    def match_state(self, *args):
        if not hasattr(self, "manual"):
            return
        for label, (field, lock, slider, prev, nxt) in zip(
            ("Target", "Source"), self.rails
        ):
            free = not lock.isChecked()
            lock.setText("Lock" if free else "Locked")
            field.setEnabled(free)
            slider.setEnabled(free)
            prev.setEnabled(free and field.value() > field.minimum())
            nxt.setEnabled(free and field.value() < field.maximum())
        self.open_match.setText(
            ("▾" if self.open_match.isChecked() else "▸") + " Match frames"
        )
        t, s = (x[0].value() for x in self.rails)
        self.add.setText(
            ("Update" if t in self.manual else "Add") + f" match {t} → {s}"
        )
        self.add.setEnabled(self.manual.get(t) != s)
        self.remove.setEnabled(t in self.manual)
        self.count.setText(f"{len(self.manual)} matches")
        self.back.setEnabled(bool(self.manual))
        self.forward.setEnabled(bool(self.manual))
        self.match_dirty = True
        self.schedule()

    def load_match(self, t, s):
        for value, (field, lock, *_) in zip((t, s), self.rails):
            if not field.minimum() <= value <= field.maximum():
                self.status.setText("Match outside the connected footage")
                return
            if (
                lock.isChecked()
                and field.value() != value
                and (
                    W.QMessageBox.question(
                        self,
                        "Replace locked frame?",
                        f"Change locked {field.accessibleName()} from {field.value()} to {value}?",
                        W.QMessageBox.Yes | W.QMessageBox.No,
                        W.QMessageBox.No,
                    )
                    != W.QMessageBox.Yes
                )
            ):
                return
        self.open_match.setChecked(True)
        self.toggle_match()
        self.rails[0][0].setValue(t)
        self.rails[1][0].setValue(s)

    def hop(self, d):
        choices = sorted(self.manual, reverse=d < 0)
        if choices:
            t = next(
                (v for v in choices if d * (v - self.rails[0][0].value()) > 0),
                choices[0],
            )
            self.load_match(t, self.manual[t])

    def commit_match(self, remove):
        t, s = (x[0].value() for x in self.rails)
        new = dict(self.manual)
        if remove:
            new.pop(t, None)
        else:
            new[t] = s
        values = [new[k] for k in sorted(new)]
        if values != sorted(values):
            self.status.setText(
                "This match would reverse Source time. Adjust the adjacent matches."
            )
            return
        self.edit({"pairs": "\n".join(f"{k}:{new[k]}" for k in sorted(new))}, True)

    def donor(self, f):
        return " / ".join(map(str, self.snap.rows.get(f, ([],))[0])) or "—"

    def align_data(self):
        for (lo, hi), (field, lock, slider, *_) in zip(
            reversed(self.ranges), self.rails
        ):
            with C.QSignalBlocker(field), C.QSignalBlocker(slider):
                field.setRange(lo, hi)
                slider.setRange(lo, hi)
                slider.setValue(field.value())
        data = self.snap.rows
        self.repeats = {
            f
            for f, r in data.items()
            if f - 1 in data and len(r[0]) == 1 and r[0] == data[f - 1][0]
        }
        self.strip.mapping = {f: r[0][0] for f, r in data.items() if r[0]}
        self.strip.colors = {
            f: BLUE if f in self.manual else GOLD if f in self.repeats else "#30887f"
            for f in data
        }
        self.legend.setText(
            f'<font color="{SEA}">■ Source</font>　<font color="{GOLD}">■ Repeated</font>　<font color="{BLUE}">■ Manual</font>'
        )
        self.summary = f"Mapping   {len(data)} frames · {len(self.repeats)} repeats · {len(self.manual)} manual"
        self.expand()
        for i, keys in enumerate((data, self.repeats)):
            self.table(
                i,
                ["Target", "Source", "Method"],
                [(f, [f, self.donor(f), data[f][1]]) for f in sorted(keys)],
            )
        self.table(
            2,
            ["Target", "Source"],
            [(f, [f, v]) for f, v in sorted(self.manual.items())],
        )
        self.match_state()

    def repairs(self, layout):
        self.quick = button("Add current", self.toggle_frame)
        self.rmgroup = button("Remove group", self.remove_group)
        self.clear = button("Clear all", lambda: self.set_frames(set()))
        self.undo = button("Undo", self.undo_edit)
        row(layout, self.quick, self.rmgroup, None, self.undo)
        layout.addWidget(self.clear)
        self.start, self.end = Bound("In"), Bound("Out")
        row(
            layout,
            button("Set In", lambda: self.start.setText(str(nuke.frame()))),
            self.start,
            button("Set Out", lambda: self.end.setText(str(nuke.frame()))),
            self.end,
            button("×", self.reset_range),
            None,
        )
        self.plus = button("Add range", lambda: self.commit_range(True))
        self.minus = button("Remove range", lambda: self.commit_range(False))
        row(layout, self.plus, self.minus)
        self.guidance = W.QLabel()
        self.guidance.setWordWrap(True)
        layout.addWidget(self.guidance)
        for field in (self.start, self.end):
            field.textChanged.connect(self.range_state)

    def set_frames(self, new):
        if new != self.requested:
            self.edit({"frames": ", ".join(span(a, b) for a, b in groups(new))}, True)

    def toggle_frame(self):
        self.set_frames(self.requested ^ {nuke.frame()})

    def remove_group(self):
        if self.group:
            a, b = self.group
            self.set_frames(self.requested - set(range(a, b + 1)))

    def reset_range(self):
        self.start.clear()
        self.end.clear()

    def range_state(self, *args):
        self.selection = set()
        a = b = None
        warning = False
        lo, hi = self.strip.lo, self.strip.hi
        try:
            a, b = (
                int(field.text()) if field.text() else None
                for field in (self.start, self.end)
            )
            if any(v is not None and not lo <= v <= hi for v in (a, b)):
                raise ValueError()
            if a is None and b is None:
                hint = "Set either endpoint, scrub, then set the other."
            elif a is None:
                hint = f"Out {b} · Set In"
            elif b is None:
                hint = f"In {a} · Set Out"
            elif b < a:
                warning = True
                hint = f"Set Out at or after {a}."
            else:
                if b - a > 500000:
                    raise ValueError()
                self.selection = set(range(a, b + 1))
                hint = f"{len(self.selection)} selected · {len(self.selection - self.requested)} to add · {len(self.selection & self.requested)} to remove"
        except ValueError:
            warning = True
            hint = f"Use whole frames from {lo} to {hi}."
        self.strip.bounds = (None, None) if warning else (a, b)
        self.strip.update()
        self.guidance.setText(
            f'<font color="{GOLD}">{hint}</font>' if warning else hint
        )
        self.plus.setEnabled(bool(self.selection - self.requested))
        self.minus.setEnabled(bool(self.selection & self.requested))

    def commit_range(self, add):
        if self.selection:
            self.set_frames(
                self.requested | self.selection
                if add
                else self.requested - self.selection
            )
            self.reset_range()

    def repair_data(self):
        active, wanted = self.saved, self.requested
        unresolved = (wanted & self.snap.rows.keys()) - active
        removed, queued = active - wanted, wanted - active - unresolved
        self.clear.setEnabled(bool(wanted))
        lo, hi = self.ranges[0]
        outside = {v for v in wanted if not lo <= v <= hi}
        source = self.node.input(0)
        # Solver rows refer to Target time. Only compare them with the scan
        # when delivery uses that same timebase.
        if source and source.knob("shiftloomRange"):
            source = (
                solver(source) if source["shiftloomRange"].value() == "Target" else None
            )
        if source and KINDS.get(source.Class()) == "MotionAlign":
            rows = Snapshot(source["manifest"].value(), True).rows
            outside.update(
                f
                for f, r in rows.items()
                if not lo <= f <= hi
                and f - 1 in rows
                and len(r[0]) == 1
                and rows[f - 1][0] == r[0]
            )
        self.strip.outside = outside
        self.strip.colors = {
            f: ROSE
            if f in removed
            else SEA
            if f in active
            else BLUE
            if f in queued
            else "#a5a9bd"
            if f in unresolved and f not in outside
            else GOLD
            for f in active | wanted | outside
        }
        if outside:
            self.strip.lo = min(lo, min(outside))
            self.strip.hi = max(hi, max(outside))
        self.legend.setText(
            f'<font color="{SEA}">■ Saved</font>　<font color="{BLUE}">■ Queued</font>　<font color="{ROSE}">■ To remove</font>　<font color="{GOLD}">■ Outside scan</font>'
        )
        self.summary = f"Repairs   {len(active)} saved · {len(queued)} queued · {len(groups(wanted))} ranges"
        if unresolved:
            self.summary += f" · {len(unresolved)} unresolved"
        if removed:
            self.summary += f" · {len(removed)} to remove"
        if outside:
            self.summary += f" · {len(outside)} outside scan"
        self.expand()
        self.tabs.setTabText(0, f"Repairs ({len((wanted | active) - outside)})")
        self.tabs.setTabText(1, f"Outside scan ({len(outside)})")
        for i, values in enumerate(((wanted | active) - outside, outside)):
            lines = []
            for a, b in groups(values):
                for f in range(a, b + 1):
                    donors = self.snap.rows.get(f, ((),))[0]
                    state = (
                        "Outside scan"
                        if i
                        else "Removal pending"
                        if f in removed
                        else "Repaired"
                        if f in active
                        else "Unresolved"
                        if f in self.snap.rows
                        else "Queued"
                    )
                    key = (" / ".join(str(d) for d in donors if d != f) or "—", state)
                    if lines and lines[-1][1] + 1 == f and lines[-1][2] == key:
                        lines[-1][1] = f
                    else:
                        lines.append([f, f, key])
            self.table(
                i,
                ["Frames", "Count", "Donors", "State"],
                [(a, [span(a, b), b - a + 1, *key]) for a, b, key in lines],
            )
