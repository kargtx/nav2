"""
ID6 Apps Installer for BMW EntryNav2 (Fault Codes & BoostDeck)
================================================================
Standalone Windows installer (.exe) that unlocks SSH over ENET (if needed),
verifies EntryNav2 compatibility over SSH, and atomically installs/uninstalls
native ARMhf RHMI plugins (FaultCodes & BoostDeck) + UDS daemon.
"""

import os
import sys
import socket
import tarfile
from pathlib import Path

import paramiko
from PyQt6.QtCore import Qt, QThread, pyqtSignal
from PyQt6.QtGui import QTextCursor
from PyQt6.QtWidgets import (
    QApplication,
    QCheckBox,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMainWindow,
    QMessageBox,
    QProgressBar,
    QPushButton,
    QTextEdit,
    QVBoxLayout,
    QWidget,
)

# Ensure repo root is on sys.path for bmw_ssh_tool
REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from bmw_ssh_tool.session import ActivationSession  # noqa: E402


def get_bundle_path() -> Path:
    """Returns path to embedded id6_entrynav_bundle.tar (PyInstaller or dev)."""
    if getattr(sys, "frozen", False) and hasattr(sys, "_MEIPASS"):
        p = Path(sys._MEIPASS) / "id6_entrynav_bundle.tar"
        if p.exists():
            return p
    return Path(__file__).resolve().parent / "dist" / "id6_entrynav_bundle.tar"


def probe_tcp(ip: str, port: int, timeout: float = 0.8) -> bool:
    try:
        with socket.create_connection((ip, port), timeout=timeout):
            return True
    except OSError:
        return False


def open_ssh_client(host: str, password: str, port: int = 22, timeout: float = 8.0) -> paramiko.SSHClient:
    """Connects to EntryNav2 OpenSSH 6.2 (supports legacy ssh-rsa host keys)."""
    client = paramiko.SSHClient()
    client.set_missing_host_key_policy(paramiko.AutoAddPolicy())
    client.connect(
        hostname=host,
        port=port,
        username="root",
        password=password,
        timeout=timeout,
        allow_agent=False,
        look_for_keys=False,
    )
    return client


def exec_ssh(client: paramiko.SSHClient, cmd: str, timeout: int = 30) -> tuple[int, str, str]:
    _, stdout, stderr = client.exec_command(cmd, timeout=timeout)
    exit_code = stdout.channel.recv_exit_status()
    out = stdout.read().decode("utf-8", errors="replace").strip()
    err = stderr.read().decode("utf-8", errors="replace").strip()
    return exit_code, out, err


