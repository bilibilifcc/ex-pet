"""同步助手与月社妃共用一个 Qt 事件循环、托盘和设置窗口。"""
from pathlib import Path
import sys

from PySide6.QtWidgets import QSystemTrayIcon
from lyrics_host.qq_cache import decode_lock

PET_ROOT = Path(__file__).resolve().parents[3] / "桌宠制作"
sys.path.insert(0, str(PET_ROOT))

from desktop_pet.app import PetWindow
from desktop_pet.settings_dialog import SettingsDialog
from desktop_pet.theme import ACCENTS, settings_stylesheet


class AssistantSettings(SettingsDialog):
    def __init__(self, store, settings, parent):
        super().__init__(store, settings, parent)
        self.setWindowTitle("月社妃 · 参数设置")
        self.setMinimumWidth(580)
        self.lyrics_page = parent.lyrics_settings_page(self)
        self.tabs.insertTab(0, self.lyrics_page, "歌词与同步")
        self.tabs.setCurrentIndex(0)

    def accept(self):
        if self.lyrics_page.validate():
            super().accept()
        else:
            self.tabs.setCurrentIndex(0)


class Companion(PetWindow):
    def __init__(self, assistant):
        self.assistant = assistant
        auto_pet = assistant.settings.value("auto_pet", True, type=bool)
        super().__init__(prewarm_voice=auto_pet)
        self.tts.compute_lock = decode_lock
        self.menu.setStyleSheet(settings_stylesheet(self._resolved_theme, self.settings.accent_color))
        self.tray.setToolTip("月社妃 · 歌词同步助手")
        first = self.menu.actions()[0]
        first.setText("显示 / 隐藏桌宠")
        show = self.menu.addAction("打开同步助手", assistant.restore)
        self.menu.insertAction(first, show)
        collapse = self.menu.addAction("全部收起", self.collapse)
        self.menu.insertAction(first, collapse)
        if not auto_pet:
            self.active_timer.stop()

    def _apply_theme(self):
        super()._apply_theme()
        self.assistant.apply_theme(self._resolved_theme, self.settings.accent_color)
        if hasattr(self, "menu"):
            self.menu.setStyleSheet(settings_stylesheet(self._resolved_theme, self.settings.accent_color))

    def open_settings(self):
        self.assistant.configure_settings()

    def showEvent(self, event):
        super().showEvent(event)
        if not self.active_timer.isActive():
            self.assistant.update_pet_address()
            self.active_timer.start()

    def collapse(self):
        self.assistant.restore_pet = self.isVisible()
        self._hidden_for_fullscreen = False
        self.hide()
        self.assistant.hide()

    def _on_tray_activated(self, reason):
        if reason == QSystemTrayIcon.ActivationReason.Trigger:
            if self.assistant.isVisible() and not self.assistant.isMinimized():
                self.assistant.hide()
            else:
                self.assistant.restore()

    def quit_app(self):
        self.assistant.request_exit()

    def shutdown(self):
        self.active_timer.stop()
        super().quit_app()


def assistant_theme(mode, name):
    accent = ACCENTS.get(name, ACCENTS["berry"])
    dark = mode == "dark"
    panel = "#2d272e" if dark else "#fffefe"
    muted = "#c5b6bf" if dark else "#6f626a"
    highlight = accent["border"] if dark else accent["strong"]
    return settings_stylesheet(mode, name) + f"""
        QFrame#card {{ background: {panel}; border: 1px solid {accent['border']}; border-radius: 16px; }}
        QFrame#card QLabel {{ background: transparent; }}
        QLabel#heading {{ font-size: 24px; font-weight: 600; }}
        QLabel#muted, QPushButton#quiet {{ color: {muted}; }}
        QLabel#eyebrow, QLabel#highlight {{ color: {highlight}; font-weight: 600; }}
        QPushButton#quiet {{ background: transparent; padding: 6px; }}
        QPushButton:hover {{ background: {accent['strong']}; color: white; }}
        QPushButton:disabled {{ background: #827880; color: #ddd7da; }}
        QProgressBar {{ background: {panel}; border: none; border-radius: 3px; height: 6px; }}
        QProgressBar::chunk {{ background: {accent['base']}; border-radius: 3px; }}
        QPlainTextEdit {{ background: {panel}; border: 1px solid {accent['border']}; border-radius: 9px; padding: 8px; }}
    """
