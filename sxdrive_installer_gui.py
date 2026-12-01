"""
BMW EntryNav2 SSH + sxDrive (F / G Series) Installer - User-Friendly GUI (PyQt6)
================================================================================
Clean, consumer-friendly desktop interface for BMW owners:
- Step-by-step connection instructions
- Visual chassis cards (G-Series / F-Series)
- One-click "Install" flow (opens SSH if needed + installs sxDrive + restarts iDrive)
- Collapsible Advanced / Diagnostics panel (IP, port, password, manual actions, full log)
"""

import sys
from PyQt6.QtCore import Qt, QThread, pyqtSignal
from PyQt6.QtGui import QTextCursor
from PyQt6.QtWidgets import (
    QApplication,
    QButtonGroup,
    QFrame,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMainWindow,
    QMessageBox,
    QProgressBar,
    QPushButton,
    QTextEdit,
    QToolButton,
    QVBoxLayout,
    QWidget,
)

from sxdrive_installer_core import SERIES_SPECS, SxDriveInstaller, check_tcp_port


class InstallerWorker(QThread):
    log_signal = pyqtSignal(str, str)       # (message, level)
    status_signal = pyqtSignal(str)         # short user-friendly status line
    progress_signal = pyqtSignal(int)       # 0..100
    finished_signal = pyqtSignal(bool, str) # (success, summary)

    def __init__(self, action: str, host: str, enet_port: int, ssh_password: str, series: str):
        super().__init__()
        self.action = action
        self.host = host
        self.enet_port = enet_port
        self.ssh_password = ssh_password
        self.series = series

    def run(self):
        def on_progress(msg: str, pct: float):
            self.log_signal.emit(f"[{pct:.0f}%] {msg}", "info")
            self.status_signal.emit(msg)
            self.progress_signal.emit(max(0, min(100, int(pct))))

        installer = SxDriveInstaller(
            host=self.host,
            enet_port=self.enet_port,
            ssh_password=self.ssh_password,
            progress_cb=on_progress,
        )

        try:
            if self.action == "check_link":
                self.status_signal.emit(f"Проверка связи с {self.host}...")
                self.progress_signal.emit(40)
                enet_ok = check_tcp_port(self.host, self.enet_port, timeout=2.5)
                ssh_ok = check_tcp_port(self.host, 22, timeout=2.0)
                self.progress_signal.emit(100)
                if enet_ok or ssh_ok:
                    ssh_state = "открыт" if ssh_ok else "будет открыт автоматически"
                    msg = f"Автомобиль на связи ({self.host}).\nENET ({self.enet_port}): {'ОК' if enet_ok else 'недоступен'}\nSSH (22): {ssh_state}"
                    self.log_signal.emit(msg, "success")
                    self.finished_signal.emit(True, msg)
                else:
                    msg = (
                        f"Нет связи с {self.host}.\n"
                        "Проверьте ENET-кабель и включите режим диагностики (3 раза START без тормоза)."
                    )
                    self.log_signal.emit(msg, "error")
                    self.finished_signal.emit(False, msg)

            elif self.action == "identify":
                info = installer.identify()
                msg = (
                    f"VIN: {info.get('vin') or '—'}\n"
                    f"ПО: {info.get('firmware') or '—'}\n"
                    f"Серийный номер: {info.get('serial') or '—'}"
                )
                self.log_signal.emit(f"Успешно:\n{msg}", "success")
                self.finished_signal.emit(True, msg)

            elif self.action == "activate_ssh":
                ok = installer.activate_ssh()
                if ok:
                    msg = f"SSH успешно открыт! Порт 22 доступен на {self.host}."
                    self.log_signal.emit(msg, "success")
                    self.finished_signal.emit(True, msg)
                else:
                    msg = "Не удалось открыть порт 22. Проверьте кабель ENET и режим диагностики."
                    self.log_signal.emit(msg, "error")
                    self.finished_signal.emit(False, msg)

            elif self.action == "install_only":
                res = installer.install_sxdrive(self.series)
                self.log_signal.emit("Установка sxDrive завершена успешно!", "success")
                self.finished_signal.emit(True, res)

            elif self.action == "activate_and_install":
                res = installer.activate_and_install(self.series)
                self.log_signal.emit("Готово! SSH открыт и sxDrive установлен.", "success")
                self.finished_signal.emit(True, res)

            elif self.action == "status":
                res = installer.check_status()
                self.log_signal.emit(f"Статус:\n{res}", "success")
                self.finished_signal.emit(True, res)

            elif self.action == "uninstall":
                res = installer.uninstall_sxdrive()
                self.log_signal.emit(f"Удаление:\n{res}", "success")
                self.finished_signal.emit(True, res)

        except Exception as exc:
            err = str(exc)
            self.status_signal.emit("Произошла ошибка")
            self.log_signal.emit(f"Ошибка: {err}", "error")
            self.finished_signal.emit(False, err)