class WorkerThread(QThread):
    log_signal = pyqtSignal(str, str)
    progress_signal = pyqtSignal(int)
    discovered_ip_signal = pyqtSignal(str)
    finished_signal = pyqtSignal(bool, str)

    def __init__(self, action: str, ip: str, password: str, targets: list[str]):
        super().__init__()
        self.action = action
        self.ip = ip.strip()
        self.password = password
        self.targets = targets

    def log(self, msg: str, level: str = "info"):
        self.log_signal.emit(msg, level)

    def run(self):
        try:
            if self.action == "discover":
                self._do_discover()
            elif self.action == "enable_ssh":
                self._do_enable_ssh()
            elif self.action == "check":
                self._do_check()
            elif self.action == "install":
                self._do_install()
            elif self.action == "uninstall":
                self._do_uninstall()
            elif self.action == "restart_hmi":
                self._do_restart_hmi()
        except Exception as exc:
            self.log(f"Ошибка: {exc}", "error")
            self.finished_signal.emit(False, str(exc))

    def _do_discover(self):
        self.progress_signal.emit(10)
        candidates = []
        if self.ip:
            candidates.append(self.ip)
        for c in ("169.254.1.0", "169.254.14.102", "169.254.199.99", "192.168.16.101"):
            if c not in candidates:
                candidates.append(c)

        found_ip = None
        for idx, cand in enumerate(candidates):
            self.log(f"Проверка {cand} (порты 6801 / 22)...")
            p6801 = probe_tcp(cand, 6801, 0.9)
            p22 = probe_tcp(cand, 22, 0.9)
            if p6801 or p22:
                found_ip = cand
                self.log(
                    f"Найдено ГУ: {cand} | DoIP 6801: {'ОТКРЫТ' if p6801 else 'закрыт'} | SSH 22: {'ОТКРЫТ' if p22 else 'закрыт'}",
                    "success",
                )
                break
            self.progress_signal.emit(20 + int((idx + 1) / len(candidates) * 70))

        self.progress_signal.emit(100)
        if found_ip:
            self.discovered_ip_signal.emit(found_ip)
            self.finished_signal.emit(True, f"Магнитола найдена по адресу {found_ip}")
        else:
            self.finished_signal.emit(
                False,
                "Магнитола не найдена. Проверьте ENET-кабель, зажигание и режим APIPA (169.254.x.x).",
            )

    def _do_enable_ssh(self):
        if probe_tcp(self.ip, 22, 1.5):
            self.progress_signal.emit(100)
            self.log(f"Порт 22 (SSH) уже открыт на {self.ip}!", "success")
            self.finished_signal.emit(True, "SSH уже активен.")
            return

        self.log(f"Активация SSH через порт 6801 на {self.ip}...")

        def cb(msg: str, pct: float):
            self.log(f"[{pct:.0f}%] {msg}")
            self.progress_signal.emit(int(pct))

        session = ActivationSession(
            host=self.ip,
            port=6801,
            key_blob=None,
            timeout=6.0,
            reboot_timeout=55.0,
            progress_cb=cb,
        )
        ok = session.activate_ssh()
        if ok or probe_tcp(self.ip, 22, 2.0):
            self.progress_signal.emit(100)
            self.finished_signal.emit(True, "SSH успешно открыт на порту 22!")
        else:
            self.finished_signal.emit(
                False,
                "Команды отправлены, но порт 22 не ответил. На некоторых прошивках EntryNav2 нужен FeatureInstaller / кодирование ETHERNET_SSH.",
            )

    def _do_check(self):
        self.progress_signal.emit(15)
        self.log(f"Подключение по SSH к root@{self.ip}...")
        client = open_ssh_client(self.ip, self.password)
        try:
            self.progress_signal.emit(45)
            _, arch, _ = exec_ssh(client, "uname -a")
            _, plugins_ok, _ = exec_ssh(client, "[ -d /opt/hmi/data/ro/Plugins ] && echo YES || echo NO")
            _, free_kb, _ = exec_ssh(client, "df -k / | awk 'NR>1 {print $4}'")
            _, hmi_proc, _ = exec_ssh(client, "ps | grep -iE 'HmiMain|hmi' | grep -v grep | head -n 3")
            _, fc_inst, _ = exec_ssh(client, "[ -f /opt/hmi/data/ro/Plugins/FaultCodes/FaultCodes.manifest ] && echo YES || echo NO")
            _, bd_inst, _ = exec_ssh(client, "[ -f /opt/hmi/data/ro/Plugins/BoostDeck/BoostDeck.manifest ] && echo YES || echo NO")

            self.log(f"Система: {arch}")
            self.log(f"Папка плагинов /opt/hmi/data/ro/Plugins: {plugins_ok}")
            self.log(f"Свободно на /: {free_kb} KB")
            self.log(f"Установлен FaultCodes: {fc_inst} | Установлен BoostDeck: {bd_inst}")
            if hmi_proc:
                self.log(f"Процесс HMI: {hmi_proc}")

            self.progress_signal.emit(100)
            is_arm = "arm" in arch.lower()
            if is_arm and plugins_ok == "YES":
                self.finished_signal.emit(True, "Совместимость подтверждена: BMW EntryNav2 (ARMhf / Linux)!")
            else:
                self.finished_signal.emit(
                    False,
                    f"Внимание: система ({arch}) или каталог плагинов ({plugins_ok}) отличается от стандартной EntryNav2.",
                )
        finally:
            client.close()

    def _do_install(self):
        if not self.targets:
            self.finished_signal.emit(False, "Выберите хотя бы одну программу (Fault Codes или BoostDeck).")
            return

        bundle_path = get_bundle_path()
        if not bundle_path.exists():
            self.finished_signal.emit(False, f"Не найден архив с бинарниками: {bundle_path}")
            return

        self.progress_signal.emit(10)
        self.log(f"Подключение по SSH к root@{self.ip}...")
        client = open_ssh_client(self.ip, self.password)
        try:
            self.progress_signal.emit(25)
            self.log(f"Загрузка {bundle_path.name} ({bundle_path.stat().st_size // 1024} KB) на магнитолу...")
            sftp = client.open_sftp()
            remote_tar = "/tmp/id6_entrynav_bundle.tar"
            sftp.put(str(bundle_path), remote_tar)
            sftp.close()

            self.progress_signal.emit(55)
            self.log("Распаковка и проверка MD5 на магнитоле...")
            stage = "/tmp/id6_stage"
            targets_arg = " ".join(self.targets)
            cmd = (
                f"rm -rf {stage} && mkdir -p {stage} && "
                f"tar -xf {remote_tar} -C {stage} && "
                f"cd {stage} && sh setup.sh install {targets_arg}"
            )
            rc, out, err = exec_ssh(client, cmd, timeout=45)
            for line in out.splitlines():
                self.log(line, "success" if "ok" in line else "info")
            if err:
                for line in err.splitlines():
                    self.log(line, "warn")

            # Cleanup temp files
            exec_ssh(client, f"rm -rf {stage} {remote_tar}")
            self.progress_signal.emit(100)

            if rc == 0:
                self.finished_signal.emit(
                    True,
                    "Установка успешно завершена! Нажмите 'Перезагрузить iDrive' (или удерживайте кнопку громкости 25 сек), затем откройте 'Моё авто'.",
                )
            else:
                self.finished_signal.emit(False, f"Ошибка установки (код {rc}). Подробности в логе.")
        finally:
            client.close()

    def _do_uninstall(self):
        self.progress_signal.emit(15)
        self.log(f"Подключение по SSH к root@{self.ip}...")
        client = open_ssh_client(self.ip, self.password)
        try:
            target = "all"
            if len(self.targets) == 1:
                target = self.targets[0]

            self.progress_signal.emit(50)
            self.log(f"Удаление ({target}) с магнитолы...")
            cmd = (
                f"if [ -f /opt/entrynav_apps/setup.sh ]; then "
                f"sh /opt/entrynav_apps/setup.sh uninstall {target}; "
                f"else echo 'setup.sh not found, nothing to uninstall'; fi"
            )
            rc, out, err = exec_ssh(client, cmd, timeout=30)
            for line in out.splitlines():
                self.log(line, "success" if "ok" in line else "info")
            if err:
                self.log(err, "warn")
            self.progress_signal.emit(100)
            if rc == 0:
                self.finished_signal.emit(True, "Удаление завершено. Перезагрузите iDrive.")
            else:
                self.finished_signal.emit(False, f"Ошибка удаления (код {rc}).")
        finally:
            client.close()

    def _do_restart_hmi(self):
        self.progress_signal.emit(30)
        self.log(f"Перезапуск iDrive HMI на {self.ip}...")
        client = open_ssh_client(self.ip, self.password)
        try:
            exec_ssh(client, "sync; killall -9 HmiMain3D 2>/dev/null || killall -9 hmi 2>/dev/null || reboot")
            self.progress_signal.emit(100)
            self.log("Команда перезапуска iDrive отправлена!", "success")
            self.finished_signal.emit(True, "iDrive перезапускается (займет ~20-30 секунд).")
        finally:
            client.close()


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("ID6 Apps Installer — BMW EntryNav2 (Fault Codes & BoostDeck)")
        self.resize(740, 640)
        self.worker: WorkerThread | None = None
        self._init_ui()

    def _init_ui(self):
        central = QWidget()
        self.setCentralWidget(central)
        layout = QVBoxLayout(central)
        layout.setSpacing(10)

        self.setStyleSheet("""
            QMainWindow { background-color: #181a20; color: #eceff4; }
            QWidget { font-family: 'Segoe UI', Tahoma, sans-serif; font-size: 13px; color: #eceff4; }
            QGroupBox { border: 1px solid #353945; border-radius: 6px; margin-top: 10px; font-weight: bold; padding: 10px; background-color: #20232b; }
            QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 6px; color: #61afef; }
            QLineEdit { background-color: #13151a; border: 1px solid #424756; border-radius: 4px; padding: 6px; color: #ffffff; }
            QLineEdit:focus { border: 1px solid #61afef; }
            QPushButton { background-color: #343946; border: 1px solid #484f60; border-radius: 5px; padding: 8px 14px; font-weight: bold; }
            QPushButton:hover { background-color: #434959; }
            QPushButton:disabled { background-color: #272a33; color: #6e7681; }
            QPushButton#btnInstall { background-color: #2da44e; color: #ffffff; border: none; font-size: 14px; padding: 11px; }
            QPushButton#btnInstall:hover { background-color: #2c974b; }
            QPushButton#btnInstall:disabled { background-color: #2e3b33; color: #7d8590; }
            QPushButton#btnUninstall { background-color: #b62324; color: #ffffff; border: none; }
            QPushButton#btnUninstall:hover { background-color: #9e1c1d; }
            QTextEdit { background-color: #111317; border: 1px solid #303440; border-radius: 5px; font-family: 'Consolas', monospace; font-size: 12px; color: #d8dee9; }
            QProgressBar { border: 1px solid #353945; border-radius: 4px; text-align: center; background-color: #13151a; height: 18px; }
            QProgressBar::chunk { background-color: #61afef; border-radius: 3px; }
        """)

        # 1. Connection Settings
        conn_box = QGroupBox("1. Подключение к магнитоле EntryNav2 (ENET)")
        conn_row = QHBoxLayout(conn_box)
        conn_row.addWidget(QLabel("IP ГУ:"))
        self.ip_edit = QLineEdit("169.254.1.0")
        self.ip_edit.setFixedWidth(125)
        conn_row.addWidget(self.ip_edit)

        conn_row.addWidget(QLabel("SSH Пароль:"))
        self.pass_edit = QLineEdit("Entry0?Evo!1")
        self.pass_edit.setFixedWidth(130)
        conn_row.addWidget(self.pass_edit)

        self.btn_discover = QPushButton("Автопоиск")
        self.btn_discover.clicked.connect(lambda: self._run_task("discover"))
        conn_row.addWidget(self.btn_discover)

        self.btn_ssh = QPushButton("Открыть SSH (6801)")
        self.btn_ssh.clicked.connect(lambda: self._run_task("enable_ssh"))
        conn_row.addWidget(self.btn_ssh)
        layout.addWidget(conn_box)

        # 2. App Selection
        apps_box = QGroupBox("2. Приложения для BMW EntryNav2 (ARMhf / ID6-lite)")
        apps_layout = QVBoxLayout(apps_box)
        self.chk_fault = QCheckBox("Fault Codes — чтение и сброс ошибок DME (0x12) и АКПП EGS (0x18) с экрана iDrive")
        self.chk_fault.setChecked(True)
        self.chk_boost = QCheckBox("BoostDeck — буст (bar/psi + пик), обороты, температура масла/ОЖ/впуска, нагрузка, АКБ")
        self.chk_boost.setChecked(True)
        apps_layout.addWidget(self.chk_fault)
        apps_layout.addWidget(self.chk_boost)
        layout.addWidget(apps_box)

        # 3. Actions
        act_box = QGroupBox("3. Проверка и установка")
        act_layout = QHBoxLayout(act_box)

        self.btn_check = QPushButton("Проверить совместимость")
        self.btn_check.clicked.connect(lambda: self._run_task("check"))
        act_layout.addWidget(self.btn_check)

        self.btn_install = QPushButton("Установить выбранные")
        self.btn_install.setObjectName("btnInstall")
        self.btn_install.clicked.connect(lambda: self._run_task("install"))
        act_layout.addWidget(self.btn_install)

        self.btn_uninstall = QPushButton("Удалить")
        self.btn_uninstall.setObjectName("btnUninstall")
        self.btn_uninstall.clicked.connect(lambda: self._run_task("uninstall"))
        act_layout.addWidget(self.btn_uninstall)

        self.btn_restart = QPushButton("Перезагрузить iDrive")
        self.btn_restart.clicked.connect(lambda: self._run_task("restart_hmi"))
        act_layout.addWidget(self.btn_restart)
        layout.addWidget(act_box)

        # 4. Progress & Log
        self.progress = QProgressBar()
        self.progress.setValue(0)
        layout.addWidget(self.progress)

        self.log_view = QTextEdit()
        self.log_view.setReadOnly(True)
        layout.addWidget(self.log_view, stretch=1)

        bundle = get_bundle_path()
        self._append_log(
            f"Готов к работе. Архив ARMhf: {bundle.name} ({'найден' if bundle.exists() else 'НЕ НАЙДЕН!'})",
            "info" if bundle.exists() else "error",
        )

    def _append_log(self, msg: str, level: str = "info"):
        colors = {
            "info": "#d8dee9",
            "success": "#a3be8c",
            "warn": "#ebcb8b",
            "error": "#bf616a",
        }
        color = colors.get(level, "#d8dee9")
        self.log_view.append(f'<span style="color:{color};">{msg}</span>')
        self.log_view.moveCursor(QTextCursor.MoveOperation.End)

    def _set_busy(self, busy: bool):
        for btn in (
            self.btn_discover,
            self.btn_ssh,
            self.btn_check,
            self.btn_install,
            self.btn_uninstall,
            self.btn_restart,
        ):
            btn.setEnabled(not busy)

    def _selected_targets(self) -> list[str]:
        targets = []
        if self.chk_fault.isChecked():
            targets.append("faultcodes")
        if self.chk_boost.isChecked():
            targets.append("boostdeck")
        return targets

    def _run_task(self, action: str):
        if self.worker and self.worker.isRunning():
            return
        self._set_busy(True)
        self.progress.setValue(0)
        self.worker = WorkerThread(
            action=action,
            ip=self.ip_edit.text(),
            password=self.pass_edit.text(),
            targets=self._selected_targets(),
        )
        self.worker.log_signal.connect(self._append_log)
        self.worker.progress_signal.connect(self.progress.setValue)
        self.worker.discovered_ip_signal.connect(self.ip_edit.setText)
        self.worker.finished_signal.connect(self._on_finished)
        self.worker.start()

    def _on_finished(self, ok: bool, msg: str):
        self._set_busy(False)
        self._append_log(msg, "success" if ok else "error")
        if ok and self.worker and self.worker.action in ("install", "uninstall"):
            QMessageBox.information(self, "Готово", msg)
        elif not ok:
            QMessageBox.warning(self, "Внимание", msg)


def main():
    app = QApplication(sys.argv)
    win = MainWindow()
    win.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
