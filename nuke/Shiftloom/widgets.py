"""Qt controls shared by the two Shiftloom Nuke docks."""

from PySide6 import QtCore as C
from PySide6 import QtGui as G
from PySide6 import QtWidgets as W
from PySide6.QtCore import Qt

SEA, BLUE, GOLD, ROSE = "#47daca", "#85baff", "#ffba55", "#f884a0"
STYLE = """
QWidget#loom {background:#1d2329;color:#dde6ec}
#loom QLabel, #loom QCheckBox {background:transparent;color:#bdc9d2;font-size:12px}
#loom QLabel#heading {font-weight:bold;font-size:16px;color:#e5e9ef}
#loom QFrame#card {background:#12171c;border-radius:7px}
#loom QScrollArea,#loom QTableWidget {border:0;background:#12171c;color:#dae4ec}
#loom QTableWidget {selection-background-color:#244a49;gridline-color:#283139}
#loom QHeaderView::section {background:#283038;color:#bdc9d2;padding:5px;border:0}
#loom QPushButton,#loom QComboBox,#loom QSpinBox,#loom QLineEdit {
 background:#2a323a;border:1px solid #39424b;border-radius:5px;padding:4px 7px;
 min-height:18px;color:#ebeff3;font-size:12px}
#loom QPushButton:hover,#loom QPushButton:focus,#loom QLineEdit:focus {border-color:#47daca}
#loom QPushButton:checked {color:#47daca;background:#203335}
#loom QPushButton#main {background:#47daca;color:#102220;font-weight:bold}
#loom QPushButton#main:hover {background:#85ebdf}
#loom QPushButton#fold {text-align:left;background:#12171c}
#loom QPushButton:disabled,#loom QPushButton#main:disabled {background:#22292f;color:#828c96;border-color:#333b41}
#loom QPushButton#pin:checked,#loom QSpinBox:disabled {color:#ffba55;border:1px dashed #aa803e}
#loom QSpinBox,#loom QLineEdit {background:#12171c;color:#47daca;font-family:monospace}
#loom QSlider::groove:horizontal {height:5px;background:#414950;border-radius:2px}
#loom QSlider::sub-page:horizontal {background:#327f79}
#loom QSlider::handle:horizontal {width:14px;margin:-5px 0;background:#47daca;border-radius:7px}
#loom QSlider::handle:horizontal:disabled {background:#818891}
"""


def row(parent, *items):
    layout = W.QBoxLayout(W.QBoxLayout.LeftToRight)
    layout.setObjectName("responsive")
    layout.setSpacing(5)
    parent.addLayout(layout)
    for item in items:
        if item is None:
            layout.addStretch()
        elif isinstance(item, str):
            layout.addWidget(W.QLabel(item))
        else:
            layout.addWidget(item)
    return layout


def button(text, fn, style=""):
    b = W.QPushButton(text)
    b.setObjectName(style)
    b.clicked.connect(lambda: fn())
    return b


def number(low, high, value, name):
    s = W.QSpinBox()
    s.setRange(low, high)
    s.setValue(value)
    s.setAccessibleName(name)
    s.setButtonSymbols(W.QAbstractSpinBox.NoButtons)
    s.setAlignment(Qt.AlignCenter)
    s.setKeyboardTracking(False)
    s.setFixedWidth(66)
    return s


def card(parent):
    box = W.QFrame()
    box.setObjectName("card")
    parent.addWidget(box)
    return W.QVBoxLayout(box)


class Bound(W.QLineEdit):
    def __init__(self, label):
        super().__init__()
        self.setPlaceholderText("—")
        self.setAccessibleName(label)
        self.setFixedWidth(55)
        self.before = ""

    def focusInEvent(self, e):
        self.before = self.text()
        super().focusInEvent(e)

    def keyPressEvent(self, e):
        if e.key() == Qt.Key_Escape:
            self.setText(self.before)
            self.clearFocus()
        elif e.key() in (Qt.Key_Return, Qt.Key_Enter):
            self.focusNextChild()
        else:
            super().keyPressEvent(e)


