# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Test declarations

Tests define a target to be built and executed on a builder. Tests can
be referenced by a suite or bundle to include the test in the
suite/bundle. Tests also define a bundle containing just the test
itself, so they can be used wherever a bundle is expected.
"""

load("@chromium-luci//targets.star", "targets")

targets.tests.gtest_test(
    name = "absl_hardening_tests",
)

targets.tests.gtest_test(
    name = "accessibility_content_browsertests",
    args = [
        "--gtest_filter=*All/DumpAccessibility*/fuchsia*",
    ],
    binary = "content_browsertests",
)

targets.tests.gtest_test(
    name = "accessibility_unittests",
)

targets.tests.isolated_script_test(
    name = "android_chrome_wpt_tests",
    args = [
        "--skipped",
        "always",
        "--test-type",
        "testharness",
        "reftest",
        "crashtest",
        "print-reftest",
    ],
    binary = "chrome_public_wpt",
)

targets.tests.isolated_script_test(
    name = "android_webdriver_wpt_tests",
    args = [
        "--skipped",
        "always",
        "--test-type",
        "wdspec",
        "--timeout-multiplier=4",
    ],
    binary = "chrome_public_wpt",
)

targets.tests.gtest_test(
    name = "android_browsertests",
)

targets.tests.gtest_test(
    name = "accessibility_unittests_no_field_trial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "accessibility_unittests",
)

targets.tests.gtest_test(
    name = "android_browsertests_no_fieldtrial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "android_browsertests",
)

targets.tests.gtest_test(
    name = "android_sync_integration_tests",
)

targets.tests.gpu_telemetry_test(
    name = "android_webview_pixel_skia_gold_test",
    is_android_webview = True,
    telemetry_test_name = "pixel",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_integration_test_common_args",
        "gpu_integration_test_pixel_args",
    ],
    module_scheme = "flat",
)

targets.tests.isolated_script_test(
    name = "android_webview_junit_tests",
)

targets.tests.gtest_test(
    name = "android_webview_unittests",
)

targets.tests.gtest_test(
    name = "angle_deqp_egl_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles2_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles31_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles3_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_khr_gles2_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_khr_gles3_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_khr_gles31_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles3_rotate180_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles3_rotate270_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles3_rotate90_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles31_rotate180_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles31_rotate270_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_deqp_gles31_rotate90_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_end2end_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "angle_unittests",
    mixins = [
        "android_extra_verbosity",
        "gpu_gtest_common_args",
        "no_xvfb_for_real_hardware",
        "use_isolated_scripts_api",
    ],
)

targets.tests.gtest_test(
    name = "angle_white_box_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "ash_components_unittests",
)

targets.tests.gtest_test(
    name = "ash_webui_unittests",
)

targets.tests.gtest_test(
    name = "ash_unittests",
)

targets.tests.gtest_test(
    name = "ash_pixeltests",
    mixins = [
        "skia_gold_test",
        "skia_gold_test_on_linux_gce",
    ],
    args = [
        "--enable-pixel-output-in-tests",
    ],
)

targets.tests.gtest_test(
    name = "aura_unittests",
)

targets.tests.isolated_script_test(
    name = "base_junit_tests",
)

targets.tests.gtest_test(
    name = "base_unittests",
)

targets.tests.gtest_test(
    name = "base_unittests_android_death_tests",
)

targets.tests.gtest_test(
    name = "bf_cache_android_browsertests",
    args = [
        "--disable-features=BackForwardCache",
    ],
    binary = "android_browsertests",
)

targets.tests.gtest_test(
    name = "bf_cache_content_browsertests",
    args = [
        "--disable-features=BackForwardCache",
    ],
    binary = "content_browsertests",
)

targets.tests.gtest_test(
    name = "bf_cache_browser_tests",
    args = [
        "--disable-features=BackForwardCache",
    ],
    binary = "browser_tests",
)

targets.tests.gtest_test(
    name = "blink_common_unittests",
)

targets.tests.gtest_test(
    name = "blink_fuzzer_unittests",
)

targets.tests.gtest_test(
    name = "blink_heap_unittests",
)

targets.tests.gtest_test(
    name = "blink_platform_unittests",
    mixins = [
        "skia_gold_test",
    ],
)

targets.tests.isolated_script_test(
    name = "blink_python_tests",
)

targets.tests.isolated_script_test(
    name = "blink_pytype",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.gtest_test(
    name = "blink_unittests",
)

targets.tests.isolated_script_test(
    name = "blink_web_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
    ],
)

targets.tests.isolated_script_test(
    name = "blink_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
    ],
)

targets.tests.gtest_test(
    name = "boringssl_crypto_tests",
)

targets.tests.gtest_test(
    name = "boringssl_ssl_tests",
)

targets.tests.isolated_script_test(
    name = "brfetch_blink_web_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=background-resource-fetch",
        "--skipped=always",
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
    ],
    binary = "blink_web_tests",
)

targets.tests.isolated_script_test(
    name = "brfetch_blink_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=background-resource-fetch",
        "--skipped=always",
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
    ],
    binary = "blink_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "brfetch_headless_shell_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=background-resource-fetch",
        "--skipped=always",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/chrome.filter",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/content_shell.filter",
    ],
    binary = "headless_shell_wpt",
)

targets.tests.gtest_test(
    name = "browser_tests",
)

targets.tests.gtest_test(
    name = "browser_tests_functional",
    args = [
        "--test-launcher-filter-file=../../testing/buildbot/filters/webrtc_functional.browser_tests.filter",
        "--test-launcher-jobs=1",
    ],
    binary = "browser_tests",
)

targets.tests.gtest_test(
    name = "browser_tests_network_sandbox",
    args = [
        "--enable-features=NetworkServiceSandbox",
    ],
    binary = "browser_tests",
)

targets.tests.gtest_test(
    name = "browser_tests_no_field_trial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "browser_tests",
)

targets.tests.isolated_script_test(
    name = "build_junit_tests",
)

targets.tests.gtest_test(
    name = "capture_unittests",
)

targets.tests.gtest_test(
    name = "cast_runner_browsertests",
)

targets.tests.gtest_test(
    name = "cast_runner_integration_tests",
)

targets.tests.gtest_test(
    name = "cast_runner_unittests",
)

targets.tests.junit_test(
    name = "cast_base_junit_tests",
    label = "//chromecast/base:cast_base_junit_tests",
    # All references have been moved to starlark
    skip_usage_check = True,
)

# TODO(issues.chromium.org/1516671): Eliminate cast_* suites that are no longer
# needed.

targets.tests.gtest_test(
    name = "cast_android_cma_backend_unittests",
)

targets.tests.gtest_test(
    name = "cast_audio_backend_unittests",
)

targets.tests.gtest_test(
    name = "cast_base_unittests",
)

targets.tests.gtest_test(
    name = "cast_cast_core_unittests",
)

targets.tests.gtest_test(
    name = "cast_crash_unittests",
)

targets.tests.gtest_test(
    name = "cast_display_settings_unittests",
)

targets.tests.gtest_test(
    name = "cast_graphics_unittests",
)

targets.tests.gtest_test(
    name = "cast_media_unittests",
)

targets.tests.gtest_test(
    name = "cast_shell_browsertests",
)

targets.tests.gtest_test(
    name = "cast_shell_unittests",
)

targets.tests.gtest_test(
    name = "cast_streaming_unittests",
)

targets.tests.junit_test(
    name = "cast_shell_junit_tests",
    label = "//chromecast/browser/android:cast_shell_junit_tests",
    # All references have been moved to starlark
    skip_usage_check = True,
)

targets.tests.gtest_test(
    name = "cast_unittests",
)

targets.tests.gtest_test(
    name = "cc_unittests",
)

targets.tests.script_test(
    name = "check_network_annotations",
    script = "check_network_annotations.py",
    module_scheme = "single",
)

targets.tests.script_test(
    name = "check_static_initializers",
    script = "check_static_initializers.py",
    module_scheme = "single",
)

targets.tests.script_test(
    name = "checkbins",
    script = "checkbins.py",
    module_scheme = "single",
)

targets.tests.script_test(
    name = "checkdeps",
    script = "checkdeps.py",
    module_scheme = "single",
)

targets.tests.script_test(
    name = "checkperms",
    script = "checkperms.py",
    module_scheme = "single",
)

targets.tests.gtest_test(
    name = "chrome_all_tast_tests",
)

targets.tests.gtest_test(
    name = "chrome_app_unittests",
)

targets.tests.gtest_test(
    name = "chrome_criticalstaging_tast_tests",
)

targets.tests.gtest_test(
    name = "chrome_disabled_tast_tests",
)

targets.tests.gtest_test(
    name = "chrome_flaky_tast_tests",
)

targets.tests.gtest_test(
    name = "chrome_elf_unittests",
)

targets.tests.isolated_script_test(
    name = "chrome_java_test_pagecontroller_junit_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_junit_tests",
)

targets.tests.gtest_test(
    name = "chrome_ml_unittests",
)

targets.tests.isolated_script_test(
    name = "chrome_private_code_test",
)

targets.tests.gtest_test(
    name = "chrome_public_apk_profile_tests",
    binary = "chrome_public_apk_baseline_profile_generator",
)

targets.tests.gtest_test(
    name = "chrome_public_bundle_smoke_test",
)

targets.tests.gtest_test(
    name = "chrome_public_smoke_test",
)

targets.tests.gtest_test(
    name = "chrome_public_test_apk",
    mixins = [
        "skia_gold_test",
    ],
)

targets.tests.gtest_test(
    name = "chrome_public_test_apk_tablet",
    mixins = [
        "skia_gold_test",
    ],
    args = [
        "--annotation=Restriction=Tablet,Restriction=TabletOrDesktop,ImportantFormFactors=Tablet,ImportantFormFactors=TabletOrDesktop",
    ],
    binary = "chrome_public_test_apk",
)

targets.tests.gtest_test(
    name = "chrome_public_test_apk_desktop",
    mixins = [
        "skia_gold_test",
    ],
    binary = "chrome_public_test_apk",
)

targets.tests.gtest_test(
    name = "chrome_public_test_apk_automotive",
    mixins = [
        "skia_gold_test",
    ],
    args = [
        "--annotation=Restriction=Auto,ImportantFormFactors=Auto",
    ],
    binary = "chrome_public_test_apk",
)

targets.tests.gtest_test(
    name = "chrome_public_test_vr_apk",
)

targets.tests.gtest_test(
    name = "chrome_public_unit_test_apk",
    mixins = [
        "skia_gold_test",
    ],
)

targets.tests.isolated_script_test(
    name = "chrome_public_wpt",
)

targets.tests.isolated_script_test(
    name = "chrome_sizes",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "chromedriver_py_tests",
)

targets.tests.isolated_script_test(
    name = "chromedriver_py_tests_headless_shell",
)

targets.tests.gtest_test(
    name = "chromeos_integration_tests",
)

targets.tests.gtest_test(
    name = "chromeos_js_code_coverage_browser_tests",
    binary = "browser_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/chrome.filter",
    ],
)

targets.tests.isolated_script_test(
    name = "chrome_wpt_tests_headful",
    mixins = [
        "has_native_resultdb_integration",
    ],
    binary = "chrome_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "surface_embed_chrome_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--flag-specific=surface-embed",
        "--no-virtual-tests",
        "--skip-failing-tests",
        "--skip-timeouts",
        # TODO(https://crbug.com/575925048): Revisit wdspec test handling (e.g.,
        # moving to a separate suite or filtering with --test-type).
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/content_shell.filter",
    ],
    binary = "chrome_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "websocket_h3_content_shell_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--enable-websocket-h3",
        "--flag-specific=websocket-h3",
        "--num-retries=3",
        "external/wpt/websockets",
    ],
    binary = "blink_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "websocket_h3_headless_shell_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--enable-websocket-h3",
        "--flag-specific=websocket-h3",
        "--no-virtual-tests",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/content_shell.filter",
        "external/wpt/websockets",
    ],
    binary = "headless_shell_wpt",
)

targets.tests.isolated_script_test(
    name = "headless_shell_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--test-type",
        "testharness",
        "reftest",
        "crashtest",
        "print-reftest",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/chrome.filter",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/content_shell.filter",
    ],
    binary = "headless_shell_wpt",
)

targets.tests.isolated_script_test(
    name = "headless_shell_wpt_tests_inverted",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/content_shell.filter",
    ],
    binary = "headless_shell_wpt",
)

targets.tests.isolated_script_test(
    name = "headless_shell_wpt_tests_tracing",
    mixins = [
        "has_native_resultdb_integration",
        "web-test-coverage",
    ],
    args = [
        "--test-type",
        "testharness",
        "reftest",
        "crashtest",
        "print-reftest",
        "--enable-per-test-tracing=blink*",
    ],
    binary = "headless_shell_wpt",
)

targets.tests.gtest_test(
    name = "highway_tests",
)

targets.tests.gtest_test(
    name = "openscreen_unittests",
)

targets.tests.isolated_script_test(
    name = "chromedriver_replay_unittests",
)

targets.tests.gtest_test(
    name = "chromedriver_unittests",
)

targets.tests.gtest_test(
    name = "chromeos_components_unittests",
)

targets.tests.gtest_test(
    name = "chromeos_unittests",
)

targets.tests.gtest_test(
    name = "components_browsertests",
)

targets.tests.gtest_test(
    name = "components_browsertests_network_sandbox",
    args = [
        "--enable-features=NetworkServiceSandbox",
    ],
    binary = "components_browsertests",
)

targets.tests.gtest_test(
    name = "components_browsertests_no_field_trial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "components_browsertests",
)

targets.tests.isolated_script_test(
    name = "components_junit_tests",
)

targets.tests.isolated_script_test(
    name = "components_perftests",
)

targets.tests.gtest_test(
    name = "components_unittests",
)

targets.tests.isolated_script_test(
    name = "component_storage_test",
)

targets.tests.gtest_test(
    name = "compositor_unittests",
)

targets.tests.gtest_test(
    name = "content_browsertests",
)

targets.tests.gtest_test(
    name = "content_browsertests_network_sandbox",
    args = [
        "--enable-features=NetworkServiceSandbox",
    ],
    binary = "content_browsertests",
)

# These run a few tests on fake webcams. They need to run sequentially,
# otherwise tests may interfere with each other.
targets.tests.gtest_test(
    name = "content_browsertests_sequential",
    args = [
        "--gtest_filter=UsingRealWebcam*",
        "--test-launcher-jobs=1",
    ],
    binary = "content_browsertests",
)

targets.tests.gtest_test(
    name = "content_browsertests_stress",
    args = [
        "--gtest_filter=WebRtc*:-UsingRealWebcam*",
        "--ui-test-action-max-timeout=110000",
        "--test-launcher-timeout=120000",
    ],
    binary = "content_browsertests",
)

# WebRtc browser tests contend for the audio/video capture device; under
# parallel load capture-start can starve and getUserMedia times out. Run them
# serially, like content_browsertests_sequential.
targets.tests.gtest_test(
    name = "content_browsertests_webrtc_sequential",
    args = [
        "--gtest_filter=WebRtc*",
        "--test-launcher-jobs=1",
    ],
    binary = "content_browsertests",
)

targets.tests.gtest_test(
    name = "content_browsertests_no_field_trial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "content_browsertests",
)

targets.tests.gtest_test(
    name = "content_browsertests_with_emulator_network",
    mixins = [
        "emulator-enable-network",
    ],
    args = [
        # These are integration tests for network change, they need to run
        # on an emulator with network enabled
        "--gtest_filter=QuicConnectionMigrationTest.*",
    ],
    binary = "content_browsertests",
)

targets.tests.isolated_script_test(
    name = "content_junit_tests",
)

targets.tests.isolated_script_test(
    name = "content_shell_crash_test",
)

targets.tests.isolated_script_test(
    name = "content_shell_freeze_test",
)

targets.tests.gtest_test(
    name = "content_shell_test_apk",
)

targets.tests.gtest_test(
    name = "content_unittests",
)

targets.tests.gpu_telemetry_test(
    name = "context_lost_metal_passthrough_graphite_tests",
    telemetry_test_name = "context_lost",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_metal",
        "gpu_force_skia_graphite",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "context_lost_passthrough_tests",
    telemetry_test_name = "context_lost",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "context_lost_passthrough_ganesh_tests",
    telemetry_test_name = "context_lost",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_ganesh",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "context_lost_passthrough_graphite_tests",
    telemetry_test_name = "context_lost",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_graphite",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "context_lost_validating_tests",
    telemetry_test_name = "context_lost",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gtest_test(
    name = "crashpad_tests",
)

targets.tests.isolated_script_test(
    name = "cronet_python_unittests",
)

targets.tests.gtest_test(
    name = "cronet_sample_test_apk",
)

targets.tests.isolated_script_test(
    name = "cronet_sizes",
)

targets.tests.gtest_test(
    name = "cronet_smoketests_apk",
)

targets.tests.gtest_test(
    name = "cronet_smoketests_missing_native_library_instrumentation_apk",
)

targets.tests.gtest_test(
    name = "cronet_smoketests_platform_only_instrumentation_apk",
)

targets.tests.gtest_test(
    name = "cronet_test_instrumentation_apk",
)

targets.tests.gtest_test(
    name = "cronet_unittests_android",
)

targets.tests.isolated_script_test(
    name = "crossbench_smoketests",
)

targets.tests.gtest_test(
    name = "crypto_unittests",
)

targets.tests.isolated_script_test(
    name = "dawn_perf_tests",
    args = [
        # Tell the tests to only run one step for faster iteration.
        "--override-steps=1",
        "--gtest-benchmark-name=dawn_perf_tests",
        "-v",
    ],
)

targets.tests.gtest_test(
    name = "dbus_unittests",
)

targets.tests.gtest_test(
    name = "delayloads_unittests",
)

targets.tests.isolated_script_test(
    name = "device_junit_tests",
)

targets.tests.gtest_test(
    name = "device_unittests",
)

targets.tests.gtest_test(
    name = "device_realtarget_browsertests",
)

targets.tests.isolated_script_test(
    name = "devtools_api_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.gtest_test(
    name = "devtools_browser_tests",
    args = [
        "--gtest_filter=*DevTools*",
    ],
    binary = "browser_tests",
)

targets.tests.isolated_script_test(
    name = "devtools_e2e_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "devtools_for_agents_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "devtools_node_unit_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "devtools_script_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "devtools_unit_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.gtest_test(
    name = "disk_usage_tast_test",
)

targets.tests.gtest_test(
    name = "display_unittests",
)

targets.tests.gtest_test(
    name = "elevation_service_unittests",
)

targets.tests.gtest_test(
    name = "enterprise_companion_integration_tests",
)

targets.tests.gtest_test(
    name = "enterprise_companion_tests",
)

targets.tests.gtest_test(
    name = "env_chromium_unittests",
)

targets.tests.gtest_test(
    name = "events_unittests",
)

targets.tests.gtest_test(
    name = "exo_unittests",
)

targets.tests.gpu_telemetry_test(
    name = "expected_color_pixel_metal_passthrough_graphite_test",
    telemetry_test_name = "expected_color",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_metal",
        "gpu_force_skia_graphite",
        "gpu_integration_test_expected_color_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "expected_color_pixel_passthrough_ganesh_test",
    telemetry_test_name = "expected_color",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_ganesh",
        "gpu_integration_test_pixel_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "expected_color_pixel_passthrough_graphite_test",
    telemetry_test_name = "expected_color",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_graphite",
        "gpu_integration_test_expected_color_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "expected_color_pixel_passthrough_test",
    telemetry_test_name = "expected_color",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_integration_test_expected_color_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "expected_color_pixel_validating_test",
    telemetry_test_name = "expected_color",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_integration_test_expected_color_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gtest_test(
    name = "extensions_unittests",
)

targets.tests.gtest_test(
    name = "fake_libva_driver_unittest",
    args = [
        "--env-var",
        "LIBVA_DRIVERS_PATH",
        "./",
        "--env-var",
        "LIBVA_DRIVER_NAME",
        "libfake",
    ],
)

targets.tests.gtest_test(
    name = "video_decode_accelerator_tests_fake_vaapi_vp9",
    args = [
        "--env-var",
        "LIBVA_DRIVERS_PATH",
        "./",
        "--env-var",
        "LIBVA_DRIVER_NAME",
        "libfake",
        "../../media/test/data/test-25fps.vp9",
        "../../media/test/data/test-25fps.vp9.json",
    ],
    binary = "video_decode_accelerator_tests",
)

targets.tests.gtest_test(
    name = "video_decode_accelerator_tests_fake_vaapi_vp8",
    args = [
        "--env-var",
        "LIBVA_DRIVERS_PATH",
        "./",
        "--env-var",
        "LIBVA_DRIVER_NAME",
        "libfake",
        "../../media/test/data/test-25fps.vp8",
        "../../media/test/data/test-25fps.vp8.json",
    ],
    binary = "video_decode_accelerator_tests",
)

targets.tests.gtest_test(
    name = "video_decode_accelerator_tests_fake_vaapi_av1",
    args = [
        "--env-var",
        "LIBVA_DRIVERS_PATH",
        "./",
        "--env-var",
        "LIBVA_DRIVER_NAME",
        "libfake",
        "../../media/test/data/av1-1-b8-02-allintra.ivf",
        "../../media/test/data/av1-1-b8-02-allintra.ivf.json",
    ],
    binary = "video_decode_accelerator_tests",
)

targets.tests.gtest_test(
    name = "video_decode_accelerator_tests_v4l2_vp8",
    args = [
        "--as-root",
        "--validator_type=none",
        "../../media/test/data/test-25fps.vp8",
        "../../media/test/data/test-25fps.vp8.json",
    ],
    binary = "video_decode_accelerator_tests",
)

targets.tests.gtest_test(
    name = "video_decode_accelerator_tests_v4l2_vp9",
    args = [
        "--as-root",
        "--validator_type=none",
        "../../media/test/data/test-25fps.vp9",
        "../../media/test/data/test-25fps.vp9.json",
    ],
    binary = "video_decode_accelerator_tests",
)

targets.tests.gtest_test(
    name = "video_encode_accelerator_tests",
)

targets.tests.gtest_test(
    name = "filesystem_service_unittests",
)

targets.tests.isolated_script_test(
    name = "flatbuffers_unittests",
)

targets.tests.isolated_script_test(
    name = "fuchsia_pytype",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "fuchsia_sizes",
)

targets.tests.gtest_test(
    name = "gcm_unit_tests",
)

targets.tests.gtest_test(
    name = "gcp_unittests",
)

targets.tests.gtest_test(
    name = "gfx_unittests",
)

targets.tests.gtest_test(
    name = "gin_unittests",
)

targets.tests.gtest_test(
    name = "gl_tests_passthrough",
    mixins = [
        "gpu_gtest_common_args",
        targets.mixin(
            chromeos_args = [
                "--stop-ui",
                targets.magic_args.CROS_GTEST_FILTER_FILE,
            ],
            desktop_args = [
                "--use-gpu-in-tests",
            ],
        ),
        "no_xvfb_for_real_hardware",
    ],
    args = [
        "--use-cmd-decoder=passthrough",
        "--use-gl=angle",
    ],
    binary = "gl_tests",
)

targets.tests.gtest_test(
    name = "gl_tests_validating",
    mixins = [
        "gpu_gtest_common_args",
        targets.mixin(
            chromeos_args = [
                "--stop-ui",
                targets.magic_args.CROS_GTEST_FILTER_FILE,
            ],
            desktop_args = [
                "--use-gpu-in-tests",
            ],
        ),
        "no_xvfb_for_real_hardware",
    ],
    args = [
        "--use-cmd-decoder=validating",
    ],
    binary = "gl_tests",
)

targets.tests.gtest_test(
    name = "gl_unittests",
    mixins = [
        "gpu_gtest_common_args",
        targets.mixin(
            chromeos_args = [
                "--stop-ui",
                "--test-launcher-filter-file=../../testing/buildbot/filters/chromeos.gl_unittests.filter",
            ],
            desktop_args = [
                "--use-gpu-in-tests",
            ],
        ),
        "no_xvfb_for_real_hardware",
        "skia_gold_test",
    ],
)

targets.tests.gtest_test(
    name = "gl_unittests_ozone",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.gtest_test(
    name = "mappable_buffer_tests",
    mixins = [
        "gpu_gtest_common_args",
    ],
    binary = "gpu_unittests",
)

targets.tests.isolated_script_test(
    name = "gold_common_pytype",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.gtest_test(
    name = "google_apis_unittests",
)

targets.tests.gtest_test(
    name = "dawn_end2end_implicit_device_sync_tests",
    mixins = [
        "dawn_end2end_gpu_test",
    ],
    args = [
        "--enable-implicit-device-sync",
    ],
    binary = "dawn_end2end_tests",
)

targets.tests.gtest_test(
    name = "dawn_end2end_no_dxc_tests",
    mixins = [
        "dawn_end2end_gpu_test",
    ],
    args = [
        "--disable-toggles=use_dxc",
    ],
    binary = "dawn_end2end_tests",
)

targets.tests.gtest_test(
    name = "dawn_end2end_no_dxc_validation_layers_tests",
    mixins = [
        "dawn_end2end_gpu_test",
    ],
    args = [
        "--disable-toggles=use_dxc",
        "--enable-backend-validation",
    ],
    binary = "dawn_end2end_tests",
)

targets.tests.gtest_test(
    name = "dawn_end2end_skip_validation_tests",
    mixins = [
        "dawn_end2end_gpu_test",
    ],
    args = [
        "--enable-toggles=skip_validation",
    ],
    binary = "dawn_end2end_tests",
)

targets.tests.gtest_test(
    name = "dawn_end2end_tests",
    mixins = [
        "dawn_end2end_gpu_test",
    ],
)

targets.tests.gtest_test(
    name = "dawn_end2end_validation_layers_tests",
    mixins = [
        "dawn_end2end_gpu_test",
    ],
    args = [
        "--enable-backend-validation",
    ],
    binary = "dawn_end2end_tests",
)

targets.tests.gtest_test(
    name = "dawn_end2end_wire_tests",
    mixins = [
        "dawn_end2end_gpu_test",
    ],
    args = [
        "--use-wire",
    ],
    binary = "dawn_end2end_tests",
)

targets.tests.gtest_test(
    name = "elevated_tracing_service_unittests",
)

targets.tests.gtest_test(
    name = "fuzzing_unittests",
)

targets.tests.gpu_telemetry_test(
    name = "gpu_process_launch_tests",
    telemetry_test_name = "gpu_process",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.isolated_script_test(
    name = "gpu_pytype",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.gtest_test(
    name = "gpu_unittests",
    mixins = [
        "gpu_gtest_common_args",
    ],
)

targets.tests.isolated_script_test(
    name = "grit_python_unittests",
)

targets.tests.gtest_test(
    name = "gwp_asan_unittests",
)

targets.tests.gpu_telemetry_test(
    name = "hardware_accelerated_feature_tests",
    telemetry_test_name = "hardware_accelerated_feature",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gtest_test(
    name = "headless_browsertests",
)

targets.tests.gtest_test(
    name = "headless_unittests",
)

targets.tests.isolated_script_test(
    name = "high_dpi_blink_web_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=highdpi",
        "--skipped=always",
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
    ],
    binary = "blink_web_tests",
)

targets.tests.isolated_script_test(
    name = "high_dpi_blink_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=highdpi",
        "--skipped=always",
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
    ],
    binary = "blink_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "high_dpi_headless_shell_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=highdpi",
        "--skipped=always",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/chrome.filter",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/content_shell.filter",
    ],
    binary = "headless_shell_wpt",
)

targets.tests.gpu_telemetry_test(
    name = "info_collection_tests",
    telemetry_test_name = "info_collection",
    mixins = [
        "gpu_integration_test_common_args",
        "has_native_resultdb_integration",
    ],
    args = [
        targets.magic_args.GPU_EXPECTED_VENDOR_ID,
        targets.magic_args.GPU_EXPECTED_DEVICE_ID,
        # On dual-GPU devices we want the high-performance GPU to be active
        "--extra-browser-args=--force_high_performance_gpu",
    ],
    module_scheme = "flat",
)

targets.tests.gtest_test(
    name = "install_static_unittests",
)

targets.tests.gtest_test(
    name = "installer_util_unittests",
)

targets.tests.gtest_test(
    name = "interactive_ui_tests",
)

targets.tests.gtest_test(
    name = "interactive_ui_tests_network_sandbox",
    args = [
        "--enable-features=NetworkServiceSandbox",
    ],
    binary = "interactive_ui_tests",
)

targets.tests.gtest_test(
    name = "interactive_ui_tests_no_field_trial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "interactive_ui_tests",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_unittests",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_all_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_bookmarks_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_integration_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_settings_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_perf_benchmarks_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_signin_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_smoke_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_ui_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_chrome_web_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_crash_xcuitests_module",
)

targets.tests.isolated_script_test(
    name = "ios_components_unittests",
)

targets.tests.isolated_script_test(
    name = "ios_credential_provider_extension_unittests",
)

targets.tests.isolated_script_test(
    name = "ios_net_unittests",
)

targets.tests.isolated_script_test(
    name = "ios_testing_unittests",
)

targets.tests.isolated_script_test(
    name = "ios_web_content_unittests",
)

targets.tests.isolated_script_test(
    name = "ios_web_inttests",
)

targets.tests.isolated_script_test(
    name = "ios_web_shell_eg2tests_module",
)

targets.tests.isolated_script_test(
    name = "ios_web_unittests",
)

targets.tests.isolated_script_test(
    name = "ios_web_view_inttests",
)

targets.tests.isolated_script_test(
    name = "ios_web_view_unittests",
)

targets.tests.gtest_test(
    name = "ipc_tests",
)

targets.tests.gtest_test(
    name = "js_code_coverage_browser_tests",
    binary = "browser_tests",
)

targets.tests.isolated_script_test(
    name = "junit_unit_tests",
)

targets.tests.junit_test(
    name = "keyboard_accessory_junit_tests",
    label = "//chrome/android/features/keyboard_accessory:keyboard_accessory_junit_tests",
    # All references have been moved to starlark
    skip_usage_check = True,
)

targets.tests.gtest_test(
    name = "keyboard_unittests",
)

targets.tests.gtest_test(
    name = "layer_list_mode_cc_unittests",
    args = [
        "--test-launcher-filter-file=../../testing/buildbot/filters/layer_list_mode.cc_unittests.filter",
        "--enable-features=UseLayerListsByDefault",
    ],
    binary = "cc_unittests",
)

targets.tests.gtest_test(
    name = "latency_unittests",
)

targets.tests.gtest_test(
    name = "leveldb_unittests",
)

targets.tests.gtest_test(
    name = "libjingle_xmpp_unittests",
)

targets.tests.gtest_test(
    name = "liburlpattern_unittests",
)

targets.tests.isolated_script_test(
    name = "mac_signing_tests",
)

targets.tests.isolated_script_test(
    name = "media_base_junit_tests",
)

targets.tests.gtest_test(
    name = "media_foundation_browser_tests",
    args = [
        "--gtest_filter=MediaFoundationEncryptedMediaTest*",
    ],
    binary = "browser_tests",
)

targets.tests.gtest_test(
    name = "media_unittests",
)

targets.tests.gtest_test(
    name = "media_remoting_unittests",
)

targets.tests.gtest_test(
    name = "media_unittests_skia_graphite_dawn",
    args = [
        "--test-launcher-bot-mode",
        "--enable-skia-graphite",
        "--use-gpu-in-tests",
    ],
    binary = "media_unittests",
)

targets.tests.isolated_script_test(
    name = "memory.leak_detection",
    args = [
        "--pageset-repeat=1",
        "--test-shard-map-filename=linux_leak_detection_shard_map.json",
        "--upload-results",
        "--output-format=histograms",
        "--browser=release",
        "--xvfb",
    ],
    binary = "performance_test_suite",
)

targets.tests.script_test(
    name = "metrics_python_tests",
    script = "metrics_python_tests.py",
    module_scheme = "pyunit",
)

targets.tests.gtest_test(
    name = "message_center_unittests",
)

targets.tests.gtest_test(
    name = "midi_unittests",
)

targets.tests.isolated_script_test(
    name = "mini_installer_tests",
)

targets.tests.gtest_test(
    name = "minidump_uploader_test",
)

targets.tests.gtest_test(
    name = "mirroring_unittests",
)

targets.tests.isolated_script_test(
    name = "model_validation_tests",
)

targets.tests.isolated_script_test(
    name = "model_validation_tests_light",
)

targets.tests.isolated_script_test(
    name = "module_installer_junit_tests",
)

targets.tests.gtest_test(
    name = "mojo_legacy_unittests",
)

targets.tests.gtest_test(
    name = "mojo_proxy_unittests",
)

targets.tests.isolated_script_test(
    name = "mojo_python_unittests",
)

targets.tests.gtest_test(
    name = "mojo_test_apk",
)

targets.tests.gtest_test(
    name = "mojo_unittests",
)

targets.tests.gtest_test(
    name = "chrome_public_test_ar_apk",
)

targets.tests.gtest_test(
    name = "multiscreen_interactive_ui_tests",
    binary = "interactive_ui_tests",
)

targets.tests.isolated_script_test(
    name = "build_rust_tests",
)

targets.tests.gtest_test(
    name = "native_theme_unittests",
)

targets.tests.isolated_script_test(
    name = "net_junit_tests",
)

targets.tests.gtest_test(
    name = "net_unittests",
)

targets.tests.gtest_test(
    name = "network_service_web_request_proxy_browser_tests",
    args = [
        "--enable-features=ForceWebRequestProxyForTest",
    ],
    binary = "browser_tests",
)

targets.tests.gpu_telemetry_test(
    name = "noop_sleep_tests",
    telemetry_test_name = "noop_sleep",
    module_scheme = "flat",
)

targets.tests.isolated_script_test(
    name = "not_site_per_process_blink_web_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=disable-site-isolation-trials",
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
    ],
    binary = "blink_web_tests",
)

targets.tests.isolated_script_test(
    name = "not_site_per_process_blink_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=disable-site-isolation-trials",
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
    ],
    binary = "blink_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "not_site_per_process_headless_shell_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        "--flag-specific=disable-site-isolation-trials",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/chrome.filter",
        "--inverted-test-launcher-filter-file=../../third_party/blink/web_tests/TestLists/content_shell.filter",
    ],
    binary = "headless_shell_wpt",
)

targets.tests.gtest_test(
    name = "notification_helper_unittests",
)

targets.tests.isolated_script_test(
    name = "ondevice_api_scrape_tests",
)

targets.tests.isolated_script_test(
    name = "ondevice_stability_tests",
)

targets.tests.isolated_script_test(
    name = "ondevice_stability_tests_light",
)

targets.tests.isolated_script_test(
    name = "litert_e2e_tests_gpu",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--benchmark_binary_dir=./",
        "--backends=gpu",
    ],
    binary = "litert_e2e_tests",
)

targets.tests.isolated_script_test(
    name = "litert_e2e_tests_cpu",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--benchmark_binary_dir=./",
        "--backends=cpu",
    ],
    binary = "litert_e2e_tests",
)

targets.tests.isolated_script_test(
    name = "litert_conversation_e2e_tests_gpu",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--benchmark_binary_dir=./",
        "--backends=gpu",
    ],
    binary = "litert_conversation_e2e_tests",
)

targets.tests.isolated_script_test(
    name = "litert_conversation_e2e_tests_cpu",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--benchmark_binary_dir=./",
        "--backends=cpu",
    ],
    binary = "litert_conversation_e2e_tests",
)

targets.tests.isolated_script_test(
    name = "litert_lm_advanced_main_legacy_tests_cpu",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--benchmark_binary_dir=./",
        "--backends=cpu",
    ],
    binary = "litert_lm_advanced_main_legacy_tests",
)

targets.tests.isolated_script_test(
    name = "litert_lm_advanced_main_legacy_tests_gpu",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--benchmark_binary_dir=./",
        "--backends=gpu_artisan",
    ],
    binary = "litert_lm_advanced_main_legacy_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_gpu_high_tier",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_gpu_high_tier.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_gpu_high_tier_gemma4",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_gpu_high_tier_gemma4.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_gpu_low_tier",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_gpu_low_tier.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_gpu_low_tier_gemma4",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_gpu_low_tier_gemma4.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_cpu",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_cpu.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_cpu_gemma4",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_cpu_gemma4.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_cpu_conversation",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_cpu_conversation.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_gpu_high_tier_conversation",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_gpu_high_tier_conversation.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_gpu_low_tier_conversation",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_gpu_low_tier_conversation.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_cpu_gemma4_conversation",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_cpu_gemma4_conversation.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_gpu_high_tier_gemma4_conversation",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_gpu_high_tier_gemma4_conversation.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.isolated_script_test(
    name = "chrome_ai_wpt_tests_manifest_gpu_low_tier_gemma4_conversation",
    args = [
        "--manifest-test-config=../../components/optimization_guide/internal/testing/configs/manifest_test_config_gpu_low_tier_gemma4_conversation.json",
    ],
    binary = "chrome_ai_wpt_tests",
)

targets.tests.gtest_test(
    name = "oobe_only_browser_tests",
    args = [
        "--test-launcher-filter-file=../../testing/buildbot/filters/chromeos.msan.browser_tests.oobe_positive.filter",
    ],
    binary = "browser_tests",
)

targets.tests.gtest_test(
    name = "optimization_guide_browser_tests",
    args = [
        "--gtest_filter=*OptimizationGuide*:*PageContentAnnotations*",
    ],
    binary = "browser_tests",
)

targets.tests.gtest_test(
    name = "optimization_guide_gpu_unittests",
)

targets.tests.gtest_test(
    name = "optimization_guide_services_unittests",
    args = [
        "--gtest_filter=*WebNN*",
        "--use-gpu-in-tests",
    ],
    binary = "services_unittests",
)

targets.tests.gtest_test(
    name = "optimization_guide_unittests",
)

targets.tests.gtest_test(
    name = "ozone_gl_unittests",
)

targets.tests.gtest_test(
    name = "ozone_unittests",
)

targets.tests.gtest_test(
    name = "ozone_x11_unittests",
)

targets.tests.isolated_script_test(
    name = "paint_preview_junit_tests",
)

targets.tests.isolated_script_test(
    name = "passthrough_command_buffer_perftests",
    binary = "command_buffer_perftests",
)

targets.tests.isolated_script_test(
    name = "password_manager_junit_tests",
)

targets.tests.isolated_script_test(
    name = "one_time_tokens_junit_tests",
)

targets.tests.gtest_test(
    name = "pdf_unittests",
)

targets.tests.isolated_script_test(
    name = "perfetto_diff_tests",
)

targets.tests.gtest_test(
    name = "perfetto_unittests",
)

targets.tests.isolated_script_test(
    name = "performance_test_suite",
)

targets.tests.gtest_test(
    name = "pixel_browser_tests",
    mixins = [
        "skia_gold_test",
    ],
    args = [
        "--browser-ui-tests-verify-pixels",
        "--enable-pixel-output-in-tests",
        "--test-launcher-filter-file=../../testing/buildbot/filters/pixel_tests.filter",
        "--test-launcher-jobs=1",
    ],
    binary = "browser_tests",
)

targets.tests.gtest_test(
    name = "pixel_interactive_ui_tests",
    mixins = [
        "skia_gold_test",
    ],
    args = [
        "--browser-ui-tests-verify-pixels",
        "--enable-pixel-output-in-tests",
        "--test-launcher-filter-file=../../testing/buildbot/filters/pixel_tests.filter",
    ],
    binary = "interactive_ui_tests",
)

targets.tests.gpu_telemetry_test(
    name = "pixel_skia_gold_metal_passthrough_graphite_test",
    telemetry_test_name = "pixel",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_metal",
        "gpu_force_skia_graphite",
        "gpu_integration_test_pixel_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "pixel_skia_gold_passthrough_ganesh_test",
    telemetry_test_name = "pixel",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_ganesh",
        "gpu_integration_test_pixel_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "pixel_skia_gold_passthrough_graphite_test",
    telemetry_test_name = "pixel",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_graphite",
        "gpu_integration_test_pixel_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "pixel_skia_gold_passthrough_test",
    telemetry_test_name = "pixel",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_integration_test_pixel_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "pixel_skia_gold_validating_test",
    telemetry_test_name = "pixel",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_integration_test_pixel_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.isolated_script_test(
    name = "polymer_tools_python_unittests",
)

targets.tests.isolated_script_test(
    name = "webui_resources_tools_python_unittests",
)

targets.tests.gtest_test(
    name = "power_sampler_unittests",
)

targets.tests.isolated_script_test(
    name = "ppapi_blink_web_tests",
    mixins = [
        "has_native_resultdb_integration",
        "blink_tests_write_run_histories",
    ],
    args = [
        # layout test failures are retried 3 times when '--test-list' is not
        # passed, but 0 times when '--test-list' is passed. We want to always
        # retry 3 times, so we explicitly specify it.
        "--num-retries=3",
        "--test-list=../../third_party/blink/web_tests/TestLists/ppapi",
    ],
    binary = "blink_web_tests",
)

targets.tests.gtest_test(
    name = "printing_unittests",
)

targets.tests.isolated_script_test(
    name = "private_code_failure_test",
)

targets.tests.gtest_test(
    name = "profile_provider_unittest",
)

targets.tests.gtest_test(
    name = "pthreadpool_unittests",
)

targets.tests.gtest_test(
    name = "puffin_unittests",
)

targets.tests.gtest_test(
    name = "remoting_unittests",
)

targets.tests.isolated_script_test(
    name = "resource_sizes_cronet_sample_apk",
)

targets.tests.gtest_test(
    name = "rlz_unittests",
)

targets.tests.gtest_test(
    name = "sandbox_linux_unittests",
)

targets.tests.gtest_test(
    name = "sandbox_unittests",
)

targets.tests.gtest_test(
    name = "sbox_integration_tests",
)

targets.tests.gtest_test(
    name = "sbox_unittests",
)

targets.tests.gtest_test(
    name = "sbox_validation_tests",
)

targets.tests.gtest_test(
    name = "screen_capture_kit_mac_tests",
    binary = "content_browsertests",
    args = [
        "--use-gpu-in-tests",
        "--gtest_filter=*ScreenCaptureKitRealCaptureTest.*",
        "--test-launcher-jobs=1",
    ],
)

targets.tests.gpu_telemetry_test(
    name = "screenshot_sync_metal_passthrough_graphite_tests",
    telemetry_test_name = "screenshot_sync",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_metal",
        "gpu_force_skia_graphite",
        "gpu_integration_test_screenshot_sync_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "screenshot_sync_passthrough_ganesh_tests",
    telemetry_test_name = "screenshot_sync",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_ganesh",
        "gpu_integration_test_screenshot_sync_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "screenshot_sync_passthrough_graphite_tests",
    telemetry_test_name = "screenshot_sync",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_graphite",
        "gpu_integration_test_screenshot_sync_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "screenshot_sync_passthrough_tests",
    telemetry_test_name = "screenshot_sync",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_integration_test_screenshot_sync_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "screenshot_sync_validating_tests",
    telemetry_test_name = "screenshot_sync",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_integration_test_screenshot_sync_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gtest_test(
    name = "services_detection_unittests",
    args = [
        "--gtest_filter=*Detection*",
        "--use-gpu-in-tests",
    ],
    binary = "services_unittests",
)

targets.tests.isolated_script_test(
    name = "services_junit_tests",
)

targets.tests.gtest_test(
    name = "services_unittests",
)

targets.tests.gtest_test(
    name = "services_webnn_unittests",
    args = [
        "--gtest_filter=WebNN*",
        "--use-gpu-in-tests",
    ],
    binary = "services_unittests",
)

targets.tests.gtest_test(
    name = "setup_unittests",
)

targets.tests.gtest_test(
    name = "shell_encryption_unittests",
)

targets.tests.gtest_test(
    name = "shell_dialogs_unittests",
)

targets.tests.gtest_test(
    name = "site_per_process_android_browsertests",
    args = [
        "--site-per-process",
    ],
    binary = "android_browsertests",
)

targets.tests.gtest_test(
    name = "site_per_process_chrome_public_test_apk",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
    ],
    args = [
        "--site-per-process",
    ],
    binary = "chrome_public_test_apk",
)

targets.tests.gtest_test(
    name = "site_per_process_chrome_public_unit_test_apk",
    mixins = [
        "skia_gold_test",
    ],
    args = [
        "--site-per-process",
    ],
    binary = "chrome_public_unit_test_apk",
)

targets.tests.gtest_test(
    name = "site_per_process_components_browsertests",
    args = [
        "--site-per-process",
    ],
    binary = "components_browsertests",
)

targets.tests.gtest_test(
    name = "site_per_process_components_unittests",
    args = [
        "--site-per-process",
    ],
    binary = "components_unittests",
)

targets.tests.gtest_test(
    name = "site_per_process_content_browsertests",
    args = [
        "--site-per-process",
        "--test-launcher-filter-file=../../testing/buildbot/filters/site_isolation_android.content_browsertests.filter",
    ],
    binary = "content_browsertests",
)

targets.tests.gtest_test(
    name = "site_per_process_content_shell_test_apk",
    args = [
        "--site-per-process",
    ],
    binary = "content_shell_test_apk",
)

targets.tests.gtest_test(
    name = "site_per_process_content_unittests",
    args = [
        "--site-per-process",
    ],
    binary = "content_unittests",
)

targets.tests.gtest_test(
    name = "site_per_process_unit_tests",
    args = [
        "--site-per-process",
    ],
    binary = "unit_tests",
)

targets.tests.gtest_test(
    name = "skia_unittests",
)

targets.tests.gtest_test(
    name = "snapshot_unittests",
)

targets.tests.gtest_test(
    name = "sql_unittests",
)

targets.tests.gtest_test(
    name = "storage_unittests",
)

targets.tests.gtest_test(
    name = "sync_integration_tests",
)

targets.tests.gtest_test(
    name = "sync_integration_tests_network_sandbox",
    args = [
        "--enable-features=NetworkServiceSandbox",
    ],
    binary = "sync_integration_tests",
)

targets.tests.gtest_test(
    name = "sync_integration_tests_no_field_trial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "sync_integration_tests",
)

targets.tests.gtest_test(
    name = "system_webview_shell_layout_test_apk",
)

targets.tests.isolated_script_test(
    name = "system_webview_wpt",
)

targets.tests.isolated_script_test(
    name = "telemetry_chromium_minidump_unittests",
    args = [
        "BrowserMinidumpTest",
        "--browser=android-chromium",
        "-v",
        "--passthrough",
        "--retry-limit=2",
    ],
    binary = "telemetry_perf_unittests_android_chrome",
)

targets.tests.isolated_script_test(
    name = "telemetry_desktop_minidump_unittests",
    args = [
        "BrowserMinidumpTest",
        "-v",
        "--passthrough",
        "--retry-limit=2",
    ],
    binary = "telemetry_perf_unittests",
)

targets.tests.isolated_script_test(
    name = "telemetry_gpu_unittests",
)

targets.tests.isolated_script_test(
    name = "telemetry_perf_unittests",
)

targets.tests.isolated_script_test(
    name = "telemetry_perf_unittests_android_chrome",
)

targets.tests.isolated_script_test(
    name = "telemetry_unittests",
)

targets.tests.gtest_test(
    name = "trees_in_viz_blink_platform_unittests",
    args = [
        "--enable-features=TreesInViz",
        "--test-launcher-filter-file=../../testing/buildbot/filters/trees_in_viz.blink_platform_unittests.filter",
    ],
    binary = "blink_platform_unittests",
)

targets.tests.gtest_test(
    name = "trees_in_viz_cc_unittests",
    args = [
        "--enable-features=TreesInViz",
        "--test-launcher-filter-file=../../testing/buildbot/filters/trees_in_viz.cc_unittests.filter",
    ],
    binary = "cc_unittests",
)

targets.tests.isolated_script_test(
    name = "test_env_py_unittests",
)

targets.tests.gtest_test(
    name = "jni_zero_sample_apk_test",
)

targets.tests.script_test(
    name = "test_traffic_annotation_auditor",
    script = "test_traffic_annotation_auditor.py",
    precommit_args = [
        "--no-update-sheet",
    ],
    module_scheme = "single",
)

targets.tests.isolated_script_test(
    name = "testing_pytype",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "touch_to_fill_junit_tests",
)

targets.tests.gpu_telemetry_test(
    name = "trace_test",
    mixins = [
        "gpu_integration_test_common_args",
        "has_native_resultdb_integration",
    ],
    module_scheme = "flat",
)

targets.tests.gtest_test(
    name = "ui_android_unittests",
)

targets.tests.gtest_test(
    name = "ui_base_unittests",
)

targets.tests.gtest_test(
    name = "ui_chromeos_unittests",
)

targets.tests.isolated_script_test(
    name = "ui_junit_tests",
)

targets.tests.gtest_test(
    name = "ui_touch_selection_unittests",
)

targets.tests.gtest_test(
    name = "unit_tests",
)

targets.tests.gtest_test(
    name = "updater_tests",
)

targets.tests.gtest_test(
    name = "updater_fuzztests",
)

targets.tests.gtest_test(
    name = "updater_tests_system",
)

targets.tests.gtest_test(
    name = "updater_tests_win_uac",
)

targets.tests.gtest_test(
    name = "ui_unittests",
)

targets.tests.isolated_script_test(
    name = "upload_trace_processor",
)

targets.tests.gtest_test(
    name = "url_unittests",
)

targets.tests.gtest_test(
    name = "usage_time_limit_unittests",
)

targets.tests.gtest_test(
    name = "vaapi_unittest",
)

targets.tests.isolated_script_test(
    name = "variations_android_desktop_smoke_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--target-platform=android_desktop",
    ],
    binary = "variations_desktop_smoke_tests",
)

targets.tests.isolated_script_test(
    name = "variations_android_smoke_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--target-platform=android",
    ],
    binary = "variations_desktop_smoke_tests",
)

targets.tests.isolated_script_test(
    name = "variations_desktop_smoke_tests",
    mixins = [
        "skia_gold_test",
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "variations_smoke_tests",
    mixins = [
        "skia_gold_test",
    ],
)

targets.tests.isolated_script_test(
    name = "variations_webview_smoke_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--target-platform=webview",
    ],
    binary = "variations_desktop_smoke_tests",
)

targets.tests.isolated_script_test(
    name = "views_examples_mac_signing_tests",
)

targets.tests.gtest_test(
    name = "views_examples_unittests",
)

targets.tests.isolated_script_test(
    name = "views_perftests",
)

targets.tests.isolated_script_test(
    name = "views_perftests_fuchsia",
)

targets.tests.gtest_test(
    name = "views_unittests",
)

targets.tests.gtest_test(
    name = "gtk_unittests",
)

targets.tests.gtest_test(
    name = "views_ax_chromeos_browser_tests",
    args = [
        "--enable-features=ViewsAccessibilitySerializeOnDataChanged",
        "--test-launcher-filter-file=../../testing/buildbot/filters/views_ax_chromeos.browser_tests.filter",
    ],
    binary = "browser_tests",
)

targets.tests.gtest_test(
    name = "viz_unittests",
)

targets.tests.gtest_test(
    name = "vr_android_unittests",
)

targets.tests.gtest_test(
    name = "vr_common_unittests",
)

targets.tests.gpu_telemetry_test(
    name = "vulkan_pixel_skia_gold_test",
    telemetry_test_name = "pixel",
    mixins = [
        "ci_only",
        "gpu_integration_test_common_args",
        "gpu_integration_test_pixel_args",
        "has_native_resultdb_integration",
        "legacy_gpu_vulkan_pixel_skia_gold_test_args",
        "skia_gold_test",
    ],
    module_scheme = "flat",
)

targets.tests.gtest_test(
    name = "vulkan_swiftshader_content_browsertests",
    binary = "content_browsertests",
)

targets.tests.gtest_test(
    name = "vulkan_tests",
)

targets.tests.gtest_test(
    name = "wayland_client_perftests",
)

targets.tests.gtest_test(
    name = "wayland_client_tests",
)

targets.tests.gtest_test(
    name = "web_engine_browsertests",
)

targets.tests.gtest_test(
    name = "web_engine_integration_tests",
)

targets.tests.gtest_test(
    name = "web_engine_unittests",
)

targets.tests.isolated_script_test(
    name = "webapk_client_junit_tests",
)

targets.tests.isolated_script_test(
    name = "webapk_shell_apk_h2o_junit_tests",
)

targets.tests.isolated_script_test(
    name = "webapk_shell_apk_junit_tests",
)

targets.tests.gpu_telemetry_test(
    name = "webcodecs_metal_passthrough_graphite_tests",
    telemetry_test_name = "webcodecs",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_metal",
        "gpu_force_skia_graphite",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webcodecs_graphite_tests",
    telemetry_test_name = "webcodecs",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_force_skia_graphite",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webcodecs_tests",
    telemetry_test_name = "webcodecs",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webcodecs_validating_ganesh_tests",
    telemetry_test_name = "webcodecs",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_force_skia_ganesh",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webrtc_metal_passthrough_graphite_tests",
    telemetry_test_name = "webrtc",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_metal",
        "gpu_force_skia_graphite",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webrtc_graphite_tests",
    telemetry_test_name = "webrtc",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_force_skia_graphite",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webrtc_tests",
    telemetry_test_name = "webrtc",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webrtc_validating_ganesh_tests",
    telemetry_test_name = "webrtc",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_force_skia_ganesh",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.isolated_script_test(
    name = "webdriver_wpt_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--test-type=wdspec",
    ],
    binary = "chrome_wpt_tests",
)

targets.tests.gpu_telemetry_test(
    name = "webgl2_conformance_d3d11_passthrough_ganesh_tests",
    telemetry_test_name = "webgl2_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_d3d11",
        "gpu_force_skia_ganesh",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl2_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                shards = 20,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl2_conformance_d3d11_passthrough_tests",
    telemetry_test_name = "webgl2_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_d3d11",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl2_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                # These tests currently take about an hour and fifteen minutes
                # to run. Split them into roughly 5-minute shards.
                shards = 20,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl2_conformance_gl_passthrough_tests",
    telemetry_test_name = "webgl2_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_gl",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl2_args",
        "gpu_integration_test_common_args",
        "legacy_gpu_webgl2_conformance_shards",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl2_conformance_gles_passthrough_tests",
    telemetry_test_name = "webgl2_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_gles",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl2_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                shards = 5,
            ),
            android_swarming = targets.swarming(
                # These tests currently take about an hour and fifteen minutes
                # to run. Split them into roughly 5-minute shards.
                shards = 20,
            ),
            chromeos_swarming = targets.swarming(
                shards = 20,
            ),
            skylab = targets.skylab(
                shards = 20,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl2_conformance_metal_passthrough_graphite_tests",
    telemetry_test_name = "webgl2_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_metal",
        "gpu_force_skia_graphite",
        "gpu_force_high_performance_gpu_for_webgl_metal",
        "gpu_enable_metal_debug_layers",
        "gpu_integration_test_webgl2_args",
        "gpu_integration_test_common_args",
        "legacy_gpu_webgl2_conformance_metal_shards",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl2_conformance_validating_tests",
    telemetry_test_name = "webgl2_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl2_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                # These tests currently take about an hour and fifteen minutes
                # to run. Split them into roughly 5-minute shards.
                shards = 20,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl2_conformance_webgl_on_webgpu_tests",
    telemetry_test_name = "webgl2_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_webgl_on_webgpu",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl2_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                shards = 2,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_d3d11_passthrough_ganesh_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_d3d11",
        "gpu_force_skia_ganesh",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                shards = 2,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_d3d11_passthrough_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_d3d11",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        "legacy_gpu_webgl_conformance_shards",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_gl_passthrough_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_gl",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_gles_passthrough_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_angle_gles",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        "legacy_gpu_webgl_conformance_shards",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_gles_passthrough_ganesh_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_angle_gles",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_ganesh",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                shards = 6,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_gles_passthrough_graphite_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_angle_gles",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_skia_graphite",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                shards = 3,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_metal_passthrough_graphite_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_metal",
        "gpu_force_skia_graphite",
        "gpu_force_high_performance_gpu_for_webgl_metal",
        "gpu_enable_metal_debug_layers",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_swangle_passthrough_representative_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_swiftshader",
        "gpu_force_high_performance_gpu",
        # Note gpu_integration_test_webgl1_args isn't used here.
        "gpu_integration_test_common_args",
    ],
    args = [
        # We are only interested in running a 'smoketest' to test swangle
        # integration, not the full conformance suite.
        "--test-filter=conformance/rendering/gl-drawelements.html",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_swangle_passthrough_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_swiftshader",
        # Note gpu_integration_test_webgl1_args isn't used here.
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        "legacy_gpu_webgl_conformance_shards",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_validating_ganesh_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_force_skia_ganesh",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                shards = 2,
            ),
            android_swarming = targets.swarming(
                shards = 6,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_validating_graphite_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_force_skia_graphite",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        targets.mixin(
            swarming = targets.swarming(
                shards = 2,
            ),
            android_swarming = targets.swarming(
                shards = 6,
            ),
        ),
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_validating_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_validating",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
        "legacy_gpu_webgl_conformance_shards",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_vulkan_passthrough_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_command_decoder_passthrough",
        "gpu_force_angle_vulkan",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.gpu_telemetry_test(
    name = "webgl_conformance_webgl_on_webgpu_tests",
    telemetry_test_name = "webgl1_conformance",
    mixins = [
        "has_native_resultdb_integration",
        "gpu_force_webgl_on_webgpu",
        "gpu_force_high_performance_gpu",
        "gpu_integration_test_webgl1_args",
        "gpu_integration_test_common_args",
    ],
    module_scheme = "flat",
)

targets.tests.isolated_script_test(
    name = "webdriver_bidi_unittests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "webdriver_bidi_e2e_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "webgpu_blink_web_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.isolated_script_test(
    name = "webgpu_blink_web_tests_with_backend_validation",
    mixins = [
        "has_native_resultdb_integration",
    ],
    binary = "webgpu_blink_web_tests",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_compat_tests",
    telemetry_test_name = "webgpu_compat_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_compat_min_es31_tests",
    telemetry_test_name = "webgpu_compat_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_default_features_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--enable-default-webgpu-features",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_fxc_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_fxc_with_validation_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_service_worker_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--use-worker=service",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_dedicated_worker_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--use-worker=dedicated",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_shared_worker_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    args = [
        "--use-worker=shared",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_cts_with_validation_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    module_scheme = "webgpucts",
)

targets.tests.isolated_script_test(
    name = "webgpu_swiftshader_blink_web_tests",
    mixins = [
        "has_native_resultdb_integration",
    ],
    binary = "webgpu_blink_web_tests",
)

targets.tests.isolated_script_test(
    name = "webgpu_swiftshader_blink_web_tests_with_backend_validation",
    mixins = [
        "has_native_resultdb_integration",
    ],
    binary = "webgpu_blink_web_tests",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_swiftshader_web_platform_cts_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    module_scheme = "webgpucts",
)

targets.tests.gpu_telemetry_test(
    name = "webgpu_swiftshader_web_platform_cts_with_validation_tests",
    telemetry_test_name = "webgpu_cts",
    mixins = [
        "has_native_resultdb_integration",
    ],
    module_scheme = "webgpucts",
)

targets.tests.script_test(
    name = "blink_lint",
    script = "blink_lint_expectations.py",
    module_scheme = "single",
)

targets.tests.isolated_script_test(
    name = "android_webview_wpt_tests",
    args = [
        "--skipped",
        "always",
    ],
    binary = "system_webview_wpt_64",
)

targets.tests.gtest_test(
    name = "webview_cts_tests",
    mixins = [
        "webview_cts_archive",
    ],
)

targets.tests.gtest_test(
    name = "webview_cts_tests_no_field_trial",
    mixins = [
        "webview_cts_archive",
    ],
    args = [
        "--disable-field-trial-config",
    ],
    binary = "webview_cts_tests",
)

targets.tests.gtest_test(
    name = "webview_64_32_cts_tests",
    mixins = [
        "webview_cts_archive",
    ],
)

targets.tests.gtest_test(
    name = "webview_64_cts_hostside_tests",
    mixins = [
        "webview_cts_archive",
    ],
)

targets.tests.gtest_test(
    name = "webview_64_cts_tests_bfcache_mutations",
    mixins = [
        "webview_cts_archive",
    ],
    args = [
        "--use-apk-under-test-flags-file",
        "--enable-features=WebViewBackForwardCache",
    ],
    binary = "webview_64_cts_tests",
)

targets.tests.gtest_test(
    name = "webview_64_cts_tests_no_field_trial",
    mixins = [
        "webview_cts_archive",
    ],
    args = [
        "--disable-field-trial-config",
    ],
    binary = "webview_64_cts_tests",
)

targets.tests.gtest_test(
    name = "webview_64_cts_tests",
    mixins = [
        "webview_cts_archive",
    ],
)

targets.tests.gtest_test(
    name = "webview_instrumentation_test_apk",
)

# This target is only to run on Android versions <= Android Q (10).
targets.tests.gtest_test(
    name = "webview_instrumentation_test_apk_single_process_mode",
    args = [
        "--webview-process-mode=single",
    ],
    binary = "webview_instrumentation_test_apk",
)

targets.tests.gtest_test(
    name = "webview_instrumentation_test_apk_multiple_process_mode",
    args = [
        "--webview-process-mode=multiple",
    ],
    binary = "webview_instrumentation_test_apk",
)

targets.tests.gtest_test(
    name = "webview_instrumentation_test_apk_mutations",
    args = [
        "--use-apk-under-test-flags-file",
        "--webview-mutations-enabled",
    ],
    binary = "webview_instrumentation_test_apk",
)

targets.tests.gtest_test(
    name = "webview_instrumentation_test_apk_bfcache_mutations",
    args = [
        "--use-apk-under-test-flags-file",
        "--enable-features=WebViewBackForwardCache",
    ],
    binary = "webview_instrumentation_test_apk",
)

targets.tests.gtest_test(
    name = "webview_instrumentation_test_apk_no_field_trial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "webview_instrumentation_test_apk",
)

targets.tests.gtest_test(
    name = "webview_ui_test_app_test_apk",
)

targets.tests.gtest_test(
    name = "webview_ui_test_app_test_apk_no_field_trial",
    args = [
        "--disable-field-trial-config",
    ],
    binary = "webview_ui_test_app_test_apk",
)

targets.tests.gtest_test(
    name = "wm_unittests",
)

targets.tests.isolated_script_test(
    name = "wpt_tests_ios",
    binary = "chrome_ios_wpt",
)

targets.tests.gtest_test(
    name = "wtf_unittests",
)

targets.tests.isolated_script_test(
    name = "xr.webxr.static",
    args = [
        "--benchmarks=xr.webxr.static",
        "-v",
        "--upload-results",
        "--output-format=histograms",
        "--browser=release_x64",
    ],
    binary = "vr_perf_tests",
)

targets.tests.gtest_test(
    name = "xr_browser_tests",
)

targets.tests.isolated_script_test(
    name = "xvfb_py_unittests",
)

targets.tests.gtest_test(
    name = "zlib_unittests",
)

targets.tests.isolated_script_test(
    name = "zucchini_dex_integration_test",
    mixins = [
        "has_native_resultdb_integration",
    ],
)

targets.tests.gtest_test(
    name = "zucchini_unittests",
)
