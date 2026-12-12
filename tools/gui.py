"""P4 歌词同步桌面界面。"""
import argparse
import bisect
from datetime import datetime
from pathlib import Path
import sys

from PySide6.QtCore import QEvent, QSettings, QTimer, Qt, Slot
from PySide6.QtGui import QFont, QIcon
from PySide6.QtNetwork import QLocalServer, QLocalSocket
from PySide6.QtWidgets import (
    QSystemTrayIcon, QFormLayout, QSpinBox, QApplication, QCheckBox, QComboBox, QFrame, QHBoxLayout, QLabel,
    QMainWindow, QMessageBox, QPlainTextEdit, QProgressBar, QPushButton, QLineEdit,
    QSizePolicy, QVBoxLayout, QWidget, QFileDialog, QInputDialog,
)
from gui_worker import SyncWorker
from music_upload_worker import MusicUploadWorker
from music_upload import collect_files, qrc_target_stem
from qrc_import import music_stem
from bridge import numeric
from websocket_transport import normalize_url
from lyrics_host.languages import project_lyrics

from pet_companion import AssistantSettings, Companion, PET_ROOT, assistant_theme
from desktop_pet.config import SettingsStore
from desktop_pet.single_instance import SingleInstanceGuard
from desktop_pet.theme import resolve_theme

