"""P4 歌词同步桌面界面。"""
import argparse
import bisect
from datetime import datetime
from pathlib import Path
import sys

from PySide6.QtCore import QSettings, QTimer, Qt, Slot
from PySide6.QtGui import QColor, QFont, QIcon, QPainter, QPixmap
from PySide6.QtNetwork import QLocalServer, QLocalSocket
from PySide6.QtWidgets import (
    QApplication, QCheckBox, QComboBox, QFrame, QHBoxLayout, QLabel,
    QMainWindow, QMessageBox, QPlainTextEdit, QProgressBar, QPushButton,
    QSizePolicy, QVBoxLayout, QWidget,
)
from gui_worker import SyncWorker

ROOT = Path(__file__).resolve().parents[1]
STYLE = """
QWidget { background: #101a21; color: #dce9e5; font-family: 'Microsoft YaHei UI'; font-size: 13px; }
QFrame#card { background: #192b33; border: 1px solid #294048; border-radius: 16px; }
QFrame#card QLabel, QFrame#card QCheckBox { background: transparent; border: none; }
QLabel#heading { font-size: 26px; font-weight: 600; }
QLabel#muted { color: #90aaa7; }
QLabel#eyebrow { color: #9bc3b6; font-size: 12px; }
QPushButton { background: #223941; border: 1px solid #375158; border-radius: 8px; padding: 9px 18px; }
QPushButton:hover { background: #2b4850; }
QPushButton:disabled { color: #63807e; }
QPushButton#primary { background: #9ce7bd; color: #122b24; border: none; font-weight: 600; }
QPushButton#primary:hover { background: #b2f1cd; }
QPushButton#quiet { border: none; color: #9ebdb4; padding: 5px 0; text-align: left; }
QComboBox { background: #101f27; border: 1px solid #375158; border-radius: 8px; padding: 9px 12px; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox QAbstractItemView { background: #1c3038; selection-background-color: #31584c; }
QCheckBox { color: #9eb7b0; spacing: 8px; }
QCheckBox::indicator { width: 15px; height: 15px; border: 1px solid #59766e; border-radius: 3px; background: #14272c; }
QCheckBox::indicator:checked { background: #9ce7bd; border-color: #9ce7bd; }
QProgressBar { background: #2b4144; border: none; border-radius: 3px; height: 6px; }
QProgressBar::chunk { background: #9ce7bd; border-radius: 3px; }
QPlainTextEdit { background: #0d171e; border: 1px solid #294048; border-radius: 10px; padding: 8px; color: #a5c2b7; font-size: 12px; }
"""


def text(value="", name=None):
    label = QLabel(value)
    label.setTextFormat(Qt.TextFormat.PlainText)
    if name:
        label.setObjectName(name)
    return label


def clock(milliseconds):
    seconds = max(0, int(milliseconds / 1000))
    return f"{seconds // 60:02d}:{seconds % 60:02d}"


