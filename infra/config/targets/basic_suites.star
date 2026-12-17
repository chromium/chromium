# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Basic suite definitions

Basic suites are a collection of tests that can be referenced by a builder in
//testing/buildbot/waterfalls.pyl or by compound suites and matrix compound
suites (defined in ./compound_suites.star and ./matrix_compound_suites.star
respectively). Suites also define a bundle containing the same tests as the
suite, so they can be used wherever a bundle is expected.

The legacy_ prefix denotes the ability for basic suites to be referenced in
//testing/buildbot. Once a suite is no longer referenced via //testing/buildbot,
targets.bundle can be used for grouping tests in a more flexible manner (mixing
test types and/or compile targets and arbitrary nesting). Named bundles are
defined in ./bundles.star.
"""

load("@chromium-luci//targets.star", "targets")

# TODO(gbeaty) - Make the resultdb information for tests using the same binaries
# consistent and move the information onto the binaries

targets.legacy_basic_suite(
    name = "aura_gtests",
    tests = {
        "aura_unittests": targets.legacy_test_config(),
        "compositor_unittests": targets.legacy_test_config(),
        "wm_unittests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "blink_unittests_suite",
    tests = {
        "blink_unittests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "blink_web_tests_ppapi_isolated_scripts",
    tests = {
        "ppapi_blink_web_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "chrome_android_finch_smoke_tests",
    tests = {
        "variations_android_desktop_smoke_tests": targets.legacy_test_config(
            mixins = [
                "17-desktop-x64-emulator",
            ],
        ),
        "variations_android_smoke_tests": targets.legacy_test_config(
            mixins = [
                "11-x86-emulator",
            ],
        ),
        "variations_webview_smoke_tests": targets.legacy_test_config(
            mixins = [
                "11-x86-emulator",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "chrome_finch_smoke_tests",
    tests = {
        "variations_desktop_smoke_tests": targets.legacy_test_config(
            chromeos_args = [
                "--target-platform=cros",
            ],
            lacros_args = [
                "--target-platform=lacros",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "chrome_isolated_script_tests",
    tests = {
        "chrome_sizes": targets.legacy_test_config(),
        "variations_smoke_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "chrome_private_code_test_isolated_scripts",
    tests = {
        "chrome_private_code_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "chrome_sizes_suite",
    tests = {
        "chrome_sizes": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "chromeos_chrome_all_tast_tests",
    tests = {
        "chrome_all_tast_tests": targets.legacy_test_config(
            skylab = targets.skylab(
                timeout_sec = 14400,
                cros_ctp_suite_name = "chrome-uprev-hw",
                cros_test_names_exclude_from_file = [
                    "chromeos/tast_control_disabled_tests.txt",
                    "chromeos/tast_control_flaky_tests.txt",
                ],
                cros_test_tags = ["group:mainline", "dep:chrome"],
                cros_test_tags_exclude = ["informational", "dep:no_chrome_dcheck"],
            ),
        ),
    },
)

# Test suite for running critical Tast tests.
targets.legacy_basic_suite(
    name = "chromeos_chrome_criticalstaging_tast_tests",
    tests = {
        "chrome_criticalstaging_tast_tests": targets.legacy_test_config(
            ci_only = True,
            skylab = targets.skylab(
                timeout_sec = 14400,
                cros_test_names_exclude_from_file = [
                    "chromeos/tast_control_disabled_tests.txt",
                    "chromeos/tast_control_flaky_tests.txt",
                ],
                cros_test_tags = ["group:mainline", "dep:chrome", "informational", "group:criticalstaging"],
                cros_test_tags_exclude = ["dep:lacros", "dep:no_chrome_dcheck"],
            ),
            experiment_percentage = 100,
        ),
    },
)

# Test suite for running disabled Tast tests to collect data to re-enable
# them. The test suite should not be critical to builders.
targets.legacy_basic_suite(
    name = "chromeos_chrome_disabled_tast_tests",
    tests = {
        "chrome_disabled_tast_tests": targets.legacy_test_config(
            ci_only = True,
            skylab = targets.skylab(
                timeout_sec = 14400,
                cros_test_names_from_file = ["chromeos/tast_control_disabled_tests.txt"],
            ),
            args = [
                "-retries=0",
            ],
            experiment_percentage = 100,
        ),
    },
)

# Test suite for running flaky Tast tests to collect data.
# The test suite should not be critical to builders.
targets.legacy_basic_suite(
    name = "chromeos_chrome_flaky_tast_tests",
    tests = {
        "chrome_flaky_tast_tests": targets.legacy_test_config(
            ci_only = True,
            skylab = targets.skylab(
                timeout_sec = 7200,
                cros_test_names_from_file = ["chromeos/tast_control_flaky_tests.txt"],
                shard_level_retries_on_ctp = 2,
            ),
            args = [
                "-retries=2",
            ],
        ),
    },
)

# GTests to run on Chrome OS devices, but not Chrome OS VMs. Any differences
# between this and chromeos_system_friendly_gtests below should only be due
# to resource constraints (ie: not enough devices).
targets.legacy_basic_suite(
    name = "chromeos_device_only_gtests",
    tests = {
        "base_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
    },
)

targets.legacy_basic_suite(
    name = "chromeos_disk_usage_tast_test",
    tests = {
        "disk_usage_tast_test": targets.legacy_test_config(
            ci_only = True,
            skylab = targets.skylab(
                timeout_sec = 3600,
                cros_test_names = ["tast.platform.ReportDiskUsage"],
                strip_chrome = True,
            ),
            experiment_percentage = 100,
        ),
    },
)

targets.legacy_basic_suite(
    name = "chromeos_integration_tests_suite",
    tests = {
        "chromeos_integration_tests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
    },
)

# Tests that run on Chrome OS systems (ie: VMs, Chromebooks), *not*
# linux-chromeos.
# NOTE: We only want a small subset of test suites here, because most
# suites assume that they stub out the underlying device hardware.
# https://crbug.com/865693
targets.legacy_basic_suite(
    name = "chromeos_system_friendly_gtests",
    tests = {
        "aura_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            args = [
                "--ozone-platform=headless",
            ],
        ),
        "base_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "capture_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            args = [
                "--test-launcher-jobs=1",
                # Don't run CaptureMJpeg tests on ChromeOS VM because vivid,
                # which is the virtual video capture device, doesn't support MJPEG.
                "--gtest_filter=-*UsingRealWebcam_CaptureMjpeg*",
            ],
        ),
        "cc_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "crypto_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "display_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "video_decode_accelerator_tests_fake_vaapi_vp9": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            ci_only = True,
        ),
        "video_decode_accelerator_tests_fake_vaapi_vp8": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            ci_only = True,
            experiment_percentage = 100,
        ),
        "video_decode_accelerator_tests_fake_vaapi_av1": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            ci_only = True,
            experiment_percentage = 100,
        ),
        "fake_libva_driver_unittest": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            experiment_percentage = 100,
        ),
        "google_apis_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "ipc_tests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "latency_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "media_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            args = [
                "--test-launcher-filter-file=../../testing/buildbot/filters/chromeos.media_unittests.filter",
            ],
        ),
        "midi_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "mojo_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        # net_unittests has a test-time dependency on vpython. So add a CIPD'ed
        # vpython of the right arch to the task, and tell the test runner to copy
        # it over to the VM before the test runs.
        "net_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            args = [
                "--vpython-dir=../../vpython_dir_linux_amd64",
                # PythonUtils.PythonRunTime (as opposed to Python3RunTime) requires a
                # copy of Python 2, but it's testing test helpers that are only used
                # outside of net_unittests. This bot runs out of space if trying to
                # ship two vpythons, so we exclude Python 2 and the one test which
                # uses it.
                "--gtest_filter=-PythonUtils.PythonRunTime",
            ],
            swarming = targets.swarming(
                shards = 3,
                cipd_packages = [
                    targets.cipd_package(
                        package = "infra/3pp/tools/cpython3/linux-amd64",
                        location = "vpython_dir_linux_amd64",
                        revision = "version:3@3.11.9.chromium.36",
                    ),
                    targets.cipd_package(
                        package = "infra/tools/luci/vpython3/linux-amd64",
                        location = "vpython_dir_linux_amd64",
                        revision = "git_revision:6ee2ba6ba03b09d8d8763f524aa77edf1945ca92",
                    ),
                    # required by vpython3
                    targets.cipd_package(
                        package = "infra/tools/cipd/linux-amd64",
                        location = "vpython_dir_linux_amd64",
                        revision = "git_revision:200dbdf0e967e81388359d3f85f095d39b35db67",
                    ),
                ],
            ),
        ),
        "ozone_gl_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            args = [
                "--stop-ui",
            ],
        ),
        "ozone_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "pdf_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "printing_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "profile_provider_unittest": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            args = [
                "--stop-ui",
                "--test-launcher-jobs=1",
            ],
        ),
        "sql_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
        "url_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
        ),
    },
)

# TODO: merge back into chromeos_system_friendly_gtests once everything is fixed.
targets.legacy_basic_suite(
    name = "chromeos_system_friendly_gtests_vmlab",
    tests = {
        "aura_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
            args = [
                "--ozone-platform=headless",
            ],
        ),
        "base_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "capture_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
            args = [
                "--test-launcher-jobs=1",
                # Don't run CaptureMJpeg tests on ChromeOS VM because vivid,
                # which is the virtual video capture device, doesn't support MJPEG.
                "--gtest_filter=-*UsingRealWebcam_CaptureMjpeg*",
            ],
        ),
        "cc_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "crypto_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "display_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "google_apis_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "ipc_tests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "latency_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "media_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
            args = [
                # TODO(b/351276191): Switch to gerneral chromeos.betty.media_unittests.filter
                "--test-launcher-filter-file=../../testing/buildbot/filters/chromeos.betty.media_unittests.filter",
            ],
        ),
        "midi_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "mojo_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "net_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
            args = [
                # TODO(b/352673853): These tests require vpython on DUT.
                "--test-launcher-filter-file=../../testing/buildbot/filters/chromeos.betty.net_unittests.filter",
            ],
        ),
        "ozone_gl_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
            args = [
                "--stop-ui",
            ],
        ),
        "ozone_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "pdf_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "printing_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "profile_provider_unittest": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
            args = [
                "--stop-ui",
                "--test-launcher-jobs=1",
            ],
        ),
        "rlz_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "sql_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "url_unittests": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "video_decode_accelerator_tests_fake_vaapi_vp9": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "video_decode_accelerator_tests_fake_vaapi_vp8": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "video_decode_accelerator_tests_fake_vaapi_av1": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
        "fake_libva_driver_unittest": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
                timeout_sec = 5400,
            ),
        ),
    },
)

# vaapi_unittest needs to run with fake driver in some builders but others with real driver.
# Therefore these were isolated from chromeos_system_friendly_gtests.
targets.legacy_basic_suite(
    name = "chromeos_vaapi_gtests",
    tests = {
        "vaapi_unittest": targets.legacy_test_config(
            skylab = targets.skylab(
                autotest_name = "chromium",
            ),
            mixins = [
                "vaapi_unittest_args",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "chromium_gtests",
    tests = {
        "absl_hardening_tests": targets.legacy_test_config(),
        "angle_unittests": targets.legacy_test_config(
            android_args = [
                "-v",
            ],
            use_isolated_scripts_api = True,
        ),
        "base_unittests": targets.legacy_test_config(),
        "blink_common_unittests": targets.legacy_test_config(),
        "blink_heap_unittests": targets.legacy_test_config(),
        "blink_platform_unittests": targets.legacy_test_config(),
        "blink_unittests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 2,
            ),
            android_swarming = targets.swarming(
                shards = 6,
            ),
        ),
        "boringssl_crypto_tests": targets.legacy_test_config(),
        "boringssl_ssl_tests": targets.legacy_test_config(),
        "capture_unittests": targets.legacy_test_config(
            args = [
                "--gtest_filter=-*UsingRealWebcam*",
            ],
        ),
        "cast_unittests": targets.legacy_test_config(),
        "components_browsertests": targets.legacy_test_config(),
        "components_unittests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 3,
            ),
            android_swarming = targets.swarming(
                shards = 6,
            ),
        ),
        "content_browsertests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 8,
            ),
            android_swarming = targets.swarming(
                shards = 15,
            ),
        ),
        "content_unittests": targets.legacy_test_config(
            android_swarming = targets.swarming(
                shards = 3,
            ),
        ),
        "crashpad_tests": targets.legacy_test_config(),
        "crypto_unittests": targets.legacy_test_config(),
        "env_chromium_unittests": targets.legacy_test_config(
            ci_only = True,
        ),
        "events_unittests": targets.legacy_test_config(),
        "fuzzing_unittests": targets.legacy_test_config(),
        "gcm_unit_tests": targets.legacy_test_config(),
        "gin_unittests": targets.legacy_test_config(),
        "google_apis_unittests": targets.legacy_test_config(),
        "gpu_unittests": targets.legacy_test_config(),
        "gwp_asan_unittests": targets.legacy_test_config(),
        "ipc_tests": targets.legacy_test_config(),
        "latency_unittests": targets.legacy_test_config(),
        "leveldb_unittests": targets.legacy_test_config(
            ci_only = True,
        ),
        "libjingle_xmpp_unittests": targets.legacy_test_config(),
        "liburlpattern_unittests": targets.legacy_test_config(),
        "media_unittests": targets.legacy_test_config(),
        "midi_unittests": targets.legacy_test_config(),
        "mojo_unittests": targets.legacy_test_config(),
        "net_unittests": targets.legacy_test_config(
            android_swarming = targets.swarming(
                shards = 3,
            ),
        ),
        "perfetto_unittests": targets.legacy_test_config(),
        "puffin_unittests": targets.legacy_test_config(),
        "services_unittests": targets.legacy_test_config(),
        "shell_dialogs_unittests": targets.legacy_test_config(),
        "skia_unittests": targets.legacy_test_config(),
        "sql_unittests": targets.legacy_test_config(),
        "storage_unittests": targets.legacy_test_config(),
        "ui_base_unittests": targets.legacy_test_config(),
        "ui_touch_selection_unittests": targets.legacy_test_config(),
        "url_unittests": targets.legacy_test_config(),
        "wtf_unittests": targets.legacy_test_config(),
        "zlib_unittests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "chromium_gtests_for_devices_with_graphical_output",
    tests = {
        "cc_unittests": targets.legacy_test_config(),
        "device_unittests": targets.legacy_test_config(),
        "display_unittests": targets.legacy_test_config(),
        "gfx_unittests": targets.legacy_test_config(),
        "unit_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 2,
            ),
        ),
        "viz_unittests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "chromium_gtests_for_linux_and_chromeos_only",
    tests = {
        "dbus_unittests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "chromium_gtests_for_win_and_linux_only",
    tests = {
        # pthreadpool is only built on Windows and Linux platforms, that is
        # determined by `build_tflite_with_xnnpack` defined in
        # third_party/tflite/features.gni.
        "pthreadpool_unittests": targets.legacy_test_config(
            ci_only = True,
        ),
    },
)

targets.legacy_basic_suite(
    name = "chromium_web_tests_high_dpi_isolated_scripts",
    tests = {
        # high_dpi_blink_web_tests provides coverage for
        # running Layout Tests with forced device scale factor.
        "high_dpi_blink_web_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 1,
            ),
        ),
        # high_dpi_blink_wpt_tests provides coverage for
        # running Layout Tests with forced device scale factor.
        "high_dpi_blink_wpt_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 1,
            ),
        ),
        # high_dpi_headless_shell_wpt_tests provides coverage for
        # running WPTs with forced device scale factor.
        "high_dpi_headless_shell_wpt_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 3,
            ),
        ),
    },
)

targets.legacy_basic_suite(
    name = "chromium_blink_isolated_scripts",
    tests = {
        "blink_web_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 5,
            ),
        ),
        "blink_wpt_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 2,
            ),
        ),
        "chrome_wpt_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 1,
            ),
        ),
        "headless_shell_wpt_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 18,
            ),
        ),
    },
)

targets.legacy_basic_suite(
    name = "clang_tot_gtests",
    tests = {
        "base_unittests": targets.legacy_test_config(),
        "highway_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "client_v8_chromium_gtests",
    tests = {
        "browser_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 10,
            ),
        ),
        "chrome_app_unittests": targets.legacy_test_config(),
        "chromedriver_unittests": targets.legacy_test_config(),
        "components_browsertests": targets.legacy_test_config(),
        "components_unittests": targets.legacy_test_config(),
        "compositor_unittests": targets.legacy_test_config(),
        "content_browsertests": targets.legacy_test_config(),
        "content_unittests": targets.legacy_test_config(),
        "device_unittests": targets.legacy_test_config(),
        "extensions_unittests": targets.legacy_test_config(),
        "gcm_unit_tests": targets.legacy_test_config(),
        "gin_unittests": targets.legacy_test_config(),
        "google_apis_unittests": targets.legacy_test_config(),
        "gpu_unittests": targets.legacy_test_config(),
        "headless_browsertests": targets.legacy_test_config(),
        "headless_unittests": targets.legacy_test_config(),
        "interactive_ui_tests": targets.legacy_test_config(),
        "net_unittests": targets.legacy_test_config(),
        "pdf_unittests": targets.legacy_test_config(),
        "remoting_unittests": targets.legacy_test_config(),
        "services_unittests": targets.legacy_test_config(),
        "sync_integration_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 3,
            ),
        ),
        "unit_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "client_v8_chromium_isolated_scripts",
    tests = {
        "content_shell_crash_test": targets.legacy_test_config(),
        "telemetry_gpu_unittests": targets.legacy_test_config(
            swarming = targets.swarming(
                idempotent = False,  # https://crbug.com/549140
            ),
        ),
        "telemetry_perf_unittests": targets.legacy_test_config(
            args = [
                "--xvfb",
                # TODO(crbug.com/40129085): Remove this once Crashpad is the default.
                "--extra-browser-args=--enable-crashpad",
            ],
            swarming = targets.swarming(
                shards = 12,
                idempotent = False,  # https://crbug.com/549140
            ),
            resultdb = targets.resultdb(
                enable = True,
            ),
        ),
        "telemetry_unittests": targets.legacy_test_config(
            args = [
                "--jobs=1",
                # Disable GPU compositing, telemetry_unittests runs on VMs.
                # https://crbug.com/871955
                "--extra-browser-args=--disable-gpu",
            ],
            swarming = targets.swarming(
                shards = 4,
                idempotent = False,  # https://crbug.com/549140
            ),
            resultdb = targets.resultdb(
                enable = True,
            ),
        ),
    },
)

targets.legacy_basic_suite(
    name = "devtools_browser_tests_suite",
    tests = {
        "devtools_browser_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 1,
            ),
        ),
    },
)

targets.legacy_basic_suite(
    name = "devtools_web_isolated_scripts",
    tests = {
        "blink_web_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 5,
            ),
        ),
    },
)

targets.legacy_basic_suite(
    name = "finch_smoke_tests",
    tests = {
        # TODO(crbug.com/40189140): Change this to the actual finch smoke test
        # once it exists.
        "base_unittests": targets.legacy_test_config(),
    },
)

# BEGIN tests which run on the GPU bots

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_context_lost_metal_passthrough_graphite_tests",
    tests = {
        "context_lost_metal_passthrough_graphite_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_context_lost_passthrough_graphite_tests",
    tests = {
        "context_lost_passthrough_graphite_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_context_lost_passthrough_tests",
    tests = {
        "context_lost_passthrough_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_context_lost_validating_tests",
    tests = {
        "context_lost_validating_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_expected_color_pixel_metal_passthrough_graphite_test",
    tests = {
        "expected_color_pixel_metal_passthrough_graphite_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_expected_color_pixel_passthrough_graphite_test",
    tests = {
        "expected_color_pixel_passthrough_graphite_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_expected_color_pixel_passthrough_test",
    tests = {
        "expected_color_pixel_passthrough_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_expected_color_pixel_validating_test",
    tests = {
        "expected_color_pixel_validating_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_gpu_process_launch_tests",
    tests = {
        "gpu_process_launch_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_hardware_accelerated_feature_tests",
    tests = {
        "hardware_accelerated_feature_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_info_collection_tests",
    tests = {
        "info_collection_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_pixel_skia_gold_metal_passthrough_graphite_test",
    tests = {
        "pixel_skia_gold_metal_passthrough_graphite_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_pixel_skia_gold_passthrough_graphite_test",
    tests = {
        "pixel_skia_gold_passthrough_graphite_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_pixel_skia_gold_passthrough_test",
    tests = {
        "pixel_skia_gold_passthrough_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_pixel_skia_gold_validating_test",
    tests = {
        "pixel_skia_gold_validating_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_screenshot_sync_metal_passthrough_graphite_tests",
    tests = {
        "screenshot_sync_metal_passthrough_graphite_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_screenshot_sync_passthrough_graphite_tests",
    tests = {
        "screenshot_sync_passthrough_graphite_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_screenshot_sync_passthrough_tests",
    tests = {
        "screenshot_sync_passthrough_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_screenshot_sync_validating_tests",
    tests = {
        "screenshot_sync_validating_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_trace_test",
    tests = {
        "trace_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_vulkan_pixel_skia_gold_test",
    tests = {
        "vulkan_pixel_skia_gold_test": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webcodecs_tests",
    tests = {
        "webcodecs_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webgl_conformance_d3d11_passthrough_tests",
    tests = {
        "webgl_conformance_d3d11_passthrough_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webgl_conformance_metal_passthrough_graphite_tests",
    tests = {
        "webgl_conformance_metal_passthrough_graphite_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webgl_conformance_tests",
    tests = {
        "webgl_conformance_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webgl2_conformance_gl_passthrough_tests",
    tests = {
        "webgl2_conformance_gl_passthrough_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webgl2_conformance_metal_passthrough_graphite_tests",
    tests = {
        "webgl2_conformance_metal_passthrough_graphite_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webrtc_tests",
    tests = {
        "webrtc_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "gpu_noop_sleep_telemetry_test",
    tests = {
        # The former GPU-specific generator script contained logic to
        # detect whether the so-called "experimental" GPU bots, which test
        # newer driver versions, were identical to the "stable" versions
        # of the bots, and if so to mirror their configurations. We prefer
        # to keep this new script simpler and to just configure this by
        # hand in waterfalls.pyl.
        "noop_sleep_tests": targets.legacy_test_config(
            mixins = [
                "gpu_integration_test_common_args",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "gpu_webcodecs_metal_passthrough_graphite_telemetry_test",
    tests = {
        "webcodecs_metal_passthrough_graphite_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "gpu_webrtc_metal_passthrough_graphite_telemetry_test",
    tests = {
        "webrtc_metal_passthrough_graphite_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webgl_conformance_gles_passthrough_tests",
    tests = {
        "webgl_conformance_gles_passthrough_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    # TODO(crbug.com/554055689): Remove this thin wrapper and directly use the
    # underlying test once V8 is migrated to use Starlark test specs.
    name = "legacy_webgl_conformance_validating_tests",
    tests = {
        "webgl_conformance_validating_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "gpu_webgl_conformance_swangle_passthrough_representative_telemetry_tests",
    tests = {
        "webgl_conformance_swangle_passthrough_tests": targets.legacy_test_config(
            args = [
                # On dual-GPU devices we want the high-performance GPU to be active
                "--extra-browser-args=--force_high_performance_gpu",
                # We are only interested in running a 'smoketest' to test swangle
                # integration, not the full conformance suite.
                "--test-filter=conformance/rendering/gl-drawelements.html",
            ],
            swarming = targets.swarming(
                shards = 1,
            ),
        ),
    },
)

# END tests which run on the GPU bots

targets.legacy_basic_suite(
    name = "linux_chromeos_lacros_gtests",
    tests = {
        # Chrome OS (Ash) and Lacros only.
        "chromeos_unittests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "linux_chromeos_specific_gtests",
    tests = {
        # Chrome OS only.
        "ash_components_unittests": targets.legacy_test_config(),
        "ash_unittests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 5,
            ),
        ),
        "ash_webui_unittests": targets.legacy_test_config(),
        "aura_unittests": targets.legacy_test_config(),
        "chromeos_components_unittests": targets.legacy_test_config(),
        "exo_unittests": targets.legacy_test_config(),
        "gl_unittests_ozone": targets.legacy_test_config(),
        "keyboard_unittests": targets.legacy_test_config(),
        "mojo_legacy_unittests": targets.legacy_test_config(),
        "mojo_proxy_unittests": targets.legacy_test_config(),
        "ozone_gl_unittests": targets.legacy_test_config(
            args = [
                "--ozone-platform=headless",
            ],
        ),
        "ozone_unittests": targets.legacy_test_config(),
        "ozone_x11_unittests": targets.legacy_test_config(),
        "shell_encryption_unittests": targets.legacy_test_config(),
        "ui_chromeos_unittests": targets.legacy_test_config(),
        "usage_time_limit_unittests": targets.legacy_test_config(
            experiment_percentage = 100,
        ),
        "views_ax_chromeos_browser_tests": targets.legacy_test_config(
            # TODO(crbug.com/325137417): Promote to non-experimental
            # once we're sure we have the capacity.
            experiment_percentage = 10,
        ),
        "wayland_client_perftests": targets.legacy_test_config(),
        "wayland_client_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "linux_flavor_specific_chromium_gtests",
    tests = {
        # Android, Chrome OS and Linux
        "sandbox_linux_unittests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "linux_specific_chromium_isolated_scripts",
    tests = {
        # not_site_per_process_blink_web_tests provides coverage for
        # running Layout Tests without site-per-process.  This is the mode used
        # on Android and Android bots currently do not run the full set of
        # layout tests.  Running in this mode on linux compensates for lack of
        # direct Android coverage.
        "not_site_per_process_blink_web_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 8,
            ),
        ),
        # not_site_per_process_blink_wpt_tests provides coverage for
        # running WPTs without site-per-process.  This is the mode used
        # on Android and Android bots currently do not run the full set of
        # layout tests.  Running in this mode on linux compensates for lack of
        # direct Android coverage.
        "not_site_per_process_blink_wpt_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 2,
            ),
        ),
        "not_site_per_process_headless_shell_wpt_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 11,
            ),
        ),
        "webdriver_wpt_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 2,
            ),
        ),
    },
)

targets.legacy_basic_suite(
    name = "model_validation_tests_light_suite",
    tests = {
        "model_validation_tests_light": targets.legacy_test_config(
            mixins = [
                "has_native_resultdb_integration",
            ],
            args = [
                "--out_dir=.",
            ],
            linux_args = [
                "--use-xvfb",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "model_validation_tests_suite",
    tests = {
        "model_validation_tests": targets.legacy_test_config(
            mixins = [
                "has_native_resultdb_integration",
            ],
            args = [
                "--out_dir=.",
            ],
            linux_args = [
                "--chromedriver",
                "chromedriver",
                "--binary",
                "chrome",
                "--use-xvfb",
            ],
            mac_args = [
                "--chromedriver",
                "chromedriver",
                "--binary",
                "Google Chrome.app/Contents/MacOS/Google Chrome",
            ],
            win_args = [
                "--chromedriver",
                "chromedriver.exe",
                "--binary",
                "Chrome.exe",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "non_android_chromium_gtests",
    tests = {
        "accessibility_unittests": targets.legacy_test_config(),
        "blink_fuzzer_unittests": targets.legacy_test_config(),
        "browser_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 10,
            ),
        ),
        "chrome_app_unittests": targets.legacy_test_config(),
        "chromedriver_unittests": targets.legacy_test_config(),
        "extensions_unittests": targets.legacy_test_config(),
        "filesystem_service_unittests": targets.legacy_test_config(),  # https://crbug.com/862712
        "interactive_ui_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 3,
            ),
        ),
        "message_center_unittests": targets.legacy_test_config(),
        "native_theme_unittests": targets.legacy_test_config(),
        "pdf_unittests": targets.legacy_test_config(),
        "printing_unittests": targets.legacy_test_config(),
        "remoting_unittests": targets.legacy_test_config(),
        "snapshot_unittests": targets.legacy_test_config(),
        "sync_integration_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                shards = 3,
            ),
        ),
        "ui_unittests": targets.legacy_test_config(),
        "views_unittests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "ondevice_api_scrape_tests_suite",
    tests = {
        "ondevice_api_scrape_tests": targets.legacy_test_config(
            mixins = [
                "has_native_resultdb_integration",
            ],
            linux_args = [
                "--chromedriver",
                "chromedriver",
                "--binary",
                "chrome",
                "--no-xvfb",
            ],
            mac_args = [
                "--chromedriver",
                "chromedriver",
                "--binary",
                "Google Chrome.app/Contents/MacOS/Google Chrome",
            ],
            win_args = [
                "--chromedriver",
                "chromedriver.exe",
                "--binary",
                "Chrome.exe",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "ondevice_stability_tests_light_suite",
    tests = {
        "ondevice_stability_tests_light": targets.legacy_test_config(
            mixins = [
                "has_native_resultdb_integration",
            ],
            linux_args = [
                "--no-xvfb",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "ondevice_stability_tests_suite",
    tests = {
        "ondevice_stability_tests": targets.legacy_test_config(
            mixins = [
                "has_native_resultdb_integration",
            ],
            linux_args = [
                "--chromedriver",
                "chromedriver",
                "--binary",
                "chrome",
                "--no-xvfb",
            ],
            mac_args = [
                "--chromedriver",
                "chromedriver",
                "--binary",
                "Google Chrome.app/Contents/MacOS/Google Chrome",
            ],
            win_args = [
                "--chromedriver",
                "chromedriver.exe",
                "--binary",
                "Chrome.exe",
            ],
        ),
        "ondevice_stability_tests_light": targets.legacy_test_config(
            mixins = [
                "has_native_resultdb_integration",
            ],
            linux_args = [
                "--no-xvfb",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "litert_e2e_tests_gpu_suite",
    tests = {
        "litert_e2e_tests_gpu": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "litert_e2e_tests_cpu_suite",
    tests = {
        "litert_e2e_tests_cpu": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "litert_conversation_e2e_tests_gpu_suite",
    tests = {
        "litert_conversation_e2e_tests_gpu": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "litert_conversation_e2e_tests_cpu_suite",
    tests = {
        "litert_conversation_e2e_tests_cpu": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "litert_lm_advanced_main_legacy_tests_cpu_suite",
    tests = {
        "litert_lm_advanced_main_legacy_tests_cpu": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "litert_lm_advanced_main_legacy_tests_gpu_suite",
    tests = {
        "litert_lm_advanced_main_legacy_tests_gpu": targets.legacy_test_config(),
    },
)

_CHROME_AI_WPT_TEST_CONFIG = targets.legacy_test_config(
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
        "chrome_ai_wpt_component_cache",
    ],
    # Hardcoded '--child-processes=1' to enforce sequential execution by default
    # and prevent timeouts. The slower x64 builders are sharded to 8 shards
    # using the 'x64_ai_wpt_shards' mixin to compensate for sequential
    # execution.
    args = [
        "--release",
        "--timeout-multiplier=5",
        "--child-processes=1",
    ],
    mac_args = [
        "--driver-name",
        "Google Chrome",
    ],
    swarming = targets.swarming(
        shards = 4,
    ),
)

_CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG = targets.legacy_test_config(
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
        "chrome_ai_wpt_component_cache",
    ],
    # Hardcoded '--child-processes=1' to enforce sequential execution by default
    # and prevent timeouts. The slower x64 builders are sharded to 8 shards
    # using the 'x64_ai_wpt_shards' mixin to compensate for sequential
    # execution.
    args = [
        "--release",
        "--timeout-multiplier=5",
        "--child-processes=1",
    ],
    # Lower minimum VRAM requirement to 5000 MB for Windows AI WPT runner bots
    # equipped with NVIDIA GeForce GTX 1660 GPUs (which report 5981 MB VRAM,
    # slightly below the default 6000 MB threshold).
    win_args = [
        "--exit-after-n-crashes-or-timeouts=2",
        "--additional-driver-flag=--enable-features=OnDeviceModelGpuAudioInput:on_device_model_audio_input_vram_min/5000",
    ],
    mac_args = [
        "--driver-name",
        "Google Chrome",
    ],
    swarming = targets.swarming(
        shards = 4,
    ),
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_cpu": _CHROME_AI_WPT_TEST_CONFIG,
        "chrome_ai_wpt_tests_manifest_gpu_high_tier": _CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG,
        "chrome_ai_wpt_tests_manifest_gpu_low_tier": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gemma4_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_cpu_gemma4": _CHROME_AI_WPT_TEST_CONFIG,
        "chrome_ai_wpt_tests_manifest_gpu_high_tier_gemma4": _CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG,
        "chrome_ai_wpt_tests_manifest_gpu_low_tier_gemma4": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_cpu_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_cpu": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_cpu_gemma4_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_cpu_gemma4": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gpu_high_tier_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_gpu_high_tier": _CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gpu_high_tier_gemma4_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_gpu_high_tier_gemma4": _CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gpu_low_tier_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_gpu_low_tier": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gpu_low_tier_gemma4_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_gpu_low_tier_gemma4": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_conversation_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_cpu_conversation": _CHROME_AI_WPT_TEST_CONFIG,
        "chrome_ai_wpt_tests_manifest_gpu_high_tier_conversation": _CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG,
        "chrome_ai_wpt_tests_manifest_gpu_low_tier_conversation": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_cpu_conversation_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_cpu_conversation": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gpu_high_tier_conversation_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_gpu_high_tier_conversation": _CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gpu_low_tier_conversation_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_gpu_low_tier_conversation": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gemma4_conversation_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_cpu_gemma4_conversation": _CHROME_AI_WPT_TEST_CONFIG,
        "chrome_ai_wpt_tests_manifest_gpu_high_tier_gemma4_conversation": _CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG,
        "chrome_ai_wpt_tests_manifest_gpu_low_tier_gemma4_conversation": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_cpu_gemma4_conversation_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_cpu_gemma4_conversation": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gpu_high_tier_gemma4_conversation_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_gpu_high_tier_gemma4_conversation": _CHROME_AI_WPT_GPU_HIGH_TIER_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "chrome_ai_wpt_tests_manifest_gpu_low_tier_gemma4_conversation_suite",
    tests = {
        "chrome_ai_wpt_tests_manifest_gpu_low_tier_gemma4_conversation": _CHROME_AI_WPT_TEST_CONFIG,
    },
)

targets.legacy_basic_suite(
    name = "optimization_guide_cros_gtests",
    tests = {
        "optimization_guide_browser_tests": targets.legacy_test_config(),
    },
)

targets.legacy_basic_suite(
    name = "optimization_guide_ios_unittests",
    tests = {
        "optimization_guide_unittests": targets.legacy_test_config(),
        "optimization_guide_gpu_unittests": targets.legacy_test_config(
            args = [
                "--ui-test-action-timeout=30000",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "optimization_guide_nogpu_gtests",
    tests = {
        "chrome_ml_unittests": targets.legacy_test_config(
            linux_args = [
                "--use-xvfb",
            ],
        ),
        "optimization_guide_unittests": targets.legacy_test_config(
            linux_args = [
                "--use-xvfb",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "optimization_guide_gpu_gtests",
    tests = {
        "optimization_guide_gpu_unittests": targets.legacy_test_config(
            args = [
                "--ui-test-action-timeout=30000",
            ],
            linux_args = [
                "--use-xvfb",
            ],
        ),
        "optimization_guide_services_unittests": targets.legacy_test_config(
            args = [
                "--ui-test-action-timeout=30000",
            ],
            linux_args = [
                "--no-xvfb",
            ],
        ),
    },
)

# TODO: crbug.com/433525769 - When builders using this suite are all migrated to
# starlark, this should be combined with optimization_guide_gpu_gtests.
targets.legacy_basic_suite(
    name = "optimization_guide_gpu_isolated_scripts",
    tests = {
        "blink_wpt_tests": targets.legacy_test_config(
            args = [
                # Ensure that the platform-specific backends are disabled so
                # that TFLite is used.
                "--additional-driver-flag=--disable-features=WebNNCoreML,WebNNDirectML,WebNNOnnxRuntime",
                # Enable Vulkan and prefer the discrete GPU so Dawn WebGPU
                # exposes the hardware NVIDIA Vulkan adapter on Linux X11 for
                # in-renderer LiteRT GPU execution.
                "--additional-driver-flag=--enable-features=Vulkan",
                "--additional-driver-flag=--use-webgpu-power-preference=default-high-performance",
                "--ignore-default-expectations",
                "--additional-expectations=../../third_party/blink/web_tests/OptimizationGuideExpectations",
                "--test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/optimization_guide.filter",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "translatekit_script_tests",
    tests = {
        "chrome_wpt_tests": targets.legacy_test_config(
            args = [
                "-t",
                "Release",
                "external/wpt/ai/translator",
            ],
        ),
    },
)

targets.legacy_basic_suite(
    name = "webrtc_chromium_wpt_tests",
    tests = {
        "blink_wpt_tests": targets.legacy_test_config(
            args = [
                "-t",
                "Release",
                "external/wpt/webrtc",
                "external/wpt/webrtc-encoded-transform",
                "external/wpt/webrtc-extensions",
                "external/wpt/webrtc-priority",
                "external/wpt/webrtc-stats",
                "external/wpt/webrtc-svc",
            ],
        ),
        "headless_shell_wpt_tests": targets.legacy_test_config(
            args = [
                "-t",
                "Release",
                "external/wpt/webrtc",
                "external/wpt/webrtc-encoded-transform",
                "external/wpt/webrtc-extensions",
                "external/wpt/webrtc-priority",
                "external/wpt/webrtc-stats",
                "external/wpt/webrtc-svc",
            ],
            swarming = targets.swarming(
                shards = 4,
            ),
        ),
    },
)

targets.legacy_basic_suite(
    name = "win_specific_isolated_scripts",
    tests = {
        "mini_installer_tests": targets.legacy_test_config(
            swarming = targets.swarming(
                dimensions = {
                    "integrity": "high",
                },
            ),
        ),
        "polymer_tools_python_unittests": targets.legacy_test_config(
            experiment_percentage = 0,
        ),
    },
)
