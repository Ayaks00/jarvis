"""Светящаяся сфера по центру экрана."""
import math

from PySide6.QtCore import Qt, QTimer, QPointF, QRectF
from PySide6.QtGui import QColor, QFont, QPainter, QPen, QRadialGradient, QGuiApplication, QCursor
from PySide6.QtWidgets import QWidget

COLORS = {"loading": "#8a93a6", "listen": "#29d3ff", "think": "#9d6bff",
          "done": "#3ee68a", "error": "#ff5470"}


class Overlay(QWidget):
    def __init__(self):
        super().__init__(None, Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool
                         | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput)
        self.setAttribute(Qt.WA_TranslucentBackground)
        self.setAttribute(Qt.WA_ShowWithoutActivating)
        self.resize(520, 340)
        self.state, self.caption, self.level, self.smooth, self.t = "listen", "", 0.0, 0.0, 0.0
        self.anim = QTimer(self, timeout=self._tick)
        self.closer = QTimer(self, singleShot=True, timeout=self.dismiss)

    def show_state(self, state, caption="", hide_after=0):
        self.state, self.caption = state, caption
        self.closer.stop()
        if hide_after:
            self.closer.start(hide_after)
        screen = QGuiApplication.screenAt(QCursor.pos()) or QGuiApplication.primaryScreen()
        self.move(screen.geometry().center() - self.rect().center())
        self.anim.start(16)
        self.show()
        self.update()

    def set_level(self, value):
        self.level = value

    def dismiss(self):
        self.anim.stop()
        self.hide()

    def _tick(self):
        self.t += 0.016
        self.smooth += (self.level - self.smooth) * 0.25
        self.update()

    def paintEvent(self, _):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        color = QColor(COLORS[self.state])
        c = QPointF(self.width() / 2, 130)
        pulse = self.smooth if self.state == "listen" else 0.12 + 0.08 * math.sin(self.t * 4)
        r = 44 + 22 * pulse
        glow = QRadialGradient(c, r * 2.2)
        for pos, alpha in ((0, 190), (0.45, 90), (1, 0)):
            color.setAlpha(alpha)
            glow.setColorAt(pos, color)
        p.setPen(Qt.NoPen)
        p.setBrush(glow)
        p.drawEllipse(c, r * 2.2, r * 2.2)
        core = QRadialGradient(c - QPointF(r * .3, r * .3), r * 1.4)
        core.setColorAt(0, QColor("white"))
        color.setAlpha(255)
        core.setColorAt(0.5, color)
        core.setColorAt(1, color.darker(260))
        p.setBrush(core)
        p.drawEllipse(c, r, r)
        p.setBrush(Qt.NoBrush)
        speed = 260 if self.state in ("think", "loading") else 60
        for i, k in enumerate((1.28, 1.52)):
            color.setAlpha(200 - i * 90)
            p.setPen(QPen(color, 2.5, Qt.SolidLine, Qt.RoundCap))
            box = QRectF(c.x() - r * k, c.y() - r * k, 2 * r * k, 2 * r * k)
            start = int(self.t * speed * (1 if i == 0 else -1.4) * 16)
            p.drawArc(box, start, 100 * 16)
            p.drawArc(box, start + 180 * 16, 70 * 16)
        if self.caption:
            p.setFont(QFont("Segoe UI", 11))
            flags = Qt.AlignHCenter | Qt.AlignTop | Qt.TextWordWrap
            area = QRectF(30, 252, self.width() - 60, 76)
            used = p.boundingRect(area, flags, self.caption).intersected(area)
            p.setPen(Qt.NoPen)
            p.setBrush(QColor(14, 17, 26, 225))
            p.drawRoundedRect(used.adjusted(-14, -6, 14, 6), 12, 12)
            p.setPen(QColor("white"))
            p.drawText(area, flags, self.caption)
