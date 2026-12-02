# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import base64
import gzip
import json
import os
import sys
import tempfile
import types
import unittest
from unittest import mock

SRC_DIR = os.path.abspath(
  os.path.join(
    os.path.dirname(__file__), os.pardir, os.pardir, os.pardir, os.pardir
  )
)
if SRC_DIR not in sys.path:
  sys.path.insert(0, SRC_DIR)

from chrome.test.variations.drivers import desktop  # noqa: E402
from chrome.test.variations.drivers import driver_factory  # noqa: E402


def _import_cros_driver():
  """Imports chromeos driver, stubbing CrOS SDK modules when absent."""
  stubbed = {}
  try:
    from chrome.test.variations.drivers import chromeos

    return chromeos
  except ModuleNotFoundError:
    fake_chromite = types.ModuleType('chromite')
    fake_chromite_lib = types.ModuleType('chromite.lib')
    fake_chromite_lib.device = mock.MagicMock()
    fake_chromite_lib.vm = mock.MagicMock()
    fake_chromite_lib.remote_access = mock.MagicMock()
    fake_chromite.lib = fake_chromite_lib
    stubbed['chromite'] = fake_chromite
    stubbed['chromite.lib'] = fake_chromite_lib
    with mock.patch.dict(sys.modules, stubbed):
      from chrome.test.variations.drivers import chromeos

      return chromeos


