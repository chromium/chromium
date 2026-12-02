# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import pytest

from chrome.test.variations import drivers
from chrome.test.variations import fixtures
from chrome.test.variations.drivers import driver_factory
from chrome.test.variations.fixtures import test_options
from chrome.test.variations.fixtures.test_options import ANDROID_PLATFORMS
from chrome.test.variations.test_utils.driver import DriverUtil
from http.server import HTTPServer
from selenium.common.exceptions import WebDriverException
from selenium.webdriver.common.by import By
from selenium.webdriver.support import expected_conditions as EC
from selenium.webdriver.support.wait import WebDriverWait


def _assert_test_seed_applied(driver_util: DriverUtil):
  """Fails if Chrome is not running the staged test seed.

  Chrome can silently keep a seed already stored in Local State if it rejects
  the test seed, in which case the tests would check the wrong seed.
  """
  field_trials = driver_util.get_field_trials()
  if field_trials is None:
    # chrome://version is not available, e.g. on WebView.
    return
  group = field_trials.get(driver_factory.SEED_APPLIED_STUDY)
  assert group == driver_factory.SEED_APPLIED_GROUP, (
    f'Chrome is not running the test seed: field trial '
    f'{driver_factory.SEED_APPLIED_STUDY} is {group!r}, expected '
    f'{driver_factory.SEED_APPLIED_GROUP!r}.'
  )


def test_load_simple_url(
  driver_factory: drivers.DriverFactory,
  local_http_server: HTTPServer,
  seed_locator: fixtures.SeedLocator,
  test_options: test_options.TestOptions,
  add_tag: fixtures.result_sink.AddTag,
  add_features: fixtures.features.AddFeatures,
):
  url = f'http://localhost:{local_http_server.server_port}'
  with driver_factory.create_driver(
    seed_file=seed_locator.get_seed()
  ) as driver:
    driver_util = DriverUtil(driver, test_options)
    # Check the seed first, so a wrong seed is reported as the failure.
    _assert_test_seed_applied(driver_util)

    versions = driver.execute_cdp_cmd(cmd='Browser.getVersion', cmd_args={})
    # https://chromedevtools.github.io/devtools-protocol/tot/Browser/#method-getVersion
    # expecting { 'product': 'Chrome/120.0.6090.0' }
    version = versions['product'].split('/')[1]
    add_tag('launched_version', version)
    # ChromeDriver can't change window bounds on Android.
    if test_options.platform not in ANDROID_PLATFORMS:
      driver.set_window_size(800, 600)
    driver.get(url)
    WebDriverWait(driver, 5).until(
      EC.presence_of_element_located((By.TAG_NAME, 'body'))
    )

    # log features
    features = driver_util.get_features()
    add_features(features)


# This test requires machine to be allowlisted in the Skia Gold service.
# In general, only tests running on official builders are allowed to upload
# images. In most cases local runs will fail.
def test_basic_rendering(
  driver_factory: drivers.DriverFactory,
  local_http_server: HTTPServer,
  seed_locator: fixtures.SeedLocator,
  test_options: test_options.TestOptions,
  skia_gold_util: fixtures.VariationsSkiaGoldUtil,
  add_features: fixtures.features.AddFeatures,
):
  url = f'http://localhost:{local_http_server.server_port}'
  with driver_factory.create_driver(
    seed_file=seed_locator.get_seed()
  ) as driver:
    driver_util = DriverUtil(driver, test_options)
    # Check the seed before the screenshot, so a wrong seed is reported as the
    # failure rather than as a rendering diff.
    _assert_test_seed_applied(driver_util)

    # ChromeDriver can't change window bounds on Android.
    if test_options.platform not in ANDROID_PLATFORMS:
      driver.set_window_size(800, 600)
    driver.get(url)
    driver_factory.wait_for_screenshot()
    WebDriverWait(driver, 5).until(
      EC.presence_of_element_located((By.TAG_NAME, 'body'))
    )

    status, error_msg = skia_gold_util.compare(
      name='body', png_data=driver.get_screenshot_as_png()
    )

    assert status == 0, error_msg

    # log features
    features = driver_util.get_features()
    add_features(features)


def test_load_crash_seed(
  driver_factory: drivers.DriverFactory,
  local_http_server: HTTPServer,
  seed_locator: fixtures.SeedLocator,
):
  url = f'http://localhost:{local_http_server.server_port}'
  # Launch Chrome normally.
  with driver_factory.create_driver() as driver:
    driver.get(url)
    WebDriverWait(driver, 5).until(
      EC.presence_of_element_located((By.TAG_NAME, 'body'))
    )

  # Launch again with bad seed, expecting a crash.
  with pytest.raises(WebDriverException):
    with driver_factory.create_driver(
      seed_file=seed_locator.get_seed(fixtures.SeedName.CRASH)
    ) as driver:
      driver.get(url)