class Window(QMainWindow):
    def __init__(self, preferred_port=""):
        super().__init__()
        self.setWindowTitle("歌词屏 · 同步助手")
        self.resize(1020, 730)
        self.setMinimumSize(900, 670)
        self.settings = QSettings("LyricsScreen", "SyncAssistant")
        self.preferred_port = preferred_port or self.settings.value("port", "COM7")
        self.first_ports = True
        self.want_connection = False
        self.closing = False
        self.last_board = None
        self.last_latency = None
        self.current_status = "idle"
        canvas = QWidget()
        self.setCentralWidget(canvas)
        layout = QVBoxLayout(canvas)
        layout.setContentsMargins(30, 24, 30, 20)
        layout.setSpacing(18)
        top = QHBoxLayout()
        headings = QVBoxLayout()
        headings.addWidget(text("歌词屏", "heading"))
        headings.addWidget(text("让桌面上的音乐，停留在屏幕上", "muted"))
        top.addLayout(headings)
        top.addStretch()
        self.status_label = text("●  等待连接", "muted")
        self.status_label.setMinimumWidth(280)
        self.status_label.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        top.addWidget(self.status_label)
        layout.addLayout(top)

        connections = QFrame()
        connections.setObjectName("card")
        controls = QHBoxLayout(connections)
        controls.setContentsMargins(20, 18, 20, 18)
        controls.setSpacing(12)
        controls.addWidget(text("连接屏幕"))
        self.ports = QComboBox()
        self.ports.setMinimumWidth(230)
        controls.addWidget(self.ports, 1)
        self.refresh = QPushButton("刷新")
        self.refresh.clicked.connect(self.refresh_ports)
        controls.addWidget(self.refresh)
        self.connect_button = QPushButton("连接屏幕")
        self.connect_button.setObjectName("primary")
        self.connect_button.clicked.connect(self.toggle_connection)
        controls.addWidget(self.connect_button)
        self.auto_connect = QCheckBox("启动时自动连接")
        self.auto_connect.setChecked(self.settings.value("auto_connect", True, type=bool))
        self.auto_connect.toggled.connect(lambda value: self.settings.setValue("auto_connect", value))
        controls.addWidget(self.auto_connect)
        layout.addWidget(connections)

        content = QHBoxLayout()
        content.setSpacing(18)
        song = QFrame()
        song.setObjectName("card")
        song.setMinimumWidth(280)
        song.setMaximumWidth(340)
        song_layout = QVBoxLayout(song)
        song_layout.setContentsMargins(24, 25, 24, 24)
        song_layout.setSpacing(14)
        song_layout.addWidget(text("正在播放", "eyebrow"))
        song_layout.addSpacing(14)
        self.title = text("等待音乐播放")
        self.title.setWordWrap(True)
        self.title.setMaximumHeight(150)
        self.title.setStyleSheet("font-size: 24px; font-weight: 600; color: #eff8f1;")
        song_layout.addWidget(self.title)
        self.artist = text("打开 QQ 音乐，播放一首歌", "muted")
        self.artist.setWordWrap(True)
        self.artist.setMaximumHeight(70)
        song_layout.addWidget(self.artist)
        song_layout.addStretch()
        self.playback = text("等待播放")
        self.playback.setStyleSheet("color: #9ce7bd;")
        song_layout.addWidget(self.playback)
        self.device = text("屏幕尚未连接", "muted")
        self.device.setWordWrap(True)
        song_layout.addWidget(self.device)
        content.addWidget(song, 1)

        preview = QFrame()
        preview.setObjectName("card")
        preview_layout = QVBoxLayout(preview)
        preview_layout.setContentsMargins(26, 24, 26, 24)
        preview_layout.addWidget(text("歌词预览", "eyebrow"))
        preview_layout.addStretch(1)
        self.lyrics = []
        for index in range(5):
            line = text("等待歌词" if index == 2 else "")
            line.setAlignment(Qt.AlignmentFlag.AlignVCenter)
            line.setMinimumHeight(44 if index != 2 else 64)
            line.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
            line.setTextFormat(Qt.TextFormat.PlainText)
            line.setStyleSheet(f"font-size: {24 if index == 2 else 16}px; color: {'#acf1ca' if index == 2 else '#89a79f' if index in (1, 3) else '#54716b'}; font-weight: {600 if index == 2 else 400};")
            preview_layout.addWidget(line)
            self.lyrics.append(line)
        preview_layout.addStretch(1)
        self.lyric_status = text("只读取 QQ 音乐本地缓存", "muted")
        preview_layout.addWidget(self.lyric_status)
        content.addWidget(preview, 2)
        layout.addLayout(content, 1)

        progress_row = QHBoxLayout()
        self.progress = QProgressBar()
        self.progress.setRange(0, 1000)
        self.progress.setTextVisible(False)
        progress_row.addWidget(self.progress, 1)
        progress_row.addSpacing(12)
        self.time = text("00:00  /  00:00", "muted")
        progress_row.addWidget(self.time)
        layout.addLayout(progress_row)

        bottom = QHBoxLayout()
        self.log_button = QPushButton("查看日志")
        self.log_button.setObjectName("quiet")
        self.log_button.clicked.connect(self.toggle_log)
        bottom.addWidget(self.log_button)
        bottom.addStretch()
        self.summary = text("媒体服务启动中", "muted")
        bottom.addWidget(self.summary)
        layout.addLayout(bottom)
        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumBlockCount(300)
        self.log.setFixedHeight(130)
        self.log.hide()
        layout.addWidget(self.log)

        self.worker = SyncWorker()
        self.worker.ports_changed.connect(self.update_ports)
        self.worker.snapshot.connect(self.update_state)
        self.worker.connection_changed.connect(self.update_connection)
        self.worker.log_message.connect(self.append_log)
        self.worker.finished.connect(self.worker_finished)
        self.worker.start()

    @Slot(object)
    def update_ports(self, ports):
        selected = self.ports.currentData() or self.preferred_port
        self.ports.blockSignals(True)
        self.ports.clear()
        for port in ports:
            description = "ESP32-P4" if port["preferred"] else port["description"]
            self.ports.addItem(f"{port['port']}  ·  {description}", port["port"])
        if selected and self.ports.findData(selected) < 0:
            self.ports.addItem(f"{selected}  ·  未连接", selected)
        self.ports.setCurrentIndex(max(0, self.ports.findData(selected)))
        self.ports.blockSignals(False)
        if self.first_ports:
            self.first_ports = False
            candidates = [port["port"] for port in ports if port["preferred"]]
            if self.preferred_port not in [p["port"] for p in ports] and len(candidates) == 1:
                self.ports.setCurrentIndex(self.ports.findData(candidates[0]))
            if self.auto_connect.isChecked() and self.ports.currentData():
                self.toggle_connection()

    def refresh_ports(self):
        self.worker.refresh_ports()

    def toggle_connection(self):
        if self.want_connection:
            self.worker.disconnect_port()
            self.want_connection = False
            self.connect_button.setText("连接屏幕")
            self.ports.setEnabled(True)
        else:
            port = self.ports.currentData()
            if not port:
                return
            self.preferred_port = port
            self.settings.setValue("port", port)
            self.worker.connect_port(port)
            self.want_connection = True
            self.connect_button.setText("断开连接")
            self.ports.setEnabled(False)

    @Slot(str, str)
    def update_connection(self, code, message):
        self.current_status = code
        brief = {"retry": "连接中断 · 自动重试", "fonts": "等待屏幕字体", "error": "同步已停止",
                 "service": "媒体服务重连中"}.get(code, message)
        self.status_label.setText("●  " + brief)
        self.status_label.setToolTip(message)
        color = "#9ce7bd" if code == "connected" else "#e4bc7a" if code in ("retry", "fonts", "error", "service") else "#90aaa7"
        self.status_label.setStyleSheet(f"color: {color};")
        if code != "connected":
            self.device.setText("屏幕尚未连接" if code == "idle" else "正在等待屏幕确认")

    @Slot(str)
    def append_log(self, message):
        self.log.appendPlainText(f"{datetime.now():%H:%M:%S}  {message}")

    def toggle_log(self):
        visible = not self.log.isVisible()
        self.log.setVisible(visible)
        self.log_button.setText("收起日志" if visible else "查看日志")

    @Slot(object)
    def update_state(self, snapshot):
        if snapshot.get("service_error"):
            self.summary.setText("媒体服务暂不可用，正在重试")
            return
        state, source = snapshot["state"], snapshot["source"]
        track = state["track"]
        self.title.setText(track["title"] or "等待音乐播放")
        self.title.setToolTip(track["title"])
        self.artist.setText(track["artist"] or "打开 QQ 音乐，播放一首歌")
        self.playback.setText({"playing": "播放中", "paused": "已暂停"}.get(track["status"], "等待播放"))
        position, duration = track["position_ms"], track["duration_ms"]
        self.time.setText(f"{clock(position)}  /  {clock(duration)}")
        self.progress.setValue(round(position * 1000 / duration) if duration else 0)
        lines = state["lyrics"]["lines"]
        index = bisect.bisect_right([line["time_ms"] for line in lines], position + state["offset_ms"]) - 1
        for row, label in enumerate(self.lyrics):
            selected = index + row - 2
            value = lines[selected]["text"] if 0 <= selected < len(lines) else ""
            if not lines and row == 2:
                value = "等待歌词" if track["title"] else "让音乐与文字相遇"
            label.setText(value)
            label.setToolTip(value)
        words = sum(len(line["words"]) for line in lines)
        self.lyric_status.setText(f"QQ 音乐本地缓存  ·  {'逐字歌词' if words else '整行歌词'}" if lines else "本地缓存中暂未找到歌词")
        if snapshot.get("board") is not None:
            self.last_board = snapshot["board"]
        if snapshot.get("latency") is not None:
            self.last_latency = snapshot["latency"]
        if self.current_status == "connected" and self.last_board:
            self.device.setText("屏幕字体已就绪  ·  SD 卡已识别" if self.last_board.get("sd_usb_ready") else "屏幕字体已就绪")
        self.summary.setText(f"已同步 {len(lines)} 行歌词" if self.current_status == "connected" else "媒体服务已就绪")

    def closeEvent(self, event):
        if self.worker.isRunning():
            self.closing = True
            self.connect_button.setEnabled(False)
            self.status_label.setText("正在停止同步…")
            self.worker.stop()
            event.ignore()
        else:
            event.accept()

    def worker_finished(self):
        if self.closing:
            self.close()
        else:
            self.want_connection = False
            self.ports.setEnabled(True)
            self.connect_button.setEnabled(False)


