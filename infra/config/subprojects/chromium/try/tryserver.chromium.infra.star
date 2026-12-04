# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Definitions of builders in the tryserver.chromium.infra builder group."""

load("@chromium-luci//builder_config.star", "builder_config")
load("@chromium-luci//builders.star", "cpu", "os")
load("@chromium-luci//consoles.star", "consoles")
load("@chromium-luci//html.star", "linkify")
load("@chromium-luci//try.star", "try_")
load("//lib/siso.star", "siso")
load("//lib/try_constants.star", "try_constants")

try_.defaults.set(
    builder_group = "tryserver.chromium.infra",
    pool = try_constants.DEFAULT_POOL,
    execution_timeout = try_constants.DEFAULT_EXECUTION_TIMEOUT,
    service_account = "chromium-cipd-try-builder@chops-service-accounts.iam.gserviceaccount.com",
)

consoles.list_view(
    name = "tryserver.chromium.infra",
)

try_.builder(
    name = "3pp-linux-amd64-packager",
    description_html = "Chromium 3PP packager on Linux AMD64 platform.",
    executable = "recipe:chromium_3pp",
    builderless = False,
    cores = 8,
    os = os.LINUX_DEFAULT,
    cq_settings = try_.cq_settings(
        location_filters = [
            # Enable for CLs touching files under "3pp" directories which are
            # two level deep or more from the repo root.
            ".+/3pp/.+",
        ],
    ),
    execution_timeout = 6 * time.hour,
    properties = {
        "$build/chromium_3pp": {
            "platform": "linux-amd64",
            "package_prefix": "chromium_3pp",
            "gclient_config": "chromium",
            "gclient_apply_config": ["android"],
        },
    },
)

try_.builder(
    name = "3pp-linux-arm64-packager",
    description_html = "Chromium 3PP packager for the Linux ARM64 platform.",
    executable = "recipe:chromium_3pp",
    builderless = False,
    cores = 8,
    os = os.LINUX_DEFAULT,
    contact_team_email = "chrome-linux-engprod@google.com",
    # TODO(crbug.com/579508504): Uncomment once the builder is verified to work.
    # cq_settings = try_.cq_settings(
    #     location_filters = [
    #         # Only the snap runtime is built by this linux-arm64 packager.
    #         "chrome/installer/linux/snap/runtime/3pp/.+",
    #     ],
    # ),
    execution_timeout = 6 * time.hour,
    properties = {
        "$build/chromium_3pp": {
            "platform": "linux-arm64",
            "package_prefix": "chromium_3pp",
            "gclient_config": "chromium",
        },
    },
)

try_.builder(
    name = "3pp-mac-amd64-packager",
    description_html = "Chromium 3PP packager on Mac AMD64 platform.",
    executable = "recipe:chromium_3pp",
    builderless = True,
    # TODO(crbug.com/543006750): Revert to MAC_DEFAULT after arm migration.
    os = os.MAC_15,
    properties = {
        "$build/chromium_3pp": {
            "platform": "mac-amd64",
            "package_prefix": "chromium_3pp",
            "gclient_config": "chromium",
        },
    },
)

try_.builder(
    name = "3pp-mac-arm64-packager",
    description_html = "chromium 3pp packager on Mac ARM64 platform.",
    executable = "recipe:chromium_3pp",
    builderless = True,
    os = os.MAC_DEFAULT,
    cpu = cpu.ARM64,
    contact_team_email = "clank-engprod@google.com",
    properties = {
        "$build/chromium_3pp": {
            "platform": "mac-arm64",
            "package_prefix": "chromium_3pp",
            "gclient_config": "chromium",
        },
    },
)

try_.builder(
    name = "3pp-windows-amd64-packager",
    description_html = "3PP Packager for Windows",
    executable = "recipe:chromium_3pp",
    builderless = True,
    os = os.WINDOWS_DEFAULT,
    ssd = None,
    contact_team_email = "chrome-browser-infra-team@google.com",
    properties = {
        "$build/chromium_3pp": {
            "platform": "windows-amd64",
            "package_prefix": "chromium_3pp",
            "gclient_config": "chromium",
        },
    },
)

try_.builder(
    name = "crowbar-verifier-linux-amd64",
    description_html = "Verifies CLs touching Crowbar-managed third-party packages match their Crowbar specs.",
    executable = "recipe:chromium/crowbar",
    builderless = False,
    cores = 8,
    os = os.LINUX_DEFAULT,
    contact_team_email = "chops-security-core@google.com",
    # TODO(b/464370790): Uncomment cq_settings to enable automatic CQ runs on
    # Crowbar file changes after verifying end-to-end functionality.
    # cq_settings = try_.cq_settings(
    #     location_filters = [
    #         r"(?:.+/)?crowbar\.txtpb",
    #         r"(?:.+/)?copy\.bara\.sky",
    #     ],
    # ),
    execution_timeout = 2 * time.hour,
    properties = {
        "crowbar_role": "ROLE_TRYJOB_VERIFIER",
    },
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
)

