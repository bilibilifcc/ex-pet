"""音乐导入的界面后台任务；与实时歌词同步使用独立连接。"""
import threading
from PySide6.QtCore import QThread, Signal
from music_upload import upload_files


class MusicUploadWorker(QThread):
    progress = Signal(str, int)
    result = Signal(bool, str)

    def __init__(self, address, paths, parent=None, qrc_targets=None):
        super().__init__(parent)
        self.address, self.paths = address, paths
        self.qrc_targets = qrc_targets
        self.stopped = threading.Event()

    def stop(self):
        self.stopped.set()

    def run(self):
        try:
            files = upload_files(self.address, self.paths,
                lambda name, done, total: self.progress.emit(name, int(done * 100 / total)), self.stopped, self.qrc_targets)
            self.result.emit(True, f"已导入 {len(files)} 个文件，开发板歌曲列表已刷新")
        except (OSError, ValueError, TimeoutError, InterruptedError) as error:
            detail = str(error)
            translations = {
                "file_exists": "SD 卡已有同名文件。请更名后导入，或在 USB 文件模式中管理原文件。",
                "sd_unavailable_or_usb_mode": "SD 卡不可用或处于 USB 文件模式，请重启开发板恢复本地模式。",
                "sha256_mismatch": "文件校验失败，请重新导入。",
                "sd_write_failed": "SD 卡写入失败，请检查剩余空间及内存卡。",
            }
            for code, message in translations.items():
                if detail.endswith(code):
                    detail = message
                    break
            self.result.emit(False, detail)
