"""Джарвис: Ctrl+J, голосовая команда, выполнение."""
import configparser
import ctypes
import json
import logging
import os
import sys
import threading
from ctypes import wintypes
from pathlib import Path

from PySide6.QtCore import QAbstractNativeEventFilter, QObject, Signal, Qt
from PySide6.QtWidgets import QApplication, QMessageBox

from agent import Agent
from overlay import Overlay
from voice import Recognizer, record

HERE = Path(__file__).parent
WM_HOTKEY, MOD_CONTROL, MOD_NOREPEAT, VK_J = 0x0312, 0x0002, 0x4000, 0x4A


class Bridge(QObject):
    state = Signal(str, str, int)
    level = Signal(float)
    ask = Signal(str, object)


class Jarvis(QAbstractNativeEventFilter):
    def __init__(self, config):
        super().__init__()
        self.config = config
        self.overlay, self.bridge = Overlay(), Bridge()
        self.bridge.state.connect(self.overlay.show_state)
        self.bridge.level.connect(self.overlay.set_level)
        self.bridge.ask.connect(self._ask)
        self.busy, self.stop, self.cancel = threading.Lock(), threading.Event(), threading.Event()
        self.recording = False
        self.recognizer = self.agent = None
        self.busy.acquire()
        threading.Thread(target=self._load, daemon=True).start()

    def _load(self):
        try:
            from openai import OpenAI
            llm = self.config["llm"]
            client = OpenAI(api_key=llm["api_key"], base_url=llm["base_url"], timeout=60)
            self.agent = Agent(client, llm["model"], os.path.expanduser("~"))
            self.recognizer = Recognizer()
            self.bridge.state.emit("done", "Джарвис готов. Нажмите Ctrl+J", 2500)
        except Exception as e:
            logging.exception("запуск")
            self.bridge.state.emit("error", f"Не удалось запуститься: {e}", 10000)
        finally:
            self.busy.release()

    def nativeEventFilter(self, event_type, message):
        if event_type == b"windows_generic_MSG":
            if wintypes.MSG.from_address(int(message)).message == WM_HOTKEY:
                self.hotkey()
                return True, 0
        return False, 0

    def hotkey(self):
        if self.busy.acquire(blocking=False):
            if not self.recognizer:
                self.busy.release()
                return
            self.stop.clear()
            self.cancel.clear()
            self.recording = True
            self.overlay.show_state("listen", "Слушаю…")
            threading.Thread(target=self._command, daemon=True).start()
        elif self.recording:
            self.stop.set()  # второе нажатие: закончить запись
        elif self.recognizer:
            self.cancel.set()  # нажатие во время работы: отменить
            self.overlay.show_state("think", "Отменяю…")
        else:
            self.overlay.show_state("loading", "Загружаюсь, подождите…", 2000)

    def _command(self):
        emit = self.bridge.state.emit
        try:
            audio = record(self.bridge.level.emit, self.stop)
            self.recording = False
            if audio is None:
                return emit("error", "Ничего не услышал", 2000)
            emit("think", "Распознаю…", 0)
            text = self.recognizer.text(audio)
            if not text:
                return emit("error", "Не разобрал", 2000)
            logging.info("команда: %s", text)
            emit("think", text, 0)
            answer = self.agent.run(text, self._confirm, self.cancel.is_set)
            emit("done", answer, min(3000 + len(answer) * 50, 12000))
        except Exception as e:
            logging.exception("команда")
            emit("error", f"Ошибка: {e}", 6000)
        finally:
            self.recording = False
            self.busy.release()

    def _confirm(self, name, args) -> bool:
        box = {"event": threading.Event(), "ok": False}
        self.bridge.ask.emit(f"{name}\n\n{json.dumps(args, ensure_ascii=False, indent=2)}", box)
        box["event"].wait()
        return box["ok"]

    def _ask(self, details, box):
        try:
            self.overlay.dismiss()
            dialog = QMessageBox(QMessageBox.Warning, "Джарвис: подтверждение",
                                 "Выполнить это действие?")
            dialog.setTextFormat(Qt.PlainText)
            dialog.setInformativeText(details[:600])
            if len(details) > 600:
                dialog.setDetailedText(details)
            dialog.setStandardButtons(QMessageBox.Yes | QMessageBox.No)
            dialog.setDefaultButton(QMessageBox.No)
            dialog.setWindowFlag(Qt.WindowStaysOnTopHint)
            box["ok"] = dialog.exec() == QMessageBox.Yes
            self.overlay.show_state("think", "Работаю…")
        finally:
            box["event"].set()


def main():
    logging.basicConfig(filename=HERE / "jarvis.log", level=logging.INFO, encoding="utf-8",
                        format="%(asctime)s %(levelname)s %(message)s")
    if sys.stdout is None:  # pythonw: консоли нет
        sys.stdout = sys.stderr = open(HERE / "console.log", "w", encoding="utf-8")
    kernel32 = ctypes.windll.kernel32
    mutex = kernel32.CreateMutexW(None, False, "JarvisSingleInstance")
    if kernel32.GetLastError() == 183:  # уже запущен
        return
    config = configparser.ConfigParser()
    config.read(HERE / "config.ini", encoding="utf-8-sig")
    app = QApplication(sys.argv)
    app.setQuitOnLastWindowClosed(False)
    jarvis = Jarvis(config)
    app.installNativeEventFilter(jarvis)
    if not ctypes.windll.user32.RegisterHotKey(None, 1, MOD_CONTROL | MOD_NOREPEAT, VK_J):
        QMessageBox.critical(None, "Джарвис", "Ctrl+J уже занят другой программой.")
        return
    app.exec()
    kernel32.CloseHandle(mutex)


if __name__ == "__main__":
    main()