try_.builder(
    name = "mega-cq-launcher",
    # TODO(crbug.com/40189365): Document the Mega-CQ somewhere in markdown, then
    # link to it in the description here.
    description_html = "Triggers all builders needed for Chromium's Mega CQ.",
    executable = "recipe:chromium/mega_cq_launcher",
    builderless = True,
    cores = 2,
    os = os.LINUX_DEFAULT,
    contact_team_email = "chrome-browser-infra-team@google.com",
    cq_settings = try_.cq_settings(
        custom_cq_run_modes = [try_.MEGA_CQ_DRY_RUN_NAME, try_.MEGA_CQ_FULL_RUN_NAME],
        on_default_cq = True,
    ),
    execution_timeout = 36 * time.hour,  # We expect it can take a while.
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
)

try_.builder(
    name = "linux-utr-tester",
    description_html = "Tests the {} against cli and recipe changes.".format(
        linkify(
            "https://chromium.googlesource.com/chromium/src/+/HEAD/tools/utr/README.md",
            "Universal Test Runner",
        ),
    ),
    executable = "recipe:chromium/universal_test_runner_test",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "use_clang_coverage",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    builderless = True,
    cores = 8,
    os = os.LINUX_DEFAULT,
    ssd = True,
    contact_team_email = "chrome-dev-infra-team@google.com",
    cq_settings = try_.cq_settings(
        location_filters = [
            # Run on depot_tools for testing telemetry
            "third_party/depot_tools/.+",
            "tools/utr/.+",
            "tools/mb/.+",
        ],
    ),
    execution_timeout = 2 * time.hour,
    properties = {
        "builder_suites": [
            {
                "bucket": "try",
                "builder_name": "linux-rel",
                "test_names": [
                    "url_unittests",
                ],
            },
            {
                "bucket": "ci",
                "builder_name": "Linux Tests",
                "test_names": [
                    "telemetry_gpu_unittests",
                ],
            },
        ],
    },
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
    siso_keep_going = siso.KEEP_GOING,
    siso_project = siso.project.DEFAULT_UNTRUSTED,
)

try_.builder(
    name = "win-utr-tester",
    description_html = "Tests the {} against cli and recipe changes.".format(
        linkify(
            "https://chromium.googlesource.com/chromium/src/+/HEAD/tools/utr/README.md",
            "Universal Test Runner",
        ),
    ),
    executable = "recipe:chromium/universal_test_runner_test",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "use_clang_coverage",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    builderless = True,
    cores = 8,
    os = os.WINDOWS_DEFAULT,
    ssd = None,
    contact_team_email = "chrome-dev-infra-team@google.com",
    cq_settings = try_.cq_settings(
        location_filters = [
            # Run on depot_tools for testing telemetry
            "third_party/depot_tools/.+",
            "tools/utr/.+",
            "tools/mb/.+",
        ],
    ),
    execution_timeout = 2 * time.hour,
    properties = {
        "builder_suites": [
            {
                "bucket": "try",
                "builder_name": "win-rel",
                "test_names": [
                    "url_unittests",
                ],
            },
            {
                "bucket": "ci",
                "builder_name": "Win10 Tests x64",
                "test_names": [
                    "telemetry_gpu_unittests",
                ],
            },
        ],
    },
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
    siso_keep_going = siso.KEEP_GOING,
    siso_project = siso.project.DEFAULT_UNTRUSTED,
)

try_.builder(
    name = "mac-utr-tester",
    description_html = "Tests the {} against cli and recipe changes.".format(
        linkify(
            "https://chromium.googlesource.com/chromium/src/+/HEAD/tools/utr/README.md",
            "Universal Test Runner",
        ),
    ),
    executable = "recipe:chromium/universal_test_runner_test",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "use_clang_coverage",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
    ),
    builderless = True,
    cores = None,
    os = os.MAC_DEFAULT,
    cpu = cpu.ARM64,
    contact_team_email = "chrome-dev-infra-team@google.com",
    execution_timeout = 2 * time.hour,
    properties = {
        "builder_suites": [
            {
                "bucket": "try",
                "builder_name": "mac-rel",
                "test_names": [
                    "url_unittests",
                ],
            },
        ],
    },
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
    siso_keep_going = siso.KEEP_GOING,
    siso_project = siso.project.DEFAULT_UNTRUSTED,
)