class ChassisCard(QPushButton):
    """Large clickable card for selecting G-Series or F-Series."""

    def __init__(self, title: str, subtitle: str, badge: str):
        super().__init__()
        self.setCheckable(True)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setMinimumHeight(88)
        self.setObjectName("chassisCard")

        layout = QVBoxLayout(self)
        layout.setContentsMargins(14, 10, 14, 10)
        layout.setSpacing(4)

        top = QHBoxLayout()
        lbl_title = QLabel(title)
        lbl_title.setStyleSheet("font-size: 15px; font-weight: bold; background: transparent;")
        lbl_badge = QLabel(badge)
        lbl_badge.setStyleSheet(
            "font-size: 11px; font-weight: bold; color: #93c5fd; "
            "background-color: rgba(59, 130, 246, 0.18); padding: 2px 8px; border-radius: 9px;"
        )
        top.addWidget(lbl_title)
        top.addStretch()
        top.addWidget(lbl_badge)
        layout.addLayout(top)

        lbl_sub = QLabel(subtitle)
        lbl_sub.setWordWrap(True)
        lbl_sub.setStyleSheet("font-size: 12px; color: #a1a1aa; font-weight: normal; background: transparent;")
        layout.addWidget(lbl_sub)


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("BMW sxDrive — Установка отключения полного привода")
        self.resize(680, 620)
        self.worker: InstallerWorker | None = None
        self._init_ui()

    def _init_ui(self):
        central = QWidget()
        self.setCentralWidget(central)
        root = QVBoxLayout(central)
        root.setContentsMargins(20, 18, 20, 16)
        root.setSpacing(12)

        self.setStyleSheet("""
            QMainWindow { background-color: #12141a; color: #f4f4f5; }
            QWidget { font-family: 'Segoe UI', Tahoma, sans-serif; font-size: 13px; color: #f4f4f5; }
            QFrame#cardBox {
                background-color: #1b1e27;
                border: 1px solid #2b303d;
                border-radius: 10px;
            }
            QPushButton#chassisCard {
                background-color: #1b1e27;
                border: 2px solid #2e3444;
                border-radius: 10px;
                text-align: left;
            }
            QPushButton#chassisCard:hover {
                border-color: #4b5563;
                background-color: #202430;
            }
            QPushButton#chassisCard:checked {
                border-color: #3b82f6;
                background-color: #1e293b;
            }
            QPushButton {
                background-color: #272b36;
                border: 1px solid #383e4d;
                border-radius: 7px;
                padding: 8px 12px;
                font-weight: 600;
            }
            QPushButton:hover { background-color: #323746; }
            QPushButton:pressed { background-color: #1f232c; }
            QPushButton:disabled { color: #71717a; background-color: #1d2028; }
            QPushButton#btnMain {
                background-color: #16a34a;
                color: #ffffff;
                border: none;
                border-radius: 9px;
                font-size: 15px;
                font-weight: bold;
                padding: 15px;
            }
            QPushButton#btnMain:hover { background-color: #15803d; }
            QPushButton#btnMain:disabled { background-color: #2e3832; color: #86efac; }
            QPushButton#btnDanger {
                background-color: #7f1d1d;
                border: 1px solid #991b1b;
            }
            QPushButton#btnDanger:hover { background-color: #991b1b; }
            QLineEdit {
                background-color: #12141a;
                border: 1px solid #343a49;
                border-radius: 6px;
                padding: 6px 8px;
                color: #ffffff;
            }
            QLineEdit:focus { border-color: #3b82f6; }
            QProgressBar {
                border: 1px solid #2b303d;
                border-radius: 6px;
                text-align: center;
                background-color: #181b23;
                height: 18px;
                font-size: 11px;
            }
            QProgressBar::chunk { background-color: #3b82f6; border-radius: 5px; }
            QTextEdit {
                background-color: #0e1015;
                border: 1px solid #262a36;
                border-radius: 8px;
                font-family: 'Consolas', monospace;
                font-size: 12px;
                color: #d4d4d8;
            }
            QToolButton#toggleBtn {
                background: transparent;
                border: none;
                color: #93c5fd;
                font-weight: 600;
                padding: 4px 0;
                text-align: left;
            }
            QToolButton#toggleBtn:hover { color: #bfdbfe; }
        """)

        # Header
        header_row = QHBoxLayout()
        title_col = QVBoxLayout()
        title_col.setSpacing(2)
        lbl_h1 = QLabel("BMW sxDrive Installer")
        lbl_h1.setStyleSheet("font-size: 20px; font-weight: bold; color: #ffffff;")
        lbl_sub = QLabel("Автоматическое открытие SSH и установка управления полным приводом (RWD / AWD)")
        lbl_sub.setStyleSheet("font-size: 12px; color: #9ca3af;")
        title_col.addWidget(lbl_h1)
        title_col.addWidget(lbl_sub)
        header_row.addLayout(title_col)
        header_row.addStretch()

        self.btn_check_link = QPushButton("Проверить связь")
        self.btn_check_link.clicked.connect(lambda: self._start_action("check_link"))
        header_row.addWidget(self.btn_check_link)
        root.addLayout(header_row)

        # Preparation steps card
        prep_card = QFrame()
        prep_card.setObjectName("cardBox")
        prep_layout = QVBoxLayout(prep_card)
        prep_layout.setContentsMargins(14, 10, 14, 10)
        prep_layout.setSpacing(4)
        prep_title = QLabel("Перед началом:")
        prep_title.setStyleSheet("font-weight: bold; color: #fbbf24;")
        prep_steps = QLabel(
            "1. Подключите ENET-кабель (OBD-II → сетевой порт ПК).\n"
            "2. Заглушите двигатель, поставьте селектор в P и нажмите кнопку START 3 раза без тормоза (режим диагностики)."
        )
        prep_steps.setWordWrap(True)
        prep_steps.setStyleSheet("color: #d1d5db; font-size: 12px;")
        prep_layout.addWidget(prep_title)
        prep_layout.addWidget(prep_steps)
        root.addWidget(prep_card)

        # Step 1: Chassis selection cards
        lbl_step1 = QLabel("Шаг 1. Выберите кузов автомобиля:")
        lbl_step1.setStyleSheet("font-weight: bold; font-size: 13px;")
        root.addWidget(lbl_step1)

        cards_row = QHBoxLayout()
        cards_row.setSpacing(10)
        self.card_g = ChassisCard(
            "G-кузов",
            "G20, G21, G30, G31, G01 X3, G02 X4, G05 X5 и др.",
            "SXDriveG",
        )
        self.card_f = ChassisCard(
            "F-кузов",
            "F15, F16, F20, F25, F30, F32 и др. (EntryNav2)",
            "SXDriveF",
        )
        self.card_g.setChecked(True)

        self.chassis_group = QButtonGroup(self)
        self.chassis_group.setExclusive(True)
        self.chassis_group.addButton(self.card_g)
        self.chassis_group.addButton(self.card_f)

        cards_row.addWidget(self.card_g)
        cards_row.addWidget(self.card_f)
        root.addLayout(cards_row)

        # Step 2: Main Install CTA
        self.btn_main = QPushButton("ОТКРЫТЬ SSH И УСТАНОВИТЬ sxDrive")
        self.btn_main.setObjectName("btnMain")
        self.btn_main.setCursor(Qt.CursorShape.PointingHandCursor)
        self.btn_main.clicked.connect(lambda: self._start_action("activate_and_install"))
        root.addWidget(self.btn_main)

        # Status & progress
        self.status_label = QLabel("Готово к работе. Выберите кузов и нажмите кнопку установки.")
        self.status_label.setStyleSheet("color: #9ca3af; font-size: 12px;")
        root.addWidget(self.status_label)

        self.progress_bar = QProgressBar()
        self.progress_bar.setValue(0)
        root.addWidget(self.progress_bar)

        # Collapsible Advanced / Diagnostics panel
        self.btn_toggle_adv = QToolButton()
        self.btn_toggle_adv.setObjectName("toggleBtn")
        self.btn_toggle_adv.setText("▶ Расширенные настройки и диагностика")
        self.btn_toggle_adv.setCheckable(True)
        self.btn_toggle_adv.setChecked(False)
        self.btn_toggle_adv.toggled.connect(self._toggle_advanced)
        root.addWidget(self.btn_toggle_adv)

        self.adv_panel = QFrame()
        self.adv_panel.setObjectName("cardBox")
        adv_layout = QVBoxLayout(self.adv_panel)
        adv_layout.setContentsMargins(12, 10, 12, 10)
        adv_layout.setSpacing(8)

        conn_row = QHBoxLayout()
        conn_row.addWidget(QLabel("IP ГУ:"))
        self.ip_input = QLineEdit("169.254.1.0")
        self.ip_input.setFixedWidth(120)
        conn_row.addWidget(self.ip_input)

        conn_row.addWidget(QLabel("ENET:"))
        self.port_input = QLineEdit("6801")
        self.port_input.setFixedWidth(55)
        conn_row.addWidget(self.port_input)

        conn_row.addWidget(QLabel("Пароль SSH:"))
        self.ssh_pass_input = QLineEdit("Entry0?Evo!1")
        self.ssh_pass_input.setFixedWidth(110)
        conn_row.addWidget(self.ssh_pass_input)

        btn_auto = QPushButton("Авто")
        btn_auto.clicked.connect(lambda: self.ip_input.setText("169.254.1.0"))
        conn_row.addWidget(btn_auto)

        btn_bench = QPushButton("Стенд")
        btn_bench.clicked.connect(lambda: self.ip_input.setText("192.168.16.101"))
        conn_row.addWidget(btn_bench)
        adv_layout.addLayout(conn_row)

        actions_row = QHBoxLayout()
        self.btn_identify = QPushButton("Паспорт (VIN)")
        self.btn_identify.clicked.connect(lambda: self._start_action("identify"))
        actions_row.addWidget(self.btn_identify)

        self.btn_ssh_only = QPushButton("Только SSH")
        self.btn_ssh_only.clicked.connect(lambda: self._start_action("activate_ssh"))
        actions_row.addWidget(self.btn_ssh_only)

        self.btn_install_only = QPushButton("Только sxDrive")
        self.btn_install_only.clicked.connect(lambda: self._start_action("install_only"))
        actions_row.addWidget(self.btn_install_only)

        self.btn_status = QPushButton("Статус")
        self.btn_status.clicked.connect(lambda: self._start_action("status"))
        actions_row.addWidget(self.btn_status)

        self.btn_uninstall = QPushButton("Удалить")
        self.btn_uninstall.setObjectName("btnDanger")
        self.btn_uninstall.clicked.connect(self._confirm_uninstall)
        actions_row.addWidget(self.btn_uninstall)
        adv_layout.addLayout(actions_row)

        self.adv_panel.setVisible(False)
        root.addWidget(self.adv_panel)

        # Log area
        self.log_area = QTextEdit()
        self.log_area.setReadOnly(True)
        self.log_area.setMinimumHeight(130)
        root.addWidget(self.log_area)

        self._append_log("Приложение готово. Выберите кузов (G или F) и нажмите «ОТКРЫТЬ SSH И УСТАНОВИТЬ sxDrive».", "info")

    def _toggle_advanced(self, checked: bool):
        self.adv_panel.setVisible(checked)
        self.btn_toggle_adv.setText(
            "▼ Расширенные настройки и диагностика" if checked else "▶ Расширенные настройки и диагностика"
        )

    def _selected_series(self) -> str:
        return "F" if self.card_f.isChecked() else "G"

    def _append_log(self, text: str, level: str = "info"):
        colors = {
            "info": "#d4d4d8",
            "success": "#4ade80",
            "error": "#f87171",
            "warn": "#fbbf24",
        }
        color = colors.get(level, "#d4d4d8")
        escaped = text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("\n", "<br>")
        self.log_area.append(f'<span style="color:{color};">{escaped}</span>')
        self.log_area.moveCursor(QTextCursor.MoveOperation.End)

    def _confirm_uninstall(self):
        reply = QMessageBox.question(
            self,
            "Подтверждение удаления",
            "Удалить sxDrive с головного устройства и перезапустить iDrive?",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
        )
        if reply == QMessageBox.StandardButton.Yes:
            self._start_action("uninstall")

    def _start_action(self, action: str):
        host = self.ip_input.text().strip()
        if not host:
            QMessageBox.critical(self, "Ошибка", "Укажите IP-адрес ГУ!")
            return
        try:
            port = int(self.port_input.text().strip())
        except ValueError:
            QMessageBox.critical(self, "Ошибка", "Некорректный порт ENET!")
            return

        ssh_password = self.ssh_pass_input.text()
        series = self._selected_series()

        self._set_controls_enabled(False)
        self.progress_bar.setValue(0)
        self.status_label.setText("Выполнение операции...")

        self.worker = InstallerWorker(action, host, port, ssh_password, series)
        self.worker.log_signal.connect(self._append_log)
        self.worker.status_signal.connect(self.status_label.setText)
        self.worker.progress_signal.connect(self.progress_bar.setValue)
        self.worker.finished_signal.connect(self._on_finished)
        self.worker.start()

    def _on_finished(self, success: bool, msg: str):
        self._set_controls_enabled(True)
        if success:
            self.status_label.setText("Операция успешно завершена.")
            QMessageBox.information(self, "Готово", msg)
        else:
            self.status_label.setText("Ошибка выполнения. Подробности в журнале.")
            QMessageBox.critical(self, "Ошибка", msg)

    def _set_controls_enabled(self, enabled: bool):
        for w in (
            self.btn_main,
            self.btn_check_link,
            self.btn_identify,
            self.btn_ssh_only,
            self.btn_install_only,
            self.btn_status,
            self.btn_uninstall,
            self.ip_input,
            self.port_input,
            self.ssh_pass_input,
            self.card_g,
            self.card_f,
        ):
            w.setEnabled(enabled)


def main():
    app = QApplication(sys.argv)
    window = MainWindow()
    window.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
