# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import base64
import functools
import gzip
import json
import logging
import os
import subprocess
import tempfile
import time

from contextlib import contextmanager
from pkg_resources import packaging
from typing import Optional

from chrome.test.variations.test_utils.helper import retry

import attr

from selenium import webdriver
from selenium.common.exceptions import WebDriverException
from selenium.webdriver.common import service
from selenium.webdriver.chrome.service import Service as ChromeService

DEFAULT_WAIT_TIMEOUT_SECONDS = 60
DEFAULT_WAIT_INTERVAL_SECONDS = 1
DRIVER_CREATION_RETRY_COUNT = 3

# A study added to every staged test seed. Tests check that this study is in
# the browser's field trials to confirm Chrome runs the test seed rather than
# a seed already stored in Local State.
SEED_APPLIED_STUDY = 'VariationsSmokeTestSeedApplied'
SEED_APPLIED_GROUP = 'Applied'

# Study.Platform values; an empty platform filter matches no platform.
_ALL_STUDY_PLATFORMS = (0, 1, 2, 3, 4, 5, 6, 7, 10)
# Study.ActivationType.ACTIVATE_ON_STARTUP.
_ACTIVATE_ON_STARTUP = 1


def _encode_varint(value: int) -> bytes:
  out = bytearray()
  while True:
    byte = value & 0x7F
    value >>= 7
    if value:
      out.append(byte | 0x80)
    else:
      out.append(byte)
      return bytes(out)


def _varint_field(field_number: int, value: int) -> bytes:
  return _encode_varint(field_number << 3) + _encode_varint(value)


def _bytes_field(field_number: int, payload: bytes) -> bytes:
  return (
    _encode_varint((field_number << 3) | 2)
    + _encode_varint(len(payload))
    + payload
  )


def _seed_applied_study() -> bytes:
  """Returns a serialized Study proto for SEED_APPLIED_STUDY.

  See components/variations/proto/study.proto for field numbers.
  """
  experiment = _bytes_field(1, SEED_APPLIED_GROUP.encode()) + _varint_field(
    2, 100
  )
  study_filter = b''.join(_varint_field(5, p) for p in _ALL_STUDY_PLATFORMS)
  return (
    _bytes_field(1, SEED_APPLIED_STUDY.encode())
    + _bytes_field(9, experiment)
    + _bytes_field(10, study_filter)
    + _varint_field(12, _ACTIVATE_ON_STARTUP)
  )


def add_seed_applied_study(compressed_seed: str) -> str:
  """Appends SEED_APPLIED_STUDY to a base64, gzip-compressed seed.

  Appending a serialized field to a serialized proto adds an element to the
  repeated VariationsSeed.study field (field number 2).
  """
  seed = gzip.decompress(base64.b64decode(compressed_seed))
  seed += _bytes_field(2, _seed_applied_study())
  return base64.b64encode(gzip.compress(seed)).decode('ascii')


