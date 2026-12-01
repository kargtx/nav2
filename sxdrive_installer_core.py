"""
BMW EntryNav2 SSH + sxDrive (F/G-Series) Installer Core
=======================================================
Combines ENET UDS SSH activation (bmw_ssh_tool) with automated SSH/SFTP/SCP
deployment of sxdrive-f-entrynav-0.1.0-armhf.tar or sxdrive-g-entrynav-0.1.0-armhf.tar.
"""

from __future__ import annotations

import os
import shlex
import socket
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

import paramiko

from bmw_ssh_tool.session import ActivationSession


ProgressCallback = Callable[[str, float], None]


@dataclass(frozen=True)
class SeriesSpec:
    code: str
    title: str
    tar_name: str
    folder_name: str
    plugin_name: str


SERIES_SPECS: dict[str, SeriesSpec] = {
    "G": SeriesSpec(
        code="G",
        title="G-кузов (G20, G30, G01, G05 и др.)",
        tar_name="sxdrive-g-entrynav-0.1.0-armhf.tar",
        folder_name="sxdrive-g-entrynav-0.1.0",
        plugin_name="SXDriveG",
    ),
    "F": SeriesSpec(
        code="F",
        title="F-кузов (F15, F20, F25, F30, F32 и др.)",
        tar_name="sxdrive-f-entrynav-0.1.0-armhf.tar",
        folder_name="sxdrive-f-entrynav-0.1.0",
        plugin_name="SXDriveF",
    ),
}


def get_resource_base_dir() -> Path:
    """Returns base directory for bundled PyInstaller resources or repo root."""
    if getattr(sys, "frozen", False) and hasattr(sys, "_MEIPASS"):
        return Path(sys._MEIPASS)  # type: ignore[attr-defined]
    return Path(__file__).resolve().parent


def resolve_tar_path(series: str) -> Path:
    """Finds the sxDrive release tar archive for the given series ('F' or 'G')."""
    spec = SERIES_SPECS[series.upper()]
    base = get_resource_base_dir()
    candidates = [
        base / "xdrive_assets" / spec.tar_name,
        base / "xdrive_entrynav" / "dist" / spec.tar_name,
        base / spec.tar_name,
    ]
    for path in candidates:
        if path.is_file():
            return path
    raise FileNotFoundError(
        f"Не найден архив {spec.tar_name}. Проверенные пути: "
        + ", ".join(str(p) for p in candidates)
    )


def check_tcp_port(host: str, port: int, timeout: float = 2.5) -> bool:
    """Checks whether a TCP port is accepting connections."""
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except (OSError, TimeoutError):
        return False