def icon():
    pixmap = QPixmap(64, 64)
    pixmap.fill(QColor("#101a21"))
    painter = QPainter(pixmap)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(QColor("#9ce7bd"))
    for x, height in [(14, 18), (25, 34), (36, 26), (47, 14)]:
        painter.drawRoundedRect(x, (64 - height) // 2, 6, height, 3, 3)
    painter.end()
    return QIcon(pixmap)


def main():
    parser = argparse.ArgumentParser(description="歌词屏同步助手")
    parser.add_argument("--port", default="")
    parser.add_argument("--screenshot", type=Path)
    parser.add_argument("--quit-after", type=int, default=0)
    args = parser.parse_args()
    app = QApplication(sys.argv)
    app.setStyle("Fusion")
    app.setStyleSheet(STYLE)
    app.setFont(QFont("Microsoft YaHei UI", 10))
    app.setWindowIcon(icon())
    name = "LyricsScreen.SyncAssistant.v1"
    existing = QLocalSocket()
    existing.connectToServer(name)
    if existing.waitForConnected(250):
        existing.write(b"show")
        existing.waitForBytesWritten(300)
        return 0
    server = QLocalServer()
    if not server.listen(name):
        QMessageBox.warning(None, "歌词屏", "同步助手已经启动，请切换到已有窗口。")
        return 1
    window = Window(args.port)
    def activate():
        connection = server.nextPendingConnection()
        if connection is not None:
            connection.disconnectFromServer()
            connection.deleteLater()
        window.showNormal()
        window.raise_()
        window.activateWindow()
    server.newConnection.connect(activate)
    window.show()
    if args.screenshot:
        QTimer.singleShot(5000, lambda: window.grab().save(str(args.screenshot)))
    if args.quit_after:
        QTimer.singleShot(args.quit_after, window.close)
    result = app.exec()
    server.close()
    return result


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        (ROOT / ".cache").mkdir(exist_ok=True)
        import traceback
        (ROOT / ".cache/gui-error.log").write_text(traceback.format_exc(), encoding="utf-8")
        raise
