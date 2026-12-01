"""
BMW EntryNav2 / NBT Evo SSH Activator - GUI Application (PyQt6)
==============================================================
Clean, one-click desktop GUI interface for activating SSH over ENET port 6801.
"""

import sys
from pathlib import Path
from PyQt6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout,
    QLabel, QLineEdit, QPushButton, QTextEdit, QProgressBar,
    QMessageBox, QGroupBox
)
from PyQt6.QtCore import Qt, QThread, pyqtSignal
from PyQt6.QtGui import QTextCursor

from bmw_ssh_tool.session import ActivationSession, ActivationError
from bmw_ssh_tool.transport import ENETConnectionError


class WorkerThread(QThread):
    log_signal = pyqtSignal(str, str)       # (message, level)
    progress_signal = pyqtSignal(float)     # percentage 0..100
    finished_signal = pyqtSignal(bool, str) # (success, result_message)

    def __init__(self, action: str, ip: str, port: int):
        super().__init__()
        self.action = action
        self.ip = ip
        self.port = port

    def run(self):
        def progress_cb(msg: str, pct: float):
            self.log_signal.emit(f"[{pct:.0f}%] {msg}", "info")
            self.progress_signal.emit(pct)

        session = ActivationSession(
            host=self.ip,
            port=self.port,
            key_blob=None, # Keyless direct mode
            timeout=6.0,
            reboot_timeout=55.0,
            progress_cb=progress_cb
        )

        try:
            if self.action == "identify":
                self.log_signal.emit(f"Подключение к {self.ip}:{self.port} для идентификации...", "info")
                info = session.run_identification()
                res = f"VIN: {info['vin']}\nПО: {info['firmware']}\nСерийный номер: {info['serial']}"
                self.log_signal.emit(f"Успешно:\n{res}", "success")
                self.progress_signal.emit(100.0)
                self.finished_signal.emit(True, res)

            elif self.action == "activate":
                self.log_signal.emit("=== НАЧАЛО АКТИВАЦИИ SSH (БЕСКЛЮЧЕВОЙ РЕЖИМ) ===", "info")
                ok = session.activate_ssh()
                if ok:
                    msg = "SSH успешно активирован персистентно! Порт 22 слушает."
                    self.log_signal.emit(msg, "success")
                    self.finished_signal.emit(True, msg)
                else:
                    msg = "Рутины отправлены. Проверьте порт 22 кнопкой 'Проверить SSH'."
                    self.log_signal.emit(msg, "warn")
                    self.finished_signal.emit(True, msg)

            elif self.action == "check_ssh":
                self.log_signal.emit(f"Проверка порта 22 на {self.ip}...", "info")
                if session.check_ssh_port(timeout=3.0):
                    msg = f"Порт 22 ОТКРЫТ на {self.ip}!\nКоманда для входа:\nssh -o HostKeyAlgorithms=+ssh-rsa root@{self.ip}"
                    self.log_signal.emit(msg, "success")
                    self.finished_signal.emit(True, msg)
                else:
                    msg = f"Порт 22 закрыт на {self.ip}."
                    self.log_signal.emit(msg, "error")
                    self.finished_signal.emit(False, msg)

        except (ActivationError, ENETConnectionError, Exception) as e:
            self.log_signal.emit(f"Ошибка: {str(e)}", "error")
            self.finished_signal.emit(False, str(e))


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("BMW EntryNav2 / NBT Evo SSH Activator")
        self.resize(680, 560)
        self.worker: WorkerThread | None = None
        self._init_ui()

    def _init_ui(self):
        central = QWidget()
        self.setCentralWidget(central)
        main_layout = QVBoxLayout(central)
        main_layout.setSpacing(10)

        # Style sheet (Dark Modern)
        self.setStyleSheet("""
            QMainWindow { background-color: #1e1e24; color: #f0f0f5; }
            QWidget { font-family: 'Segoe UI', Tahoma, sans-serif; font-size: 13px; color: #f0f0f5; }
            QGroupBox { border: 1px solid #3d3d4a; border-radius: 6px; margin-top: 10px; font-weight: bold; padding: 10px; background-color: #272730; }
            QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 5px; color: #61afef; }
            QLineEdit { background-color: #17171c; border: 1px solid #474757; border-radius: 4px; padding: 6px; color: #ffffff; }
            QLineEdit:focus { border: 1px solid #61afef; }
            QPushButton { background-color: #3b3f4c; border: 1px solid #4c5263; border-radius: 5px; padding: 8px 14px; font-weight: bold; }
            QPushButton:hover { background-color: #4b5263; }
            QPushButton:pressed { background-color: #2c313c; }
            QPushButton#btnActivate { background-color: #2da44e; color: #ffffff; border: none; font-size: 15px; font-weight: bold; padding: 12px; }
            QPushButton#btnActivate:hover { background-color: #2c974b; }
            QPushButton#btnActivate:disabled { background-color: #444c56; color: #8b949e; }
            QTextEdit { background-color: #141418; border: 1px solid #33333d; border-radius: 5px; font-family: 'Consolas', monospace; font-size: 12px; color: #dcdfe4; }
            QProgressBar { border: 1px solid #3d3d4a; border-radius: 4px; text-align: center; background-color: #17171c; height: 16px; }
            QProgressBar::chunk { background-color: #61afef; border-radius: 3px; }
        """)

        # 1. Connection Group
        conn_group = QGroupBox("Параметры подключения ENET")
        conn_layout = QHBoxLayout(conn_group)
        
        conn_layout.addWidget(QLabel("IP адрес ГУ:"))
        self.ip_input = QLineEdit("169.254.1.0")
        self.ip_input.setFixedWidth(130)
        conn_layout.addWidget(self.ip_input)

        conn_layout.addWidget(QLabel("Порт:"))
        self.port_input = QLineEdit("6801")
        self.port_input.setFixedWidth(65)
        conn_layout.addWidget(self.port_input)

        btn_preset_auto = QPushButton("Авто/Кабель (169.254.1.0)")
        btn_preset_auto.clicked.connect(lambda: self.ip_input.setText("169.254.1.0"))
        conn_layout.addWidget(btn_preset_auto)

        btn_preset_bench = QPushButton("Стенд (192.168.16.101)")
        btn_preset_bench.clicked.connect(lambda: self.ip_input.setText("192.168.16.101"))
        conn_layout.addWidget(btn_preset_bench)

        main_layout.addWidget(conn_group)

        # 2. Main Action Buttons
        action_layout = QHBoxLayout()
        self.btn_identify = QPushButton("1. Паспорт блока (VIN / ПО)")
        self.btn_identify.clicked.connect(lambda: self._start_action("identify"))
        action_layout.addWidget(self.btn_identify)

        self.btn_check_ssh = QPushButton("3. Проверить SSH (порт 22)")
        self.btn_check_ssh.clicked.connect(lambda: self._start_action("check_ssh"))
        action_layout.addWidget(self.btn_check_ssh)
        main_layout.addLayout(action_layout)

        # 3. Big Activate Button
        self.btn_activate = QPushButton("2. АКТИВИРОВАТЬ SSH В ОДИН КЛИК")
        self.btn_activate.setObjectName("btnActivate")
        self.btn_activate.clicked.connect(lambda: self._start_action("activate"))
        main_layout.addWidget(self.btn_activate)

        # 4. Progress Bar
        self.progress_bar = QProgressBar()
        self.progress_bar.setValue(0)
        main_layout.addWidget(self.progress_bar)

        # 5. Log Area
        main_layout.addWidget(QLabel("Журнал диагностики и сессии:"))
        self.log_area = QTextEdit()
        self.log_area.setReadOnly(True)
        main_layout.addWidget(self.log_area)

        self._append_log("Программа готова к работе. Подключите ПК к авто по ENET-кабелю и нажмите 'Паспорт блока' или 'АКТИВИРОВАТЬ SSH'.", "info")

    def _append_log(self, text: str, level: str = "info"):
        color = "#dcdfe4"
        if level == "success":
            color = "#98c379"
        elif level == "error":
            color = "#e06c75"
        elif level == "warn":
            color = "#e5c07b"
        
        self.log_area.append(f'<span style="color:{color};">{text}</span>')
        self.log_area.moveCursor(QTextCursor.MoveOperation.End)

    def _start_action(self, action: str):
        ip = self.ip_input.text().strip()
        try:
            port = int(self.port_input.text().strip())
        except ValueError:
            QMessageBox.critical(self, "Ошибка", "Некорректный порт!")
            return

        self._set_controls_enabled(False)
        self.progress_bar.setValue(0)

        self.worker = WorkerThread(action, ip, port)
        self.worker.log_signal.connect(self._append_log)
        self.worker.progress_signal.connect(self.progress_bar.setValue)
        self.worker.finished_signal.connect(self._on_action_finished)
        self.worker.start()

    def _on_action_finished(self, success: bool, msg: str):
        self._set_controls_enabled(True)
        if success:
            QMessageBox.information(self, "Результат", msg)
        else:
            QMessageBox.critical(self, "Ошибка", msg)

    def _set_controls_enabled(self, enabled: bool):
        self.btn_identify.setEnabled(enabled)
        self.btn_check_ssh.setEnabled(enabled)
        self.btn_activate.setEnabled(enabled)
        self.ip_input.setEnabled(enabled)
        self.port_input.setEnabled(enabled)


def main():
    app = QApplication(sys.argv)
    window = MainWindow()
    window.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