ROOT = Path(__file__).resolve().parents[1]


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
    def __init__(self, preferred_url=""):
        super().__init__()
        self.setWindowTitle("月社妃 · 歌词同步助手")
        self.resize(1020, 730)
        self.setMinimumSize(900, 670)
        self.settings = QSettings("LyricsScreen", "SyncAssistant")
        self.preferred_url = preferred_url or self.settings.value("websocket_url", "")
        self.want_connection = False
        self.closing = False
        self.last_board = None
        self.last_latency = None
        self.current_status = "idle"
        self.music_upload = None
        canvas = QWidget()
        self.setCentralWidget(canvas)
        layout = QVBoxLayout(canvas)
        layout.setContentsMargins(30, 24, 30, 20)
        layout.setSpacing(18)
        top = QHBoxLayout()
        headings = QVBoxLayout()
        headings.addWidget(text("月社妃", "heading"))
        headings.addWidget(text("歌词同步助手", "muted"))
        top.addLayout(headings)
        top.addStretch()
        self.status_label = text("●  等待连接", "muted")
        self.status_label.setMinimumWidth(280)
        self.status_label.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        top.addWidget(self.status_label)
        top.addSpacing(16)
        self.settings_button = QPushButton("参数设置")
        self.settings_button.clicked.connect(self.configure_settings)
        self.pet_button = QPushButton("桌宠对话")
        self.pet_button.clicked.connect(lambda: self.open_pet(chat=True))
        top.addWidget(self.pet_button)
        top.addWidget(self.settings_button)
        self.collapse_button = QPushButton("全部收起")
        self.collapse_button.hide()
        top.addWidget(self.collapse_button)
        self.pet = None
        self.settings_dialog = None
        self.tray_enabled = False
        self.restore_pet = False
        self.apply_theme(resolve_theme("system"), "berry")
        layout.addLayout(top)

        connections = QFrame()
        connections.setObjectName("card")
        controls = QHBoxLayout(connections)
        controls.setContentsMargins(20, 18, 20, 18)
        controls.setSpacing(12)
        controls.addWidget(text("连接屏幕"))
        self.address = QLineEdit(self.preferred_url)
        self.address.setPlaceholderText("ws://开发板IP/ws（地址显示在屏幕底部）")
        self.address.setMinimumWidth(280)
        controls.addWidget(self.address, 1)
        self.connect_button = QPushButton("连接屏幕")
        self.connect_button.setObjectName("primary")
        self.connect_button.clicked.connect(self.toggle_connection)
        controls.addWidget(self.connect_button)
        self.auto_connect = QCheckBox("启动时自动连接")
        self.auto_connect.setChecked(self.settings.value("auto_connect", False, type=bool))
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
        self.title.setStyleSheet("font-size: 24px; font-weight: 600;")
        song_layout.addWidget(self.title)
        self.artist = text("打开 QQ 音乐，播放一首歌", "muted")
        self.artist.setWordWrap(True)
        self.artist.setMaximumHeight(70)
        song_layout.addWidget(self.artist)
        song_layout.addStretch()
        self.playback = text("等待播放")
        self.playback.setObjectName("highlight")
        song_layout.addWidget(self.playback)
        self.device = text("屏幕尚未连接", "muted")
        self.device.setWordWrap(True)
        song_layout.addWidget(self.device)
        content.addWidget(song, 1)

        preview = QFrame()
        preview.setObjectName("card")
        preview_layout = QVBoxLayout(preview)
        preview_layout.setContentsMargins(24, 16, 24, 16)
        preview_layout.setSpacing(3)
        preview_heading = QHBoxLayout()
        preview_heading.addWidget(text("歌词预览", "eyebrow"))
        preview_heading.addStretch()
        self.language_mode = QComboBox()
        for label, mode in [("中文", "chinese"), ("外语", "original"), ("同时", "both")]:
            self.language_mode.addItem(label, mode)
        saved_mode = self.settings.value("language_mode", "original")
        self.language_mode.setCurrentIndex(max(0, self.language_mode.findData(saved_mode)))
        self.language_mode.setToolTip("同步切换开发板、电脑预览和 LVGL 仿真。外语为歌曲原文；无中文翻译时显示原文，暂不显示音译。")
        self.language_mode.currentIndexChanged.connect(self.change_language)
        preview_heading.addWidget(self.language_mode)
        preview_layout.addLayout(preview_heading)
        preview_layout.addStretch(1)
        self.lyrics = []
        self.secondary_lyrics = []
        self.lyric_rows = []
        for index in range(5):
            row = QWidget()
            row.setStyleSheet("background: transparent;")
            row_layout = QVBoxLayout(row)
            row_layout.setContentsMargins(0, 0, 0, 0)
            row_layout.setSpacing(2)
            line = text("等待歌词" if index == 2 else "")
            line.setAlignment(Qt.AlignmentFlag.AlignVCenter)
            line.setMinimumHeight(26 if index != 2 else 40)
            line.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
            line.setTextFormat(Qt.TextFormat.PlainText)
            line.setObjectName("highlight" if index == 2 else "muted")
            line.setStyleSheet(f"font-size: {24 if index == 2 else 16}px; font-weight: {600 if index == 2 else 400};")
            secondary = text("", "muted")
            secondary.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
            secondary.setStyleSheet(f"font-size: {16 if index == 2 else 12}px;")
            secondary.hide()
            row_layout.addWidget(secondary)
            row_layout.addWidget(line)
            preview_layout.addWidget(row)
            self.lyrics.append(line)
            self.secondary_lyrics.append(secondary)
            self.lyric_rows.append(row)
        preview_layout.addStretch(1)
        self.lyric_status = text("只读取 QQ 音乐本地缓存", "muted")
        preview_layout.addWidget(self.lyric_status)
        content.addWidget(preview, 2)
        layout.addLayout(content, 1)

        timing = QFrame()
        timing.setObjectName("card")
        timing_row = QHBoxLayout(timing)
        timing_row.setContentsMargins(20, 12, 20, 12)
        timing_row.setSpacing(12)
        timing_row.addWidget(text("歌词时间"))
        self.offset_label = text("未偏移")
        self.offset_label.setMinimumWidth(115)
        timing_row.addWidget(self.offset_label)
        timing_row.addStretch()
        self.offset_step = QComboBox()
        for label, milliseconds in [("每次 0.1 秒", 100), ("每次 0.5 秒", 500), ("每次 1 秒", 1000)]:
            self.offset_step.addItem(label, milliseconds)
        saved_step = self.settings.value("offset_step_ms", 100, type=int)
        self.offset_step.setCurrentIndex(max(0, self.offset_step.findData(saved_step)))
        self.offset_step.currentIndexChanged.connect(
            lambda: self.settings.setValue("offset_step_ms", self.offset_step.currentData()))
        timing_row.addWidget(self.offset_step)
        self.advance_button = QPushButton("歌词前移")
        self.advance_button.clicked.connect(lambda: self.adjust_offset(self.offset_step.currentData()))
        self.advance_button.setToolTip("让歌词更早显示；歌词比音乐慢时使用")
        timing_row.addWidget(self.advance_button)
        self.delay_button = QPushButton("歌词滞后")
        self.delay_button.clicked.connect(lambda: self.adjust_offset(-self.offset_step.currentData()))
        self.delay_button.setToolTip("让歌词更晚显示；歌词比音乐快时使用")
        timing_row.addWidget(self.delay_button)
        self.reset_offset_button = QPushButton("归零")
        self.reset_offset_button.clicked.connect(lambda: self.set_offset(0))
        timing_row.addWidget(self.reset_offset_button)
        timing.setToolTip("调整同时作用于歌词预览与屏幕，对所有歌曲生效并自动保存，范围为前后60秒")
        layout.addWidget(timing)

        progress_row = QHBoxLayout()
        self.progress = QProgressBar()
        self.progress.setRange(0, 1000)
        self.progress.setTextVisible(False)
        progress_row.addWidget(self.progress, 1)
        progress_row.addSpacing(12)
        self.time = text("00:00  /  00:00", "muted")
        progress_row.addWidget(self.time)
        layout.addLayout(progress_row)

        import_row = QHBoxLayout()
        self.import_button = QPushButton("导入音乐 / 歌词到屏幕")
        self.import_button.clicked.connect(self.import_music)
        import_row.addWidget(self.import_button)
        self.import_status = text("支持 MP3、WAV；QRC 自动转换为逐字歌词", "muted")
        import_row.addWidget(self.import_status, 1)
        self.import_cancel = QPushButton("取消导入")
        self.import_cancel.clicked.connect(lambda: self.music_upload.stop() if self.music_upload else None)
        self.import_cancel.hide()
        import_row.addWidget(self.import_cancel)
        layout.addLayout(import_row)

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
        self.worker.set_language_mode(self.language_mode.currentData())
        self.last_snapshot = None
        self.set_offset(self.settings.value("offset_ms", 0, type=int))
        self.worker.snapshot.connect(self.update_state)
        self.worker.connection_changed.connect(self.update_connection)
        self.worker.log_message.connect(self.append_log)
        self.worker.finished.connect(self.worker_finished)
        self.worker.start()
        if self.auto_connect.isChecked() and self.preferred_url:
            QTimer.singleShot(0, self.toggle_connection)

    def adjust_offset(self, delta):
        self.set_offset(self.offset_ms + delta)

    def change_language(self):
        mode = self.language_mode.currentData()
        self.settings.setValue("language_mode", mode)
        self.worker.set_language_mode(mode)
        if self.last_snapshot is not None:
            self.update_state(self.last_snapshot)

    def set_offset(self, value):
        self.offset_ms = max(-60000, min(60000, int(value)))
        self.worker.set_offset_ms(self.offset_ms)
        self.settings.setValue("offset_ms", self.offset_ms)
        seconds = f"{abs(self.offset_ms) / 1000:.3f}".rstrip("0")
        if seconds.endswith("."):
            seconds += "0"
        self.offset_label.setText("未偏移" if not self.offset_ms else
                                  f"{'前移' if self.offset_ms > 0 else '滞后'} {seconds} 秒")
        self.advance_button.setEnabled(self.offset_ms < 60000)
        self.delay_button.setEnabled(self.offset_ms > -60000)
        self.reset_offset_button.setEnabled(self.offset_ms != 0)
        if self.last_snapshot is not None:
            self.update_state(self.last_snapshot)

    def apply_theme(self, mode, accent):
        self.setStyleSheet(assistant_theme(mode, accent))

    def restore(self):
        if self.restore_pet and self.pet:
            self.pet.show()
            self.restore_pet = False
        self.showNormal()
        self.raise_()
        self.activateWindow()

    def attach_pet(self):
        if not self.pet_guard.acquire():
            return False
        self.pet = Companion(self)
        self.pet_guard.activation_requested.connect(lambda: self.open_pet(chat=True))
        self.tray_enabled = QSystemTrayIcon.isSystemTrayAvailable()
        self.collapse_button.setVisible(self.tray_enabled)
        self.collapse_button.clicked.connect(self.pet.collapse)
        QApplication.instance().setQuitOnLastWindowClosed(False)
        return True

    def open_pet(self, chat=False):
        if self.closing:
            return
        if not self.pet and not self.attach_pet():
            return
        if self.pet.active_timer.isActive():
            self.update_pet_address()
        if chat:
            self.pet.show_chat()
        else:
            self.pet.show()

    def update_pet_address(self):
        address = self.address.text().strip()
        try:
            self.pet.set_device_address(normalize_url(address) if address else "")
        except ValueError as error:
            self.append_log(str(error))

    def configure_settings(self):
        if self.settings_dialog:
            self.settings_dialog.raise_()
            self.settings_dialog.activateWindow()
            return
        self.settings.sync()
        store = self.pet.settings_store if self.pet else SettingsStore()
        settings = self.pet.settings if self.pet else store.load()
        dialog = AssistantSettings(store, settings, self)
        self.settings_dialog = dialog
        if dialog.exec():
            dialog.lyrics_page.save()
            if self.pet:
                self.pet.apply_settings()
            else:
                self.apply_theme(resolve_theme(settings.theme_mode), settings.accent_color)
        self.settings_dialog = None
        dialog.deleteLater()

    def lyrics_settings_page(self, dialog):
        page = QWidget()
        layout = QVBoxLayout(page)
        layout.setContentsMargins(24, 22, 24, 22)
        layout.setSpacing(12)
        layout.addWidget(text("QQ 音乐歌词目录", "eyebrow"))
        row = QHBoxLayout()
        directory = QLineEdit(self.settings.value("lyrics_dir", ""))
        directory.setPlaceholderText("留空时自动查找 QQ 音乐缓存")
        row.addWidget(directory, 1)
        browse = QPushButton("浏览…")

        def choose():
            selected = QFileDialog.getExistingDirectory(dialog, "选择歌词目录", directory.text())
            if selected:
                directory.setText(selected)

        browse.clicked.connect(choose)
        row.addWidget(browse)
        automatic = QPushButton("自动查找")
        automatic.clicked.connect(directory.clear)
        row.addWidget(automatic)
        layout.addLayout(row)
        recursive = QCheckBox("同时搜索子目录")
        recursive.setChecked(self.settings.value("lyrics_recursive", False, type=bool))
        layout.addWidget(recursive)
        interval = QSpinBox()
        interval.setRange(1, 300)
        interval.setSuffix(" 秒")
        interval.setValue(self.settings.value("lyrics_scan_seconds", 2, type=int))
        scan = QHBoxLayout()
        scan.addWidget(text("缓存扫描间隔"))
        scan.addWidget(interval)
        scan.addStretch()
        layout.addLayout(scan)
        cache = (self.last_snapshot or {}).get("source", {}).get("cache", {})
        if cache:
            paths = "、".join(cache["directories"]) or "未找到缓存目录"
            status = text(f"当前索引共 {cache['song_count']} 首 · {paths}", "muted")
            status.setWordWrap(True)
            layout.addWidget(status)
        layout.addSpacing(6)
        layout.addWidget(text("歌词显示与同步", "eyebrow"))
        form = QFormLayout()
        form.setSpacing(10)
        language = QComboBox()
        step = QComboBox()
        for target, source in ((language, self.language_mode), (step, self.offset_step)):
            for index in range(source.count()):
                target.addItem(source.itemText(index), source.itemData(index))
            target.setCurrentIndex(source.currentIndex())
        offset = QSpinBox()
        offset.setRange(-60000, 60000)
        offset.setSuffix(" 毫秒")
        offset.setValue(self.offset_ms)
        offset.setSingleStep(step.currentData())
        step.currentIndexChanged.connect(lambda: offset.setSingleStep(step.currentData()))
        form.addRow("歌词语言", language)
        form.addRow("时间调整步长", step)
        form.addRow("时间偏移", offset)
        form.addRow("", text("正值让歌词提前，负值让歌词滞后", "muted"))
        layout.addLayout(form)
        auto_connect = QCheckBox("启动时自动连接屏幕")
        auto_connect.setChecked(self.auto_connect.isChecked())
        layout.addWidget(auto_connect)
        auto_pet = QCheckBox("启动时显示桌宠")
        auto_pet.setChecked(self.settings.value("auto_pet", True, type=bool))
        layout.addWidget(auto_pet)
        layout.addSpacing(6)
        layout.addStretch()

        def validate():
            path = directory.text().strip()
            if path and not Path(path).is_dir():
                QMessageBox.warning(dialog, "歌词目录", "请选择一个存在的目录，或清空路径以自动查找。")
                return False
            return True

        def save():
            path = directory.text().strip()
            self.settings.setValue("lyrics_dir", str(Path(path).resolve()) if path else "")
            self.settings.setValue("lyrics_recursive", recursive.isChecked())
            self.settings.setValue("lyrics_scan_seconds", interval.value())
            self.language_mode.setCurrentIndex(language.currentIndex())
            self.offset_step.setCurrentIndex(step.currentIndex())
            self.set_offset(offset.value())
            self.auto_connect.setChecked(auto_connect.isChecked())
            self.settings.setValue("auto_pet", auto_pet.isChecked())
            self.settings.sync()

        page.validate = validate
        page.save = save
        return page

    def toggle_connection(self):
        if self.want_connection:
            self.worker.disconnect_device()
            self.want_connection = False
            self.connect_button.setText("连接屏幕")
            self.address.setEnabled(True)
        else:
            try:
                port = normalize_url(self.address.text())
            except ValueError as error:
                self.append_log(str(error))
                self.status_label.setText(str(error))
                return
            self.address.setText(port)
            self.preferred_url = port
            self.settings.setValue("websocket_url", port)
            self.worker.connect_url(port)
            if self.pet and self.pet.active_timer.isActive():
                self.pet.set_device_address(port)
            self.want_connection = True
            self.connect_button.setText("断开连接")
            self.address.setEnabled(False)

    @Slot(str, str)
    def update_connection(self, code, message):
        self.current_status = code
        brief = {"retry": "连接中断 · 自动重试", "fonts": "等待屏幕字体", "error": "同步已停止",
                 "service": "媒体服务重连中"}.get(code, message)
        self.status_label.setText("●  " + brief)
        self.status_label.setToolTip(message)
        self.status_label.setObjectName("highlight" if code == "connected" else "muted")
        self.status_label.style().polish(self.status_label)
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
        self.last_snapshot = snapshot
        track = state["track"]
        self.title.setText(track["title"] or "等待音乐播放")
        self.title.setToolTip(track["title"])
        self.artist.setText(track["artist"] or "打开 QQ 音乐，播放一首歌")
        self.playback.setText({"playing": "播放中", "paused": "已暂停"}.get(track["status"], "等待播放"))
        position, duration = track["position_ms"], track["duration_ms"]
        self.time.setText(f"{clock(position)}  /  {clock(duration)}")
        self.progress.setValue(round(position * 1000 / duration) if duration else 0)
        preview = project_lyrics(source.get("lyrics") or state["lyrics"], self.language_mode.currentData())
        lines = preview.get("lines", [])
        # 按当前控件值立即刷新预览，不等待下一次后台状态返回。
        offset = max(-600000, min(600000, numeric(source.get("offset_ms"), -600000, 600000) + self.offset_ms))
        index = bisect.bisect_right([line["time_ms"] for line in lines], position + offset) - 1
        for row, label in enumerate(self.lyrics):
            selected = index + row - 2
            value = lines[selected]["text"] if 0 <= selected < len(lines) else ""
            secondary = ""
            if preview["bilingual"] and 0 <= selected < len(lines) and lines[selected].get("translation"):
                secondary, value = value, lines[selected]["translation"]
            if not lines and row == 2:
                value = "等待歌词" if track["title"] else "让音乐与文字相遇"
            label.setText(value)
            label.setToolTip(value)
            label.setMinimumHeight(38 if row == 2 else 24)
            self.lyric_rows[row].setVisible(not preview["bilingual"] or row in (1, 2, 3))
            self.secondary_lyrics[row].setText(secondary)
            self.secondary_lyrics[row].setToolTip(secondary)
            self.secondary_lyrics[row].setVisible(bool(secondary))
        words = sum(len(line.get("words", [])) for line in lines)
        self.lyric_status.setText(f"QQ 音乐本地缓存  ·  {'逐字歌词' if words else '整行歌词'}" if lines else "本地缓存中暂未找到歌词")
        if self.language_mode.currentData() != "original" and not preview["translation_available"] and lines:
            self.lyric_status.setText("缓存中暂无中文翻译，显示原文")
        if snapshot.get("board") is not None:
            self.last_board = snapshot["board"]
        if snapshot.get("latency") is not None:
            self.last_latency = snapshot["latency"]
        if self.current_status == "connected" and self.last_board:
            self.device.setText("屏幕字体已就绪  ·  SD 卡已识别" if self.last_board.get("sd_usb_ready") else "屏幕字体已就绪")
        self.summary.setText(f"已同步 {len(lines)} 行歌词" if self.current_status == "connected" else "媒体服务已就绪")

    def import_music(self):
        try:
            address = normalize_url(self.address.text())
        except ValueError as error:
            QMessageBox.warning(self, "导入音乐", str(error))
            return
        paths, _ = QFileDialog.getOpenFileNames(self, "选择音乐或歌词（同名歌词自动导入）", "",
            "音乐与歌词 (*.mp3 *.wav *.lrc *.json *.qrc);;所有文件 (*)")
        if not paths:
            return
        try:
            files = collect_files(paths)
            qrc_targets = {}
            for path in files:
                if path.suffix.lower() != ".qrc":
                    continue
                suggestion = qrc_target_stem(path, files)
                name, accepted = QInputDialog.getText(self, "QRC 配套歌曲",
                    f"{path.name}\n开发板上配套音乐的文件名（不含 .mp3 / .wav）：", text=suggestion)
                if not accepted:
                    return
                qrc_targets[str(path)] = music_stem(name)
        except (OSError, ValueError) as error:
            QMessageBox.warning(self, "导入音乐", str(error))
            return
        self.import_button.setEnabled(False)
        self.import_cancel.show()
        self.import_status.setText("正在连接屏幕…")
        self.music_upload = MusicUploadWorker(address, paths, self, qrc_targets=qrc_targets)
        self.music_upload.progress.connect(lambda name, percent: self.import_status.setText(f"正在处理 {name} · {percent}%"))
        self.music_upload.result.connect(self.music_import_result)
        self.music_upload.finished.connect(self.music_import_finished)
        self.music_upload.start()

    def music_import_result(self, success, message):
        self.import_status.setText("导入完成" if success else "导入未完成")
        self.append_log(message)
        if not self.closing:
            if success:
                QMessageBox.information(self, "导入音乐", message)
            else:
                QMessageBox.warning(self, "导入音乐", message)

    def music_import_finished(self):
        self.import_button.setEnabled(True)
        self.import_cancel.hide()
        if self.music_upload:
            self.music_upload.deleteLater()
            self.music_upload = None
        if self.closing and not self.worker.isRunning():
            self.close()

    def changeEvent(self, event):
        super().changeEvent(event)
        if event.type() == QEvent.Type.WindowStateChange and self.isMinimized() and self.tray_enabled:
            QTimer.singleShot(0, self.hide_minimized)

    def hide_minimized(self):
        if self.isMinimized():
            self.hide()

    def request_exit(self):
        self.closing = True
        self.close()

    def closeEvent(self, event):
        if self.tray_enabled and not self.closing:
            event.ignore()
            self.hide()
            return
        if self.music_upload and self.music_upload.isRunning():
            self.closing = True
            self.music_upload.stop()
            self.worker.stop()
            event.ignore()
            return
        if self.worker.isRunning():
            self.closing = True
            self.connect_button.setEnabled(False)
            self.status_label.setText("正在停止同步…")
            self.worker.stop()
            event.ignore()
        else:
            event.accept()
            if self.pet:
                self.pet.shutdown()

    def worker_finished(self):
        if self.closing:
            self.close()
        else:
            self.want_connection = False
            self.address.setEnabled(True)
            self.connect_button.setEnabled(False)