# TODO(crbug.com/479225938) Transition to own autotest recipe once we've confirmed these builders
# are stable
try_.builder(
    name = "linux-autotest-tester",
    description_html = "Make sure tools/autotest.py remains functional on Linux",
    executable = "recipe:chromium/autotest_runner",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    builderless = True,
    cores = 8,
    os = os.LINUX_DEFAULT,
    ssd = True,
    contact_team_email = "pdeio-chrome-test-infra-mx@google.com",
    execution_timeout = 2 * time.hour,
    properties = {
        "tests": [
            {
                "step_name": "Run all tests in a directory",
                "args": ["base/strings"],
            },
            {
                "step_name": "Run a specific file",
                "args": ["base/pickle_unittest.cc"],
            },
            {
                "step_name": "Run by test name",
                "args": ["StringUtilTest.IsStringUTF8"],
            },
        ],
    },
    # TODO(crbug.com/479225938) Uncomment once we've confirmed these builders are stable
    # cq_settings = try_.cq_settings(
    #     location_filters = [
    #         "tools/autotest/.+",
    #         "tools/autotest.py",
    #     ],
    # ),
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
)

try_.builder(
    name = "win-autotest-tester",
    description_html = "Make sure tools/autotest.py remains functional on Windows",
    executable = "recipe:chromium/autotest_runner",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    builderless = True,
    os = os.WINDOWS_DEFAULT,
    ssd = None,
    contact_team_email = "pdeio-chrome-test-infra-mx@google.com",
    execution_timeout = 2 * time.hour,
    properties = {
        "tests": [
            {
                "step_name": "Run all tests in a directory",
                "args": ["base/strings"],
            },
            {
                "step_name": "Run a specific file",
                "args": ["base/pickle_unittest.cc"],
            },
            {
                "step_name": "Run by test name",
                "args": ["StringUtilTest.IsStringUTF8"],
            },
        ],
    },
    # TODO(crbug.com/479225938) Uncomment once we've confirmed these builders are stable
    # cq_settings = try_.cq_settings(
    #     location_filters = [
    #         "tools/autotest/.+",
    #         "tools/autotest.py",
    #     ],
    # ),
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
)

try_.builder(
    name = "mac-autotest-tester",
    description_html = "Make sure tools/autotest.py remains functional on Mac",
    executable = "recipe:chromium/autotest_runner",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            target_platform = builder_config.target_platform.MAC,
        ),
    ),
    builderless = True,
    os = os.MAC_DEFAULT,
    cpu = cpu.ARM64,
    contact_team_email = "pdeio-chrome-test-infra-mx@google.com",
    execution_timeout = 2 * time.hour,
    properties = {
        "tests": [
            {
                "step_name": "Run all tests in a directory",
                "args": ["base/strings"],
            },
            {
                "step_name": "Run a specific file",
                "args": ["base/pickle_unittest.cc"],
            },
            {
                "step_name": "Run by test name",
                "args": ["StringUtilTest.IsStringUTF8"],
            },
        ],
    },
    # TODO(crbug.com/479225938) Uncomment once we've confirmed these builders are stable
    # cq_settings = try_.cq_settings(
    #     location_filters = [
    #         "tools/autotest/.+",
    #         "tools/autotest.py",
    #     ],
    # ),
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
)

try_.builder(
    name = "rts-complement-runner",
    description_html = "Runs RTS-skipped (complement) test suites for a CQ build to measure post-submit RTS safety.",
    executable = "recipe:chromium/rts_complement_runner",
    builderless = True,
    cores = 2,
    os = os.LINUX_DEFAULT,
    contact_team_email = "chrome-test-infra-mx@google.com",
    experiments = {
        # Like the CQ builders, so the test IDs match their LUCI Analysis
        # history, e.g. to exonerate known flaky failures.
        "chromium_tests.resultdb_module": 100,
    },
    service_account = "chromium-orchestrator@chops-service-accounts.iam.gserviceaccount.com",
)

try_.builder(
    name = "rts-complement-trigger",
    description_html = "Launches rts-complement-runner builds for the past 24 hours of CQ builds where RTS skipped tests, every night from 19:00 to 05:00 PT.",
    executable = "recipe:chromium/rts_complement_trigger",
    # 02:05 UTC (18:05 PST / 19:05 PDT). Relies on the recipe's 19:00-05:00 PT
    # overnight window defaults.
    schedule = "5 2 * * *",
    builderless = True,
    cores = 2,
    os = os.LINUX_DEFAULT,
    contact_team_email = "chrome-test-infra-mx@google.com",
    # Covers up to ~11h until the 05:00 PT deadline (10h window + up to 1h DST
    # sleep or fall-back hour) plus the runner's builder timeout (expiration +
    # execution), since runners can't outlive the trigger.
    execution_timeout = 19 * time.hour,
    # Same account as the runner, it schedules them in this bucket.
    service_account = "chromium-orchestrator@chops-service-accounts.iam.gserviceaccount.com",
)
