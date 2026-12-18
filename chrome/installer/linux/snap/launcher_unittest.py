#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
LINUX_INSTALLER_DIR = SCRIPT_DIR.parent
sys.path.insert(0, str(SCRIPT_DIR))
sys.path.insert(0, str(LINUX_INSTALLER_DIR / "common"))

import build as snap_build  # noqa: E402
import build_unittest  # noqa: E402


def write_script(path: pathlib.Path, content: str) -> None:
    path.write_text(content, encoding="utf-8")
    path.chmod(0o755)


@unittest.skipUnless(
    sys.platform.startswith("linux"), "Linux snap launcher test"
)
class SnapLauncherTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._tmp = tempfile.TemporaryDirectory()
        root = pathlib.Path(cls._tmp.name)
        out_dir = root / "out"
        cls.snap_dir = root / "snap"
        runtime_dir = root / "runtime"
        (runtime_dir / "prime").mkdir(parents=True)
        (runtime_dir / "copyright").mkdir()
        build_unittest.setup_fake_output_dir(out_dir, branding="google_chrome")
        config = build_unittest.make_config(
            out_dir, cls.snap_dir, branding="google_chrome", channel="stable"
        )
        install_dir = cls.snap_dir / config.info_vars["INSTALLDIR"].lstrip("/")
        install_dir.mkdir(parents=True)
        snap_build.stage_snap_files(
            config, SCRIPT_DIR, out_dir, cls.snap_dir, runtime_dir
        )
        cls.launcher = cls.snap_dir / "bin/chrome.launcher"
        subprocess.run(["bash", "-n", str(cls.launcher)], check=True)
        write_script(
            install_dir / "chrome",
            '#!/bin/sh\nprintf "%s\\n" "$@" > "$TEST_CHROME_ARGS"\n',
        )

    @classmethod
    def tearDownClass(cls) -> None:
        cls._tmp.cleanup()

    def _make_env(
        self,
        root: pathlib.Path,
        *,
        connected_plugs=(
            "browser-sandbox",
            "chrome-config",
            "password-manager-service",
        ),
        snap_version="158.0.8127.0",
    ) -> tuple[dict[str, str], pathlib.Path, pathlib.Path]:
        fake_bin = root / "bin"
        fake_bin.mkdir(parents=True, exist_ok=True)
        plug_list = " ".join(connected_plugs)
        write_script(
            fake_bin / "snapctl",
            "#!/bin/sh\n"
            'if [ "$1" = "is-connected" ]; then\n'
            f'  for p in {plug_list}; do [ "$2" = "$p" ] && exit 0; done\n'
            "  exit 1\n"
            "fi\n"
            "exit 1\n",
        )
        real_home = root / "real_home"
        user_common = root / "snap_common"
        user_data = root / "snap_data"
        for d in (real_home / ".config", user_common, user_data):
            d.mkdir(parents=True, exist_ok=True)

        env = {
            "PATH": f"{fake_bin}:{os.environ.get('PATH', '/usr/bin:/bin')}",
            "SNAP": str(self.snap_dir),
            "SNAP_INSTANCE_NAME": "google-chrome",
            "SNAP_VERSION": snap_version,
            "SNAP_REAL_HOME": str(real_home),
            "SNAP_USER_COMMON": str(user_common),
            "SNAP_USER_DATA": str(user_data),
            "HOME": str(user_data),
            "TEST_CHROME_ARGS": str(root / "chrome_args.txt"),
        }
        return env, real_home / ".config/google-chrome", user_common

    def _run(
        self, env: dict[str, str], *args: str
    ) -> subprocess.CompletedProcess:
        return subprocess.run(
            [str(self.launcher), *args],
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )

    def test_skips_import_when_host_singleton_lock_present(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            env, host_cfg, common = self._make_env(root)
            (host_cfg / "Default").mkdir(parents=True)
            (host_cfg / "Default/Preferences").write_text(
                '{"extensions":{"last_chrome_version":"150.0.0.0"}}',
                encoding="utf-8",
            )
            lock = host_cfg / "SingletonLock"
            hostname = os.uname().nodename

            # A live local process or a foreign host blocks the import.
            for target in (f"{hostname}-{os.getpid()}", "other-host-12345"):
                lock.symlink_to(target)
                res = self._run(env)
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertFalse((common / "google-chrome").exists())
                self.assertIn("in use by another browser", res.stderr)
                self.assertIn("quit both browsers", res.stderr)
                lock.unlink()

            # A lock left behind by a dead local process is stale.
            dead = subprocess.Popen(["true"])
            dead.wait()
            lock.symlink_to(f"{hostname}-{dead.pid}")
            res = self._run(env)
            self.assertEqual(res.returncode, 0, res.stderr)
            imported = common / "google-chrome"
            self.assertTrue((imported / "Default/Preferences").is_file())
            self.assertFalse(os.path.lexists(imported / "SingletonLock"))

    def test_multiprofile_import_and_newer_profile_downgrade_guard(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            env, host_cfg, common = self._make_env(
                root, connected_plugs=("browser-sandbox", "chrome-config")
            )
            (host_cfg / "Profile 1").mkdir(parents=True)
            (host_cfg / "Local State").write_text(
                '{"profile":{}}', encoding="utf-8"
            )
            (host_cfg / "Profile 1/Preferences").write_text(
                '{"extensions": {"last_chrome_version": "157.0.0.0"}}',
                encoding="utf-8",
            )
            (host_cfg / "SingletonSocket").symlink_to(
                "/tmp/stale/SingletonSocket"
            )
            (host_cfg / "SingletonCookie").symlink_to("123456")

            res = self._run(env)
            self.assertEqual(res.returncode, 0, res.stderr)
            imported = common / "google-chrome"
            self.assertTrue((imported / "Local State").is_file())
            self.assertTrue((imported / "Profile 1/Preferences").is_file())
            self.assertFalse(os.path.lexists(imported / "SingletonSocket"))
            self.assertFalse(os.path.lexists(imported / "SingletonCookie"))
            self.assertIn("password-manager-service", res.stderr)

        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            env, host_cfg, common = self._make_env(root)
            (host_cfg / "Default").mkdir(parents=True)
            (host_cfg / "Profile 1").mkdir(parents=True)
            (host_cfg / "Default/Preferences").write_text(
                '{"extensions":{"last_chrome_version":"140.0.0.0"}}',
                encoding="utf-8",
            )
            (host_cfg / "Profile 1/Preferences").write_text(
                '{"extensions":{"last_chrome_version":"159.0.0.0"}}',
                encoding="utf-8",
            )

            res = self._run(env)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertFalse((common / "google-chrome").exists())
            self.assertIn("159.0.0.0", res.stderr)

    def test_skips_import_of_symlinked_profile(self):
        for dangling in (False, True):
            with (
                self.subTest(dangling=dangling),
                tempfile.TemporaryDirectory() as tmp,
            ):
                root = pathlib.Path(tmp)
                env, host_cfg, common = self._make_env(root)
                target = root / "elsewhere"
                if not dangling:
                    target.mkdir()
                    (target / "Last Version").write_text(
                        "150.0.0.0", encoding="utf-8"
                    )
                host_cfg.symlink_to(target)

                res = self._run(env)
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertFalse(os.path.lexists(common / "google-chrome"))
                self.assertIn("it is a symlink", res.stderr)


if __name__ == "__main__":
    unittest.main()