class HeadUnitSshClient:
    """
    SSH/file-transfer client for BMW EntryNav2 (OpenSSH 6.2).
    Uses Paramiko first; if the target only offers legacy ssh-rsa / KEX
    algorithms removed in Paramiko 5+, falls back to Windows OpenSSH (ssh.exe / scp.exe)
    with `-o HostKeyAlgorithms=+ssh-rsa` and SSH_ASKPASS.
    """

    def __init__(self, host: str, password: str = "Entry0?Evo!1", port: int = 22, timeout: float = 10.0):
        self.host = host
        self.password = password
        self.port = port
        self.timeout = timeout
        self._client: paramiko.SSHClient | None = None
        self._use_openssh_cli = False
        self._askpass_path: Path | None = None

    def __enter__(self) -> HeadUnitSshClient:
        self.connect()
        return self

    def __exit__(self, exc_type, exc_val, exc_tb) -> None:
        self.close()

    def connect(self) -> None:
        client = paramiko.SSHClient()
        client.set_missing_host_key_policy(paramiko.AutoAddPolicy())
        try:
            client.connect(
                hostname=self.host,
                port=self.port,
                username="root",
                password=self.password,
                timeout=self.timeout,
                look_for_keys=False,
                allow_agent=False,
            )
            self._client = client
            self._use_openssh_cli = False
            return
        except paramiko.AuthenticationException:
            client.close()
            raise
        except (paramiko.SSHException, OSError) as paramiko_err:
            client.close()
            # Fallback to system OpenSSH (supports legacy ssh-rsa on OpenSSH 6.2)
            if self._can_use_windows_openssh():
                self._prepare_askpass()
                self._verify_openssh_cli(paramiko_err)
                self._use_openssh_cli = True
                return
            raise paramiko_err

    @staticmethod
    def _can_use_windows_openssh() -> bool:
        for exe in ("ssh.exe", "scp.exe"):
            sys_path = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32" / "OpenSSH" / exe
            if sys_path.is_file():
                continue
            return False
        return True

    def _openssh_exe(self, name: str) -> str:
        return str(Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32" / "OpenSSH" / name)

    def _prepare_askpass(self) -> None:
        fd, raw_path = tempfile.mkstemp(prefix="bmw_askpass_", suffix=".cmd")
        os.close(fd)
        path = Path(raw_path)
        # Escape cmd special chars in password just in case, write echo script
        safe_pw = self.password.replace("^", "^^").replace("&", "^&").replace("|", "^|").replace("<", "^<").replace(">", "^>")
        path.write_text(f"@echo off\r\necho {safe_pw}\r\n", encoding="utf-8")
        self._askpass_path = path

    def _openssh_env(self) -> dict[str, str]:
        env = os.environ.copy()
        if self._askpass_path:
            env["SSH_ASKPASS"] = str(self._askpass_path)
            env["SSH_ASKPASS_REQUIRE"] = "force"
            env["DISPLAY"] = "1"
        return env

    def _common_ssh_opts(self) -> list[str]:
        return [
            "-o", "StrictHostKeyChecking=no",
            "-o", "UserKnownHostsFile=NUL",
            "-o", "HostKeyAlgorithms=+ssh-rsa",
            "-o", "PubkeyAcceptedAlgorithms=+ssh-rsa",
            "-o", f"ConnectTimeout={int(self.timeout)}",
            "-o", "NumberOfPasswordPrompts=1",
        ]

    def _verify_openssh_cli(self, original_err: Exception) -> None:
        cmd = [
            self._openssh_exe("ssh.exe"),
            *self._common_ssh_opts(),
            "-p", str(self.port),
            f"root@{self.host}",
            "echo ok",
        ]
        res = subprocess.run(
            cmd,
            env=self._openssh_env(),
            capture_output=True,
            text=True,
            timeout=self.timeout + 5,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        if res.returncode != 0:
            err_msg = (res.stderr or res.stdout or str(original_err)).strip()
            raise RuntimeError(f"SSH подключение не удалось: {err_msg}")

    def upload_file(self, local_path: Path, remote_path: str) -> None:
        if not self._use_openssh_cli:
            assert self._client is not None
            sftp = self._client.open_sftp()
            try:
                sftp.put(str(local_path), remote_path)
            finally:
                sftp.close()
            return

        cmd = [
            self._openssh_exe("scp.exe"),
            "-O",
            *self._common_ssh_opts(),
            "-P", str(self.port),
            str(local_path),
            f"root@{self.host}:{remote_path}",
        ]
        res = subprocess.run(
            cmd,
            env=self._openssh_env(),
            capture_output=True,
            text=True,
            timeout=120,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        if res.returncode != 0:
            raise RuntimeError(f"Ошибка передачи файла (scp -O): {(res.stderr or res.stdout).strip()}")

    def run_command(self, command: str, on_line: Callable[[str], None] | None = None) -> tuple[int, str]:
        if not self._use_openssh_cli:
            assert self._client is not None
            stdin, stdout, stderr = self._client.exec_command(command, timeout=60)
            stdin.close()
            lines: list[str] = []
            for raw in stdout:
                line = raw.rstrip("\r\n")
                lines.append(line)
                if on_line:
                    on_line(line)
            for raw in stderr:
                line = raw.rstrip("\r\n")
                if line:
                    lines.append(line)
                    if on_line:
                        on_line(line)
            exit_code = stdout.channel.recv_exit_status()
            return exit_code, "\n".join(lines)

        cmd = [
            self._openssh_exe("ssh.exe"),
            *self._common_ssh_opts(),
            "-p", str(self.port),
            f"root@{self.host}",
            command,
        ]
        res = subprocess.run(
            cmd,
            env=self._openssh_env(),
            capture_output=True,
            text=True,
            timeout=90,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        output = ((res.stdout or "") + "\n" + (res.stderr or "")).strip()
        if on_line and output:
            for line in output.splitlines():
                on_line(line)
        return res.returncode, output

    def close(self) -> None:
        if self._client is not None:
            try:
                self._client.close()
            except Exception:
                pass
            self._client = None
        if self._askpass_path is not None:
            try:
                self._askpass_path.unlink(missing_ok=True)
            except Exception:
                pass
            self._askpass_path = None


class SxDriveInstaller:
    """Orchestrates SSH activation + sxDrive F/G installation on EntryNav2."""

    def __init__(
        self,
        host: str,
        enet_port: int = 6801,
        ssh_password: str = "Entry0?Evo!1",
        progress_cb: ProgressCallback | None = None,
    ):
        self.host = host
        self.enet_port = enet_port
        self.ssh_password = ssh_password
        self.progress_cb = progress_cb or (lambda msg, pct: None)

    def _log(self, msg: str, pct: float) -> None:
        self.progress_cb(msg, pct)

    def identify(self) -> dict:
        self._log(f"Подключение к {self.host}:{self.enet_port} для идентификации...", 5.0)
        session = ActivationSession(
            host=self.host,
            port=self.enet_port,
            key_blob=None,
            timeout=6.0,
            reboot_timeout=55.0,
            progress_cb=lambda m, p: self._log(m, p),
        )
        info = session.run_identification()
        self._log("Идентификация завершена.", 100.0)
        return info

    def activate_ssh(self) -> bool:
        self._log(f"Проверка порта 22 (SSH) на {self.host}...", 5.0)
        if check_tcp_port(self.host, 22, timeout=2.0):
            self._log(f"Порт 22 (SSH) уже открыт на {self.host}!", 100.0)
            return True

        self._log(f"Запуск активации SSH через ENET {self.host}:{self.enet_port}...", 10.0)
        session = ActivationSession(
            host=self.host,
            port=self.enet_port,
            key_blob=None,
            timeout=6.0,
            reboot_timeout=55.0,
            progress_cb=lambda m, p: self._log(m, 10.0 + p * 0.75),
        )
        ok = session.activate_ssh()
        if not ok:
            return False

        self._log("Ожидание запуска sshd на порту 22...", 90.0)
        for _ in range(10):
            if check_tcp_port(self.host, 22, timeout=1.5):
                self._log("Порт 22 (SSH) ОТКРЫТ и готов к работе!", 100.0)
                return True
            time.sleep(1.0)
        return check_tcp_port(self.host, 22, timeout=2.0)

    def install_sxdrive(self, series: str) -> str:
        spec = SERIES_SPECS[series.upper()]
        tar_path = resolve_tar_path(spec.code)

        self._log(f"1. Проверка SSH (порт 22) на {self.host}...", 5.0)
        if not check_tcp_port(self.host, 22, timeout=2.5):
            raise RuntimeError(
                f"Порт 22 закрыт на {self.host}. Сначала откройте SSH или используйте режим 'Активировать SSH и установить sxDrive'."
            )

        self._log(f"2. Подключение по SSH (root@{self.host}:22)...", 15.0)
        with HeadUnitSshClient(self.host, password=self.ssh_password) as ssh:
            self._log(f"3. Загрузка {tar_path.name} ({spec.title}) в /tmp/...", 30.0)
            remote_tar = f"/tmp/{tar_path.name}"
            ssh.upload_file(tar_path, remote_tar)
            self._log("Архив загружен на ГУ.", 45.0)

            self._log("4. Распаковка и проверка (sh setup.sh check)...", 55.0)
            q_tar = shlex.quote(tar_path.name)
            q_folder = shlex.quote(spec.folder_name)
            check_cmd = (
                f"cd /tmp && "
                f"TOP_DIR=$(tar -tf {q_tar} | head -n 1 | cut -d/ -f1) && "
                f'[ -n "$TOP_DIR" ] || TOP_DIR={q_folder} && '
                f'rm -rf "$TOP_DIR" && '
                f"tar -xf {q_tar} && "
                f'cd "$TOP_DIR" && '
                f"sh setup.sh check"
            )
            has_stop = False

            def on_check_line(line: str) -> None:
                nonlocal has_stop
                self._log(f"  {line}", 60.0)
                if "STOP" in line:
                    has_stop = True

            code, _ = ssh.run_command(check_cmd, on_line=on_check_line)
            if has_stop or code != 0:
                raise RuntimeError(f"Проверка setup.sh check не пройдена (код {code}). Установка прервана.")

            self._log("5. Атомарная установка (sh setup.sh install)...", 75.0)
            install_cmd = (
                f"cd /tmp && "
                f"TOP_DIR=$(tar -tf {q_tar} | head -n 1 | cut -d/ -f1) && "
                f'[ -n "$TOP_DIR" ] || TOP_DIR={q_folder} && '
                f'cd "/tmp/$TOP_DIR" && '
                f"sh setup.sh install"
            )
            code, _ = ssh.run_command(install_cmd, on_line=lambda l: self._log(f"  {l}", 82.0))
            if code != 0:
                raise RuntimeError(f"setup.sh install завершился с ошибкой (код {code}).")

            self._log("6. Очистка /tmp и перезапуск iDrive (killall -9 hmi)...", 90.0)
            cleanup_cmd = (
                f"cd /tmp && "
                f"TOP_DIR=$(tar -tf {q_tar} | head -n 1 | cut -d/ -f1) && "
                f'rm -rf "/tmp/{tar_path.name}" "/tmp/$TOP_DIR"'
            )
            ssh.run_command(cleanup_cmd)
            ssh.run_command("killall -9 hmi || true")
            time.sleep(1.5)

            self._log("7. Проверка установленного плагина (setup.sh status)...", 95.0)
            _, status_out = ssh.run_command(
                "sh /opt/xdrive/setup.sh status",
                on_line=lambda l: self._log(f"  {l}", 98.0),
            )
            self._log(f"Готово! Плагин {spec.plugin_name} установлен.", 100.0)
            return (
                f"sxDrive ({spec.title}) успешно установлен!\n"
                f"Плагин {spec.plugin_name} появится в меню «Мой автомобиль / Приложения» после перезапуска iDrive.\n\n"
                f"{status_out}"
            )

    def activate_and_install(self, series: str) -> str:
        spec = SERIES_SPECS[series.upper()]
        self._log(f"=== Старт полной установки sxDrive ({spec.code}-кузов) ===", 1.0)
        if not check_tcp_port(self.host, 22, timeout=2.0):
            ok = self.activate_ssh()
            if not ok:
                raise RuntimeError(
                    "Не удалось открыть порт 22 (SSH). Проверьте подключение ENET и включите режим диагностики (3x Start без тормоза)."
                )
        else:
            self._log("Порт 22 уже открыт — переходим к установке sxDrive.", 20.0)
        return self.install_sxdrive(series)

    def check_status(self) -> str:
        if not check_tcp_port(self.host, 22, timeout=2.5):
            raise RuntimeError(f"Порт 22 закрыт на {self.host}. SSH недоступен.")
        with HeadUnitSshClient(self.host, password=self.ssh_password) as ssh:
            cmd = (
                "if [ -f /opt/xdrive/setup.sh ]; then "
                "sh /opt/xdrive/setup.sh status; "
                "else echo 'Пакет sxDrive не установлен (/opt/xdrive/setup.sh не найден).'; fi"
            )
            _, out = ssh.run_command(cmd, on_line=lambda l: self._log(f"  {l}", 90.0))
            self._log("Проверка статуса завершена.", 100.0)
            return out

    def uninstall_sxdrive(self) -> str:
        if not check_tcp_port(self.host, 22, timeout=2.5):
            raise RuntimeError(f"Порт 22 закрыт на {self.host}. SSH недоступен.")
        with HeadUnitSshClient(self.host, password=self.ssh_password) as ssh:
            cmd = (
                "if [ -f /opt/xdrive/setup.sh ]; then "
                "sh /opt/xdrive/setup.sh uninstall && killall -9 hmi || true; "
                "else echo 'Пакет sxDrive не найден (/opt/xdrive/setup.sh отсутствует).'; fi"
            )
            code, out = ssh.run_command(cmd, on_line=lambda l: self._log(f"  {l}", 90.0))
            if code != 0:
                raise RuntimeError(f"Ошибка удаления (код {code}): {out}")
            self._log("Удаление завершено.", 100.0)
            return out