@attr.attrs()
class DriverFactory:
  """The factory to create webdriver for the pre-defined environment"""

  chromedriver_path: str = attr.attrib()
  artifacts_path: str = attr.attrib()

  def __attrs_post_init__(self):
    # The counter that counts each new webdriver session. This counter gets
    # updated each time #get_driver_service is called, and this should
    # only gets called in #create_driver
    self._driver_session_counter = 0

  @functools.cached_property
  def driver_version(self) -> packaging.version.Version:
    # Sample version output: ChromeDriver 117.0.5938.0 (branch_name)
    version_str = str(subprocess.check_output([self.chromedriver_path, '-v']))
    return packaging.version.parse(version_str.split(' ')[1])

  @property
  def driver_session_counter(self) -> int:
    return self._driver_session_counter

  @property
  def supports_startup_timeout(self) -> bool:
    """Whether the driver supports browserStartupTimeout option."""
    return self.driver_version >= packaging.version.parse('117.0.5913.0')

  @property
  def default_options(self) -> webdriver.ChromeOptions:
    """The default ChromeOptions that can be used for all platforms."""
    options = webdriver.ChromeOptions()
    options.add_argument('disable-field-trial-config')
    # Test seeds are staged with an empty signature and loaded with
    # --accept-empty-variations-seed-signature, so Chrome must not also fetch
    # seeds from the server during the test. A fetched production seed could
    # also replace the test seed mid-run.
    options.add_argument('disable-variations-seed-fetch')

    # browserStartupTimeout is added at 117.0.5913.0
    if self.supports_startup_timeout:
      # The default timeout is 60 seconds, in case of crashes, this increases
      # the test time. Chrome should start in 10 seconds.
      options.add_experimental_option('browserStartupTimeout', 10000)
    return options

  def prepare_seed_file(self, seed_file: str) -> str:
    """Stages a copy of `seed_file` for testing.

    The copy has an empty signature and includes SEED_APPLIED_STUDY, so tests
    can check that Chrome actually loaded it.

    Test seeds may carry a legacy-key signature. Chrome rejects those once a
    profile has verified a hybrid-signed seed and distrusts the legacy key,
    while older Chrome builds cannot verify hybrid signatures at all. An empty
    signature plus --accept-empty-variations-seed-signature works on every
    Chrome build these tests target.
    """
    # TODO(b/590929224): Stop clearing the signature once the Finch test-seed
    # generators emit empty signatures for all seeds used by these tests.
    assert os.path.exists(seed_file)
    with open(seed_file, encoding='utf-8') as f:
      seed_json = json.load(f)
    seed_json['variations_seed_signature'] = ''
    seed_json['variations_compressed_seed'] = add_seed_applied_study(
      seed_json['variations_compressed_seed']
    )
    seed_dir = tempfile.mkdtemp(prefix='seed-', dir=self.artifacts_path)
    staged_seed_file = os.path.join(seed_dir, os.path.basename(seed_file))
    with open(staged_seed_file, 'w', encoding='utf-8') as f:
      json.dump(seed_json, f)
    return staged_seed_file

  @retry(DRIVER_CREATION_RETRY_COUNT)
  def get_driver(self, options):
    return webdriver.Chrome(service=self.get_driver_service(), options=options)

  def get_driver_session_folder(self, session_counter: int) -> str:
    folder = os.path.join(self.artifacts_path, f'session-{session_counter}')
    if not os.path.exists(folder):
      os.mkdir(folder)
    return folder

  def get_driver_service(self) -> service.Service:
    """The Service to start Chrome."""
    self._driver_session_counter += 1
    driver_log = os.path.join(
      self.get_driver_session_folder(self.driver_session_counter), 'driver.log'
    )
    service_args = [
      # Skipping Chrome version check, this allows chromdriver to communicate
      # with Chrome of more than two versions older.
      '--disable-build-check',
      '--enable-chrome-logs',
      f'--log-path={driver_log}',
    ]
    return ChromeService(self.chromedriver_path, service_args=service_args)

  def wait_for_window(
    self,
    driver: webdriver.Remote,
    timeout: float = DEFAULT_WAIT_TIMEOUT_SECONDS,
  ):
    """Waits for the window handle to be available."""
    start_time = time.time()
    while time.time() - start_time <= timeout:
      # Check if current window handle is set by changing the window size.
      try:
        driver.set_window_size(800, 600)
        return
      except WebDriverException:
        pass
      # Wait for the window to become available.
      time.sleep(DEFAULT_WAIT_INTERVAL_SECONDS)
      # Try manually setting window handle to the first available window.
      try:
        driver.switch_to.window(driver.window_handles[0])
        driver.set_window_size(800, 600)
        return
      except (IndexError, WebDriverException):
        logging.info('continue to wait on window handles.')
    raise RuntimeError('Failed to get window handles.')

  def wait_for_screenshot(self) -> None:
    """Allows a platform to wait before the website screenshot is taken."""
    return

  @contextmanager
  def create_driver(
    self,
    seed_file: Optional[str] = None,
    options: Optional[webdriver.ChromeOptions] = None,
  ) -> webdriver.Remote:
    """Creates a webdriver.

    Args:
      seed_file: the path to the seed file for Chrome to launch with.
      options: the ChromeOptions to launch the Chrome that applies to all
               platforms. If None, the default_options is used.

    Returns:
      An instance of webdriver.Remote
    """
    raise NotImplementedError

  def close(self):
    """Cleans up anything that is created during the session."""
    pass