class DriverFactoryUnittest(unittest.TestCase):
  def setUp(self):
    super().setUp()
    self._temp_dir = tempfile.TemporaryDirectory()
    self.addCleanup(self._temp_dir.cleanup)
    self.artifacts_dir = os.path.join(self._temp_dir.name, 'artifacts')
    os.makedirs(self.artifacts_dir)
    self.seed_path = os.path.join(self._temp_dir.name, 'variations_seed.json')
    # A VariationsSeed with only serial_number = "hello".
    self.raw_seed = b'\x0a\x05hello'
    with open(self.seed_path, 'w', encoding='utf-8') as f:
      json.dump(
        {
          'variations_compressed_seed': base64.b64encode(
            gzip.compress(self.raw_seed)
          ).decode('ascii'),
          'variations_seed_signature': 'legacy-ecdsa-signature',
        },
        f,
      )

  def test_add_seed_applied_study_appends_study(self):
    # Hand-encoded Study proto with all platforms and ACTIVATE_ON_STARTUP.
    expected_study = (
      b'\x0a\x1eVariationsSmokeTestSeedApplied'
      b'\x4a\x0b\x0a\x07Applied\x10\x64'
      b'\x52\x12'
      + b''.join(b'\x28' + bytes([p]) for p in (0, 1, 2, 3, 4, 5, 6, 7, 10))
      + b'\x60\x01'
    )
    compressed = base64.b64encode(gzip.compress(self.raw_seed)).decode()

    result = driver_factory.add_seed_applied_study(compressed)

    self.assertEqual(
      gzip.decompress(base64.b64decode(result)),
      self.raw_seed + b'\x12' + bytes([len(expected_study)]) + expected_study,
    )

  def test_prepare_seed_file_clears_signature_and_preserves_source(self):
    factory = driver_factory.DriverFactory(
      chromedriver_path='/fake/chromedriver',
      artifacts_path=self.artifacts_dir,
    )

    staged = factory.prepare_seed_file(self.seed_path)

    self.assertNotEqual(staged, self.seed_path)
    self.assertEqual(os.path.basename(staged), 'variations_seed.json')
    with open(staged, encoding='utf-8') as f:
      staged_json = json.load(f)
    self.assertEqual(staged_json['variations_seed_signature'], '')
    staged_seed = gzip.decompress(
      base64.b64decode(staged_json['variations_compressed_seed'])
    )
    self.assertTrue(staged_seed.startswith(self.raw_seed))
    self.assertIn(driver_factory.SEED_APPLIED_STUDY.encode(), staged_seed)
    with open(self.seed_path, encoding='utf-8') as f:
      self.assertEqual(
        json.load(f)['variations_seed_signature'],
        'legacy-ecdsa-signature',
      )

  def test_desktop_driver_passes_empty_signature_and_disable_fetch_flags(self):
    crash_dir = os.path.join(self._temp_dir.name, 'crash')
    os.makedirs(crash_dir)
    factory = desktop.DesktopDriverFactory(
      chromedriver_path='/fake/chromedriver',
      artifacts_path=self.artifacts_dir,
      channel='beta',
      crash_dump_dir=crash_dir,
    )
    fake_driver = mock.MagicMock()

    with (
      mock.patch.object(
        desktop.DesktopDriverFactory,
        'supports_startup_timeout',
        new_callable=mock.PropertyMock,
        return_value=False,
      ),
      mock.patch.object(
        factory, 'get_driver', return_value=fake_driver
      ) as get_driver,
      mock.patch.object(factory, 'wait_for_window'),
    ):
      with factory.create_driver(seed_file=self.seed_path):
        pass

    options = get_driver.call_args.args[0]
    self.assertIn('disable-field-trial-config', options.arguments)
    self.assertIn('disable-variations-seed-fetch', options.arguments)
    self.assertIn('accept-empty-variations-seed-signature', options.arguments)
    self.assertIn('fake-variations-channel=beta', options.arguments)
    seed_args = [
      arg
      for arg in options.arguments
      if arg.startswith('variations-test-seed-path=')
    ]
    self.assertEqual(len(seed_args), 1)
    staged_path = seed_args[0].split('=', 1)[1]
    self.assertNotEqual(staged_path, self.seed_path)
    with open(staged_path, encoding='utf-8') as f:
      self.assertEqual(json.load(f)['variations_seed_signature'], '')

  def test_desktop_driver_disables_fetch_with_custom_options(self):
    crash_dir = os.path.join(self._temp_dir.name, 'crash')
    os.makedirs(crash_dir)
    factory = desktop.DesktopDriverFactory(
      chromedriver_path='/fake/chromedriver',
      artifacts_path=self.artifacts_dir,
      channel='beta',
      crash_dump_dir=crash_dir,
    )

    with (
      mock.patch.object(
        factory, 'get_driver', return_value=mock.MagicMock()
      ) as get_driver,
      mock.patch.object(factory, 'wait_for_window'),
    ):
      with factory.create_driver(
        seed_file=self.seed_path, options=desktop.ChromeOptions()
      ):
        pass

    options = get_driver.call_args.args[0]
    self.assertIn('accept-empty-variations-seed-signature', options.arguments)
    self.assertIn('disable-variations-seed-fetch', options.arguments)

  @unittest.skipIf(
    sys.platform == 'win32', 'devil imports POSIX-only fcntl on Windows.'
  )
  def test_android_driver_pushes_unsigned_seed_and_passes_flags(self):
    from chrome.test.variations.drivers import android

    fake_device = mock.MagicMock()
    fake_device.serial = 'emulator-5554'
    fake_device.GetUidForPackage.return_value = '10123'
    fake_instance = mock.MagicMock(device=fake_device)
    fake_temp_dir = mock.MagicMock()
    fake_temp_dir.name = '/data/local/tmp/variations'

    with (
      mock.patch.object(
        android.android, 'launch_emulator', return_value=fake_instance
      ),
      mock.patch.object(
        android.device_temp_file,
        'NamedDeviceTemporaryDirectory',
        return_value=fake_temp_dir,
      ),
      mock.patch.object(
        android.android, 'install_chrome', return_value='com.chrome.beta'
      ),
    ):
      factory = android.AndroidDriverFactory(
        chromedriver_path='/fake/chromedriver',
        artifacts_path=self.artifacts_dir,
        channel='beta',
        avd_config=None,
        enabled_emulator_window=False,
        ports=[],
        form_factor=android.FormFactor.PHONE,
      )

    fake_driver = mock.MagicMock()
    with mock.patch.object(
      factory, 'get_driver', return_value=fake_driver
    ) as get_driver:
      with factory.create_driver(seed_file=self.seed_path):
        pass

    pushed_src, pushed_dst = fake_device.adb.Push.call_args.args
    self.assertNotEqual(pushed_src, self.seed_path)
    self.assertEqual(
      pushed_dst, '/data/local/tmp/variations/variations_seed.json'
    )
    with open(pushed_src, encoding='utf-8') as f:
      self.assertEqual(json.load(f)['variations_seed_signature'], '')

    options = get_driver.call_args.args[0]
    self.assertIn('disable-variations-seed-fetch', options.arguments)
    self.assertIn('--disable-variations-seed-fetch', options.arguments)
    self.assertIn('--accept-empty-variations-seed-signature', options.arguments)
    self.assertIn('--fake-variations-channel=beta', options.arguments)
    self.assertIn(
      'variations-test-seed-path='
      '/data/local/tmp/variations/variations_seed.json',
      options.arguments,
    )

  @unittest.skipIf(
    sys.platform == 'win32', 'devil imports POSIX-only fcntl on Windows.'
  )
  def test_webview_driver_pushes_unsigned_seed_and_passes_flags(self):
    from chrome.test.variations.drivers import android

    fake_device = mock.MagicMock()
    fake_device.serial = 'emulator-5554'
    fake_device.GetUidForPackage.return_value = '10123'
    fake_device.GetApplicationDataDirectory.return_value = (
      '/data/user/0/org.chromium.webview_shell'
    )
    fake_instance = mock.MagicMock(device=fake_device)
    fake_temp_dir = mock.MagicMock()
    fake_temp_dir.name = '/data/local/tmp/variations'

    with (
      mock.patch.object(
        android.android, 'launch_emulator', return_value=fake_instance
      ),
      mock.patch.object(
        android.device_temp_file,
        'NamedDeviceTemporaryDirectory',
        return_value=fake_temp_dir,
      ),
      mock.patch.object(
        android.android, 'install_webview', return_value='160.0.0.0'
      ),
    ):
      factory = android.WebviewDriverFactory(
        chromedriver_path='/fake/chromedriver',
        artifacts_path=self.artifacts_dir,
        channel='stable',
        avd_config=None,
        enabled_emulator_window=False,
        ports=[],
        form_factor=android.FormFactor.PHONE,
      )

    fake_driver = mock.MagicMock()
    with mock.patch.object(
      factory, 'get_driver', return_value=fake_driver
    ) as get_driver:
      with factory.create_driver(seed_file=self.seed_path):
        pass

    pushed_src, _ = fake_device.adb.Push.call_args.args
    with open(pushed_src, encoding='utf-8') as f:
      self.assertEqual(json.load(f)['variations_seed_signature'], '')
    options = get_driver.call_args.args[0]
    self.assertIn('disable-variations-seed-fetch', options.arguments)
    self.assertIn('--accept-empty-variations-seed-signature', options.arguments)

  def test_cros_driver_copies_unsigned_seed_and_passes_flags(self):
    chromeos = _import_cros_driver()
    factory = chromeos.CrOSDriverFactory(
      chromedriver_path='/fake/chromedriver',
      artifacts_path=self.artifacts_dir,
      channel='dev',
      board='betty',
      server_port=8000,
    )
    fake_remote = mock.MagicMock()
    fake_remote.IsDirWritable.return_value = True
    fake_remote.IfFileExists.return_value = True
    fake_device = mock.MagicMock(remote=fake_remote)
    fake_browser = mock.MagicMock()
    fake_browser._browser_backend._FindDevToolsPortAndTarget.return_value = (
      9223,
      None,
    )

    @driver_factory.contextmanager
    def fake_tunnel(*_args):
      yield

    with (
      mock.patch.object(
        chromeos.CrOSDriverFactory,
        'device',
        new_callable=mock.PropertyMock,
        return_value=fake_device,
      ),
      mock.patch.object(
        chromeos, '_launch_browser', return_value=fake_browser
      ) as launch_browser,
      mock.patch.object(factory, 'tunnel_context', side_effect=fake_tunnel),
      mock.patch.object(chromeos.time, 'sleep'),
      mock.patch.object(factory, 'get_driver', return_value=mock.MagicMock()),
      mock.patch.object(factory, 'wait_for_window'),
    ):
      with factory._driver_context(seed_file=self.seed_path):
        pass

    copy_kwargs = fake_remote.CopyToDevice.call_args.kwargs
    self.assertNotEqual(copy_kwargs['src'], self.seed_path)
    self.assertEqual(copy_kwargs['dest'], '/tmp/variations_seed.json')
    with open(copy_kwargs['src'], encoding='utf-8') as f:
      self.assertEqual(json.load(f)['variations_seed_signature'], '')

    browser_args = launch_browser.call_args.args[0]
    self.assertIn('--disable-variations-seed-fetch', browser_args)
    self.assertIn('--accept-empty-variations-seed-signature', browser_args)
    self.assertIn(
      '--variations-test-seed-path="/tmp/variations_seed.json"', browser_args
    )


if __name__ == '__main__':
  unittest.main()
