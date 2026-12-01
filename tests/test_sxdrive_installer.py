import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

import sxdrive_installer_core as core


class TestSxDriveInstallerCore(unittest.TestCase):
    def test_resolve_tar_paths_exist_for_f_and_g(self):
        f_tar = core.resolve_tar_path("F")
        g_tar = core.resolve_tar_path("G")
        self.assertTrue(f_tar.is_file())
        self.assertTrue(g_tar.is_file())
        self.assertEqual(f_tar.name, "sxdrive-f-entrynav-0.1.0-armhf.tar")
        self.assertEqual(g_tar.name, "sxdrive-g-entrynav-0.1.0-armhf.tar")

    def test_activate_and_install_activates_ssh_then_installs(self):
        events = []
        installer = core.SxDriveInstaller("169.254.1.0", progress_cb=lambda m, p: events.append((m, p)))

        mock_ssh = MagicMock()
        mock_ssh.__enter__.return_value = mock_ssh
        mock_ssh.__exit__.return_value = None
        mock_ssh.run_command.side_effect = [
            (0, "ok MD5 checksums verified"),
            (0, "ok Installation complete"),
            (0, ""),
            (0, ""),
            (0, "ok HMI Plugin SXDriveF installed"),
        ]

        with patch("sxdrive_installer_core.check_tcp_port", side_effect=[False, False, True, True]), \
             patch("sxdrive_installer_core.ActivationSession") as mock_session_cls, \
             patch("sxdrive_installer_core.HeadUnitSshClient", return_value=mock_ssh), \
             patch("sxdrive_installer_core.time.sleep"):
            mock_session_cls.return_value.activate_ssh.return_value = True
            result = installer.activate_and_install("F")

        self.assertIn("SXDriveF", result)
        mock_session_cls.return_value.activate_ssh.assert_called_once()
        mock_ssh.upload_file.assert_called_once()
        uploaded_local, uploaded_remote = mock_ssh.upload_file.call_args[0]
        self.assertEqual(Path(uploaded_local).name, "sxdrive-f-entrynav-0.1.0-armhf.tar")
        self.assertEqual(uploaded_remote, "/tmp/sxdrive-f-entrynav-0.1.0-armhf.tar")

    def test_install_aborts_when_setup_check_outputs_stop(self):
        installer = core.SxDriveInstaller("169.254.1.0")
        mock_ssh = MagicMock()
        mock_ssh.__enter__.return_value = mock_ssh
        mock_ssh.__exit__.return_value = None

        def fake_run(cmd, on_line=None):
            if "setup.sh check" in cmd and on_line:
                on_line("  STOP  Not enough free space")
            return (0, "")

        mock_ssh.run_command.side_effect = fake_run

        with patch("sxdrive_installer_core.check_tcp_port", return_value=True), \
             patch("sxdrive_installer_core.HeadUnitSshClient", return_value=mock_ssh):
            with self.assertRaises(RuntimeError) as ctx:
                installer.install_sxdrive("G")

        self.assertIn("setup.sh check", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()