def main():
    parser = argparse.ArgumentParser(description="歌词屏同步助手")
    parser.add_argument("--url", default="", help="ws://开发板IP/ws")
    parser.add_argument("--screenshot", type=Path)
    parser.add_argument("--quit-after", type=int, default=0)
    args = parser.parse_args()
    app = QApplication(sys.argv)
    app.setStyle("Fusion")
    app.setFont(QFont("Microsoft YaHei UI", 10))
    app.setWindowIcon(QIcon(str(PET_ROOT / "assets/icon.png")))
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
    window = Window(args.url)
    window.pet_guard = SingleInstanceGuard("YuesheFeiDesktopPet.instance", app)
    if window.attach_pet():
        if window.settings.value("auto_pet", True, type=bool):
            window.open_pet()
    else:
        window.append_log("已检测到独立桌宠，退出独立桌宠并重开助手后可共用托盘。")

    def activate():
        connection = server.nextPendingConnection()
        if connection is not None:
            connection.disconnectFromServer()
            connection.deleteLater()
        window.restore()
    server.newConnection.connect(activate)
    window.show()
    if args.screenshot:
        QTimer.singleShot(5000, lambda: window.grab().save(str(args.screenshot)))
    if args.quit_after:
        QTimer.singleShot(args.quit_after, window.request_exit)
    result = app.exec()
    window.pet_guard.close()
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