class Strip(W.QWidget):
    seek = C.Signal(int)

    def __init__(self, motion):
        super().__init__()
        self.motion = motion
        self.setAccessibleName("Frame timeline")
        self.setFocusPolicy(Qt.StrongFocus)
        self.setCursor(Qt.CrossCursor)
        self.setFixedHeight(119 if motion else 80)
        self.lo, self.hi, self.frame = 1, 1, 1
        self.colors, self.mapping, self.outside = {}, {}, set()
        self.bounds = (None, None)

    def paintEvent(self, event):
        p = G.QPainter(self)
        w, h = self.width() - 18, self.height() - 30
        step = w / max(1, self.hi - self.lo + 1)
        x = lambda f: 9 + (f - self.lo + 0.5) * step
        if self.mapping:
            low, high = min(self.mapping.values()), max(self.mapping.values())
            y = lambda n: h - 26 - (h - 36) * (n - low) / max(1, high - low)
            last = None
            for f, n in sorted(self.mapping.items()):
                point = C.QPointF(x(f), y(n))
                if last:
                    p.setPen(G.QPen(G.QColor(self.colors.get(f, SEA)), 2))
                    p.drawLine(last, point)
                last = point
        top = h - 18 if self.motion else 9
        for f, color in self.colors.items():
            if self.lo <= f <= self.hi:
                p.fillRect(
                    C.QRectF(x(f) - step / 2, top, max(1, step - 1), h - top),
                    G.QColor(color),
                )
                if f in self.outside:
                    p.fillRect(
                        C.QRectF(x(f) - step / 2, top, max(1, step - 1), 4),
                        G.QColor(GOLD),
                    )
        a, b = self.bounds
        if a is not None or b is not None:
            start = a if a is not None else self.frame
            end = b if b is not None else self.frame
            if self.lo <= start <= end <= self.hi:
                p.fillRect(
                    C.QRectF(x(start) - step / 2, h + 4, (end - start + 1) * step, 5),
                    G.QColor(BLUE if None not in self.bounds else "#526e91"),
                )
            for edge in (a, b):
                if edge is not None and self.lo <= edge <= self.hi:
                    p.fillRect(int(x(edge)), h + 2, 2, 10, G.QColor("white"))
        p.setPen(G.QColor("#afbac3"))
        for i in range(6):
            frame = round(self.lo + i * (self.hi - self.lo) / 5)
            p.drawText(
                C.QRectF(max(0, min(self.width() - 42, x(frame) - 21)), h + 12, 42, 18),
                Qt.AlignCenter,
                str(frame),
            )
        if self.lo <= self.frame <= self.hi:
            px = round(x(self.frame))
            p.fillRect(px, 3, 2, h, G.QColor("white"))
            p.setBrush(Qt.white)
            p.drawPolygon(
                G.QPolygon([C.QPoint(px - 5, 1), C.QPoint(px + 5, 1), C.QPoint(px, 8)])
            )
        p.end()

    def mouseMoveEvent(self, e):
        if e.buttons() & Qt.LeftButton:
            f = self.lo + int(
                (e.position().x() - 9)
                * (self.hi - self.lo + 1)
                / max(1, self.width() - 18)
            )
            self.seek.emit(max(self.lo, min(f, self.hi)))

    mousePressEvent = mouseMoveEvent

    def keyPressEvent(self, e):
        dest = {
            Qt.Key_Left: self.frame - 1,
            Qt.Key_Right: self.frame + 1,
            Qt.Key_Home: self.lo,
            Qt.Key_End: self.hi,
        }
        if e.key() in dest:
            self.seek.emit(max(self.lo, min(dest[e.key()], self.hi)))
        else:
            super().keyPressEvent(e)


class Compare(W.QWidget):
    moved = C.Signal(int)

    def __init__(self):
        super().__init__()
        self.setAccessibleName("Comparison wipe")
        self.setFocusPolicy(Qt.StrongFocus)
        self.setFixedHeight(200)
        self.left = self.right = None
        self.mode, self.amount, self.phase = "Wipe", 50, False
        self.message = "Connect the inputs to preview"
        self.timer = C.QTimer(self)
        self.timer.timeout.connect(self.blink)

    def blink(self):
        self.phase = not self.phase
        self.update()

    def set_mode(self, mode):
        self.mode = mode
        self.timer.stop()
        if mode == "Blink" and self.isVisible():
            self.timer.start(420)
        self.update()

    def hideEvent(self, e):
        self.timer.stop()

    def showEvent(self, e):
        self.set_mode(self.mode)

    def resizeEvent(self, e):
        self.setFixedHeight(max(128, min(320, int(self.width() * 0.4))) + 22)

    def paintEvent(self, event):
        p = G.QPainter(self)
        area = self.rect().adjusted(0, 0, 0, -22)
        p.fillRect(area, Qt.black)
        p.setPen(Qt.white)
        if not self.left:
            p.drawText(area, Qt.AlignCenter | Qt.TextWordWrap, self.message)
            p.end()
            return
        a, b = self.left, self.right

        def draw(pic):
            size = pic.size().scaled(area.size(), Qt.KeepAspectRatio)
            box = C.QRect(C.QPoint(), size)
            box.moveCenter(area.center())
            p.drawImage(box, pic)

        x = round(area.width() * self.amount / 100)
        show_a, show_b = True, bool(b)
        if self.mode == "Blink" and b:
            show_a, show_b = self.phase, not self.phase
        if show_a:
            draw(a)
        if show_b:
            p.save()
            if self.mode == "Wipe":
                p.setClipRect(x, 0, area.width() - x, area.height())
                show_a, show_b = x > 0, x < area.width()
            if self.mode == "Difference":
                p.setCompositionMode(G.QPainter.CompositionMode_Difference)
            if self.mode == "Overlay":
                p.setOpacity(self.amount / 100)
                show_a, show_b = self.amount < 100, self.amount > 0
            draw(b)
            p.restore()
        if self.mode == "Wipe" and b:
            p.drawLine(x, 0, x, area.height() + 10)
            handle = max(15, min(x, self.width() - 15))
            p.drawLine(x, area.height() + 10, handle, area.height() + 10)
            p.fillRect(handle - 14, area.height(), 28, 21, G.QColor("#303940"))
            p.drawText(
                C.QRect(handle - 14, area.height(), 28, 21), Qt.AlignCenter, "‹  ›"
            )
        for i, visible in enumerate((show_a, show_b)):
            if not visible:
                continue
            label = self.labels[i]
            w = p.fontMetrics().horizontalAdvance(label) + 14
            if b and self.mode == "Wipe" and (area.width() - x if i else x) < w + 10:
                continue
            rect = C.QRect(area.width() - w - 6 if i else 6, 6, w, 21)
            p.fillRect(rect, G.QColor(10, 18, 24, 210))
            p.setPen(G.QColor(SEA if i else "white"))
            p.drawText(rect, Qt.AlignCenter, label)
        p.end()

    def mouseMoveEvent(self, e):
        if self.mode == "Wipe" and e.buttons() & Qt.LeftButton:
            self.change(round(100 * e.position().x() / max(1, self.width())))

    mousePressEvent = mouseMoveEvent

    def change(self, value):
        self.amount = max(0, min(100, value))
        self.moved.emit(self.amount)
        self.update()

    def keyPressEvent(self, e):
        values = {
            Qt.Key_Left: self.amount - 1,
            Qt.Key_Right: self.amount + 1,
            Qt.Key_Home: 0,
            Qt.Key_End: 100,
        }
        if self.mode == "Wipe" and e.key() in values:
            self.change(values[e.key()])
        else:
            super().keyPressEvent(e)
