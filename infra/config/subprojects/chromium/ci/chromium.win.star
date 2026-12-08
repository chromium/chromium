# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Definitions of builders in the chromium.win builder group."""

load("@chromium-luci//args.star", "args")
load("@chromium-luci//branches.star", "branches")
load("@chromium-luci//builder_config.star", "builder_config")
load("@chromium-luci//builder_health_indicators.star", "health_spec")
load("@chromium-luci//builders.star", "os")
load("@chromium-luci//ci.star", "ci")
load("@chromium-luci//consoles.star", "consoles")
load("@chromium-luci//gn_args.star", "gn_args")
load("@chromium-luci//html.star", "linkify_builder")
load("@chromium-luci//targets.star", "targets")
load("//lib/ci_constants.star", "ci_constants")
load("//lib/gardener_rotations.star", "gardener_rotations")
load("//lib/siso.star", "siso")

ci.defaults.set(
    executable = ci_constants.DEFAULT_EXECUTABLE,
    builder_group = "chromium.win",
    builder_config_settings = builder_config.ci_settings(
        retry_failed_shards = True,
    ),
    pool = ci_constants.DEFAULT_POOL,
    cores = 8,
    os = os.WINDOWS_DEFAULT,
    gardener_rotations = gardener_rotations.CHROMIUM,
    tree_closing = True,
    tree_closing_notifiers = ci_constants.DEFAULT_TREE_CLOSING_NOTIFIERS,
    main_console_view = "main",
    contact_team_email = "chrome-desktop-engprod@google.com",
    execution_timeout = ci_constants.DEFAULT_EXECUTION_TIMEOUT,
    experiments = {
        "chromium_tests.resultdb_module": 100,
    },
    health_spec = health_spec.default(),
    service_account = ci_constants.DEFAULT_SERVICE_ACCOUNT,
    shadow_service_account = ci_constants.DEFAULT_SHADOW_SERVICE_ACCOUNT,
    siso_project = siso.project.DEFAULT_TRUSTED,
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

targets.builder_defaults.set(
    mixins = [
        "chromium-tester-service-account",
    ],
)

consoles.console_view(
    name = "chromium.win",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    ordering = {
        None: ["release", "debug"],
        "debug|builder": consoles.ordering(short_names = ["64", "32"]),
        "debug|tester": consoles.ordering(short_names = ["7", "10"]),
    },
)

# TODO(gbeaty) Investigate if the testers need to run on windows, if not, switch
# them to ci.thin_tester

ci.builder(
    name = "WebKit Win10",
    description_html = "Runs Blink web tests against Windows x86 release builds on Windows 10.",
    parent = "Win Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 32,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "chromium_blink_isolated_scripts",
        ],
        mixins = [
            "win10",
        ],
    ),
    builderless = False,
    console_view_entry = consoles.console_view_entry(
        category = "misc",
        short_name = "wbk",
    ),
)

ci.builder(
    name = "Win Builder",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Compiles Windows x86 release builds for triggered testers.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 32,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "gpu_tests",
            "release_builder",
            "remoteexec",
            "x86",
            "no_symbols",
            "win",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_win_scripts",
        ],
        additional_compile_targets = [
            "pdf_fuzzers",
        ],
    ),
    builderless = False,
    cores = 16,
    os = os.WINDOWS_ANY,
    ssd = True,
    console_view_entry = consoles.console_view_entry(
        category = "release|builder",
        short_name = "32",
    ),
)

ci.builder(
    name = "Win x64 Builder (dbg)",
    description_html = "Compiles Windows x64 debug builds for triggered testers.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.DEBUG,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "gpu_tests",
            "debug_builder",
            # TODO(https://crbug.com/449751912): Prformance overhead of
            # symbolizing crash stacks in debug builds were causing renderer
            # crash related tests to timeout.
            "no_symbols",
            "remoteexec",
            "win",
            "x64",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "all",
        ],
    ),
    cores = 16,
    os = os.WINDOWS_ANY,
    ssd = True,
    console_view_entry = consoles.console_view_entry(
        category = "debug|builder",
        short_name = "64",
    ),
)

ci.builder(
    name = "Win10 Tests x64 (dbg)",
    description_html = "Runs standard Chromium test suites against Windows x64 debug builds on Windows 10.",
    parent = "Win x64 Builder (dbg)",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.DEBUG,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "chromium_win_gtests",
            "chromium_win_dbg_isolated_scripts",
        ],
        mixins = [
            "no_ssd",
            "x86-64",
            "win10",
        ],
        per_test_modifications = {
            "blink_web_tests": targets.remove(
                reason = "Not enabled on dbg due to resource limits.",
            ),
            "blink_wpt_tests": targets.remove(
                reason = "Not enabled on dbg due to resource limits.",
            ),
            "chrome_wpt_tests": targets.remove(
                reason = "Not enabled on dbg due to resource limits.",
            ),
            "headless_shell_wpt_tests": targets.remove(
                reason = "Not enabled on dbg due to resource limits.",
            ),
            "browser_tests": targets.remove(
                reason = "Disabled due to failing test suites (crbug/40565753)",
            ),
            "chromedriver_py_tests": targets.remove(
                reason = "Timeout happens sometimes (crbug.com/951799)",
            ),
            "components_unittests": targets.mixin(
                swarming = targets.swarming(
                    shards = 2,
                ),
            ),
            "content_shell_crash_test": targets.mixin(
                # https://crbug.com/861730
                experiment_percentage = 100,
            ),
            "interactive_ui_tests": targets.mixin(
                # temporary, https://crbug.com/818832
                experiment_percentage = 100,
            ),
            "leveldb_unittests": targets.mixin(
                args = [
                    "--test-launcher-timeout=90000",
                ],
            ),
            "performance_test_suite": targets.mixin(
                args = [
                    "--browser=debug_x64",
                ],
                experiment_percentage = 100,
            ),
            "sync_integration_tests": targets.mixin(
                # https://crbug.com/840369
                experiment_percentage = 100,
            ),
            "telemetry_perf_unittests": targets.remove(
                reason = "Disabled due to failing test suites (crbug/40565753)",
            ),
            "telemetry_unittests": targets.mixin(
                # crbug.com/870673
                experiment_percentage = 100,
            ),
            "content_browsertests": targets.mixin(
                swarming = targets.swarming(
                    shards = 12,
                ),
            ),
        },
    ),
    ssd = None,
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "debug|tester",
        short_name = "10",
    ),
)

ci.builder(
    name = "Win Builder (dbg)",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Compiles Windows x86 debug builds.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.DEBUG,
            target_bits = 32,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "gpu_tests",
            "debug_builder",
            "remoteexec",
            "x86",
            "no_symbols",
            "win",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "all",
        ],
    ),
    builderless = False,
    cores = 16,
    os = os.WINDOWS_DEFAULT,
    ssd = True,
    console_view_entry = consoles.console_view_entry(
        category = "debug|builder",
        short_name = "32",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.builder(
    name = "Win x64 Builder",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Compiles Windows x64 release builds for triggered testers.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                # This is necessary due to child builders running the
                # telemetry_perf_unittests suite.
                "chromium_with_telemetry_dependencies",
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
        # Also enables the check on win-rel, which mirrors this builder.
        # "ci/GPU Win x64 Builder" sets the same value for mirroring.
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "gpu_tests",
            "release_builder",
            "remoteexec",
            "minimal_symbols",
            "win",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_win_scripts",
        ],
        additional_compile_targets = [
            "base_nocompile_tests",
            "blink_platform_nocompile_tests",
            "blink_probes_nocompile_tests",
            "content_nocompile_tests",
            "pdf_fuzzers",
        ],
    ),
    builderless = False,
    cores = 16,
    os = os.WINDOWS_ANY,
    ssd = True,
    console_view_entry = consoles.console_view_entry(
        category = "release|builder",
        short_name = "64",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.builder(
    name = "Win10 Tests x64",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Runs standard Chromium test suites against Windows x64 release builds on Windows 10.",
    parent = "ci/Win x64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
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
    targets = targets.bundle(
        targets = [
            "chromium_win10_gtests",
            "chromium_win_rel_isolated_scripts_once",
            "gtests_once",
            "webdriver_bidi_e2e_tests",
            "webdriver_bidi_unittests",
        ],
        mixins = [
            "x86-64",
            "win10",
            "isolate_profile_data",
        ],
        per_test_modifications = {
            "blink_web_tests": targets.mixin(
                swarming = targets.swarming(
                    # blink_web_tests has issues when mixing different CPUs.
                    # see https://crbug.com/1458859
                    # All e4 machines in chromium.tests use
                    # x86-64-Sapphire_Rapids_GCE. But, the situation may change
                    # when GCE replaces the hardwares. If that happens, it needs
                    # to be updated to run on the most popular CPU platform.
                    dimensions = {
                        "cpu": "x86-64-Sapphire_Rapids_GCE",
                    },
                    shards = 12,
                ),
            ),
            "blink_wpt_tests": targets.mixin(
                enable_rts_filtering = True,
                swarming = targets.swarming(
                    shards = 3,
                ),
            ),
            "browser_tests": targets.mixin(
                enable_rts_filtering = True,
                swarming = targets.swarming(
                    # Move to faster machine types to reduce capacity impact.
                    # TODO(crbug.com/541675870): Can remove this if/when
                    # everything's been migrated.
                    optional_dimensions = {
                        30: {
                            "cpu": "x86-64-e4",
                        },
                    },
                    # This is for slow test execution that often becomes a
                    # critical path of swarming jobs. crbug.com/868114
                    shards = 55,
                ),
            ),
            "content_browsertests": targets.mixin(
                enable_rts_filtering = True,
            ),
            "chrome_wpt_tests": targets.mixin(
                enable_rts_filtering = True,
                swarming = targets.swarming(
                    # This suite's isolate has ~90k small WPT files, which leads
                    # to ~3min of CAS setup & teardown disk I/O overhead on
                    # non-SSD bots (eg: e2s).
                    optional_dimensions = {
                        30: {
                            "ssd": "1",
                        },
                    },
                ),
            ),
            "chromedriver_py_tests": targets.mixin(
                # TODO(crbug.com/40868908): Fix & re-enable.
                isolate_profile_data = False,
            ),
            "headless_shell_wpt_tests": targets.mixin(
                swarming = targets.swarming(
                    # This suite's isolate has ~90k small WPT files, which leads
                    # to ~3min of CAS setup & teardown disk I/O overhead on
                    # non-SSD bots (eg: e2s).
                    optional_dimensions = {
                        30: {
                            "ssd": "1",
                        },
                    },
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                enable_rts_filtering = True,
                swarming = targets.swarming(
                    # Move to faster machine types to reduce capacity impact.
                    # TODO(crbug.com/541675870): Can remove this if/when
                    # everything's been migrated.
                    optional_dimensions = {
                        30: {
                            "cpu": "x86-64-e4",
                        },
                    },
                    shards = 9,
                ),
            ),
            "interactive_ui_tests_no_field_trial": targets.mixin(
                swarming = targets.swarming(
                    shards = 4,
                ),
            ),
            "sync_integration_tests": targets.mixin(
                enable_rts_filtering = True,
                swarming = targets.swarming(
                    shards = 3,
                ),
            ),
            "telemetry_perf_unittests": targets.remove(
                reason = "Some test cases fail on win-rel (crbug/40622135).",
            ),
            "telemetry_unittests": targets.remove(
                reason = "Some test cases fail on win-rel (crbug/40622135).",
            ),
            "telemetry_desktop_minidump_unittests": "no_ssd",
            "webdriver_bidi_e2e_tests": [
                targets.mixin(
                    experiment_percentage = 10,
                    location_filters = ci_constants.BIDI_TEST_LOCATION_FILTERS,
                    swarming = targets.swarming(
                        shards = 8,
                    ),
                ),
                # TODO(crbug.com/579036421): Remove once e4 failures are fixed.
                "e2-standard-8",
            ],
            "webdriver_bidi_unittests": targets.mixin(
                experiment_percentage = 10,
            ),
            "webui_resources_tools_python_unittests": "no_ssd",
        },
    ),
    builderless = False,
    console_view_entry = consoles.console_view_entry(
        category = "release|tester",
        short_name = "w10",
    ),
    cq_mirrors_console_view = "mirrors",
    experiments = {
        "luci.buildbucket.run_in_turboci": 100,
        "luci.buildbucket.run_in_turboci.grpc_client": 100,
    },
)

ci.thin_tester(
    name = "Win10 Tests x86",
    description_html = "Windows x86 release build running on x64 testing bots.",
    parent = "ci/Win Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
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
            target_bits = 32,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "win_x86_specific_smoke_tests",
        ],
        mixins = [
            "x86-64",
            "win10",
            "isolate_profile_data",
        ],
    ),
    builderless = True,
    ssd = None,
    gardener_rotations = args.ignore_default(None),
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "misc",
        short_name = "x86",
    ),
)

ci.thin_tester(
    name = "windows-no-initial-webui-rel",
    description_html = "Runs tests with Initial WebUI disabled to check legacy UI path. See b/505579819.",
    parent = "ci/Win x64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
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
    targets = targets.bundle(
        targets = [
            "browser_tests",
            "interactive_ui_tests",
            "unit_tests",
        ],
        mixins = [
            "isolate_profile_data",
            "win11-any",
            "x86-64",
        ],
        per_test_modifications = {
            "browser_tests": targets.mixin(
                args = [
                    "--disable-features=InitialWebUI,WebUIReloadButton,SkipIPCChannelPausingForNonGuests,WebUIInProcessResourceLoadingV2,InitialWebUISyncNavStartToCommit",
                ],
                swarming = targets.swarming(
                    shards = 24,
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                args = [
                    "--disable-features=InitialWebUI,WebUIReloadButton,SkipIPCChannelPausingForNonGuests,WebUIInProcessResourceLoadingV2,InitialWebUISyncNavStartToCommit",
                ],
                swarming = targets.swarming(
                    shards = 5,
                ),
            ),
            "unit_tests": targets.mixin(
                args = [
                    "--disable-features=InitialWebUI,WebUIReloadButton,SkipIPCChannelPausingForNonGuests,WebUIInProcessResourceLoadingV2,InitialWebUISyncNavStartToCommit",
                ],
            ),
        },
    ),
    ssd = None,
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "no-webui",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-webium-product-eng@google.com",
)

ci.thin_tester(
    name = "Win11 Tests x64",
    description_html = "Runs standard Chromium test suites against Windows x64 release builds on Windows 11.",
    parent = "ci/Win x64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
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
    targets = targets.bundle(
        targets = [
            "chromium_win10_gtests",
            "chromium_win_rel_isolated_scripts",
        ],
        mixins = [
            "x86-64",
            "win11-any",
            "isolate_profile_data",
        ],
        per_test_modifications = {
            "blink_web_tests": targets.mixin(
                # TODO(https://crbug.com/433551587): Fix test failures due to win11-24h2
                experiment_percentage = 100,
                swarming = targets.swarming(
                    shards = 12,
                ),
            ),
            "browser_tests": targets.mixin(
                swarming = targets.swarming(
                    # This is for slow test execution that often becomes a
                    # critical path of swarming jobs. crbug.com/868114
                    shards = 40,
                ),
            ),
            "browser_tests_no_field_trial": targets.remove(
                reason = "crbug/40630866",
            ),
            "components_browsertests_no_field_trial": targets.remove(
                reason = "crbug/40630866",
            ),
            "interactive_ui_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 9,
                ),
            ),
            "interactive_ui_tests_no_field_trial": targets.remove(
                reason = "crbug/40630866",
            ),
            "pixel_browser_tests": targets.remove(
                reason = [
                    "This target should be removed from any CI only builders.",
                    "Developers can intentionally make UI changes. Without ",
                    "running pixel tests on CQ, those cls will get wrongly ",
                    "reverted by sheriffs.",
                    "When we switch CQ builders(e.g. use Win11 to replace ",
                    "Win10), we also need to update this field.",
                ],
            ),
            "pixel_interactive_ui_tests": targets.remove(
                reason = [
                    "This target should be removed from any CI only builders.",
                    "Developers can intentionally make UI changes. Without ",
                    "running pixel tests on CQ, those cls will get wrongly ",
                    "reverted by sheriffs.",
                    "When we switch CQ builders(e.g. use Win11 to replace ",
                    "Win10), we also need to update this field.",
                ],
            ),
            "sync_integration_tests_no_field_trial": targets.remove(
                reason = "crbug/40630866",
            ),
            "telemetry_perf_unittests": targets.remove(
                reason = "Similar to Win10 Tests x64. Some test cases fail on win-rel (crbug/40622135)",
            ),
            "telemetry_unittests": targets.remove(
                reason = "Similar to Win10 Tests x64. Some test cases fail on win-rel (crbug/40622135)",
            ),
        },
    ),
    ssd = None,
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "release|tester",
        short_name = "w11",
    ),
)

ci.builder(
    name = "win-arm64-rel",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Windows ARM64 Release Builder.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                # This is necessary due to child builders running the
                # telemetry_perf_unittests suite.
                "chromium_with_telemetry_dependencies",
                "use_clang_coverage",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "arm64",
            "gpu_tests",
            "release_builder",
            "remoteexec",
            "minimal_symbols",
            "win",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "chrome",
            "chromedriver_group",
        ],
    ),
    builderless = False,
    cores = 16,
    os = os.WINDOWS_DEFAULT,
    tree_closing = True,
    console_view_entry = consoles.console_view_entry(
        category = "release|builder",
        short_name = "a64",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-desktop-engprod@google.com",
    # 3hr (compile time without cache) +
    # 30min (isolate tests) with buffer
    execution_timeout = 5 * time.hour,
)

ci.thin_tester(
    name = "win11-arm64-rel-tests",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Windows11 ARM64 Release Tester.",
    parent = "ci/win-arm64-rel",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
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
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    builder_config_settings = builder_config.ci_settings(
        retry_failed_shards = True,
        retry_invalid_shards = True,
    ),
    targets = targets.bundle(
        targets = [
            "chromium_win10_gtests",
            "chromium_win_rel_isolated_scripts_once",
        ],
        mixins = [
            "win-arm64",
        ],
        per_test_modifications = {
            "browser_tests_no_field_trial": targets.remove(
                reason = "Disabled on similar Windows testers due to crbug/40630866.",
            ),
            "components_browsertests_no_field_trial": targets.remove(
                reason = "Disabled on similar Windows testers due to crbug/40630866.",
            ),
            "interactive_ui_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 6,
                ),
            ),
            "interactive_ui_tests_no_field_trial": targets.remove(
                reason = "Disabled on similar Windows testers due to crbug/40630866.",
            ),
            "pixel_browser_tests": targets.remove(
                reason = [
                    "This target should be removed from any CI only builders.",
                    "Developers can intentionally make UI changes. Without ",
                    "running pixel tests on CQ, those cls will get wrongly ",
                    "reverted by sheriffs.",
                    "When we switch CQ builders(e.g. use Win11 to replace ",
                    "Win10), we also need to update this field.",
                ],
            ),
            "pixel_interactive_ui_tests": targets.remove(
                reason = [
                    "This target should be removed from any CI only builders.",
                    "Developers can intentionally make UI changes. Without ",
                    "running pixel tests on CQ, those cls will get wrongly ",
                    "reverted by sheriffs.",
                    "When we switch CQ builders(e.g. use Win11 to replace ",
                    "Win10), we also need to update this field.",
                ],
            ),
            "sync_integration_tests_no_field_trial": targets.remove(
                reason = "Disabled on similar Windows testers due to crbug/40630866.",
            ),
            "telemetry_perf_unittests": targets.remove(
                reason = "Disabled on similar Windows testers due to crbug/40622135.",
            ),
            "telemetry_unittests": targets.remove(
                reason = "Disabled on similar Windows testers due to crbug/40622135.",
            ),
            "webui_resources_tools_python_unittests": targets.remove(
                reason = "Unneeded; only run on non-cross-compiling bots",
            ),
        },
    ),
    ssd = None,
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "release|tester",
        short_name = "a64",
    ),
    contact_team_email = "chrome-desktop-engprod@google.com",
)

ci.builder(
    name = "win-arm64-dbg",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Windows ARM64 Debug Builder.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.DEBUG,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "arm64",
            "gpu_tests",
            "debug_builder",
            "remoteexec",
            "win",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "all",
        ],
    ),
    cores = 16,
    os = os.WINDOWS_DEFAULT,
    ssd = True,
    tree_closing = True,
    console_view_entry = consoles.console_view_entry(
        category = "debug|builder",
        short_name = "a64",
    ),
    contact_team_email = "chrome-desktop-engprod@google.com",
    execution_timeout = 4 * time.hour,
)

ci.thin_tester(
    name = "win11-arm64-dbg-tests",
    description_html = "Windows11 ARM64 Debug Tester.",
    parent = "ci/win-arm64-dbg",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.DEBUG,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "chromium_win_gtests",
            "chromium_win_dbg_isolated_scripts",
        ],
        mixins = [
            "win-arm64",
        ],
        per_test_modifications = {
            "blink_web_tests": targets.remove(
                reason = "Not enabled on dbg due to resource limits.",
            ),
            "blink_wpt_tests": targets.remove(
                reason = "Not enabled on dbg due to resource limits.",
            ),
            "chrome_wpt_tests": targets.remove(
                reason = "Not enabled on dbg due to resource limits.",
            ),
            "headless_shell_wpt_tests": targets.remove(
                reason = "Not enabled on dbg due to resource limits.",
            ),
            "browser_tests": targets.remove(
                reason = "Disabled due to failing test suites (crbug/40565753)",
            ),
            "content_browsertests": targets.mixin(
                swarming = targets.swarming(
                    shards = 16,
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 18,
                ),
            ),
            "leveldb_unittests": targets.mixin(
                args = [
                    "--test-launcher-timeout=90000",
                ],
            ),
            "telemetry_perf_unittests": targets.remove(
                reason = "Disabled on similar Windows testers due to crbug/40622135.",
            ),
            "telemetry_unittests": targets.remove(
                reason = "Disabled on similar Windows testers due to crbug/40622135.",
            ),
        },
    ),
    ssd = None,
    # TODO(crbug.com/40877793): Enable gardening when stable and green.
    gardener_rotations = args.ignore_default(None),
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "debug|tester",
        short_name = "a64",
    ),
    contact_team_email = "chrome-desktop-engprod@google.com",
)

ci.builder(
    name = "Windows deterministic",
    description_html = "Verifies that Windows x86 release builds are deterministic.",
    executable = "recipe:swarming/deterministic_build",
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "remoteexec",
            "x86",
            "minimal_symbols",
            "win",
        ],
    ),
    builderless = False,
    cores = 32,
    os = os.WINDOWS_DEFAULT,
    ssd = True,
    console_view_entry = consoles.console_view_entry(
        category = "misc",
        short_name = "det",
    ),
    execution_timeout = 12 * time.hour,
)

ci.builder(
    name = "linux-win-cross-rel",
    description_html = "Linux to Windows cross compile.<br/>" +
                       "It builds with the same GN args with " + linkify_builder("ci", "Win x64 Builder", "chromium") +
                       ", and runs the same test suites with " + linkify_builder("ci", "Win10 Tests x64", "chromium"),
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "win",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
            host_platform = builder_config.host_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "ci/Win x64 Builder",
            "win_cross",
        ],
    ),
    targets = targets.bundle(
        # TODO: crbug.com/346921029 - Support the same test suites with
        # Win10 Tests x64.
        targets = [
            "chromium_win10_gtests",
            "chromium_win_rel_isolated_scripts_once",
            "chromium_win_scripts",
        ],
        additional_compile_targets = [
            "all",
        ],
        mixins = [
            "win10",
            "x86-64",
        ],
        per_test_modifications = {
            "blink_web_tests": targets.mixin(
                swarming = targets.swarming(
                    # Shadow Win10 Tests x64; Blink baselines depend on the CPU.
                    dimensions = {
                        "cpu": "x86-64-Sapphire_Rapids_GCE",
                    },
                    shards = 12,
                ),
            ),
            "grit_python_unittests": targets.remove(
                reason = "TODO: crbug.com/346921029 - fix broken tests.",
            ),
            "browser_tests": targets.mixin(
                swarming = targets.swarming(
                    # Shadow Win10 Tests x64's shard count
                    shards = 55,
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                # Shadow Win10 Tests x64
                swarming = targets.swarming(
                    shards = 9,
                ),
            ),
            "interactive_ui_tests_no_field_trial": targets.mixin(
                # Shadow Win10 Tests x64
                swarming = targets.swarming(
                    shards = 4,
                ),
            ),
            "metrics_python_tests": targets.remove(
                reason = "TODO: crbug.com/347165944 - Fix missing dirmd.exe on Linux.",
            ),
            "mini_installer_tests": targets.remove(
                reason = [
                    "TODO: crbug.com/346921029: support mini_installer_tests",
                    "The label \"//chrome/test/mini_installer:mini_installer_tests(//build/toolchain/win:win_clang_x64)\" ",
                    "isn't a target.",
                    "https://ci.chromium.org/ui/p/chromium/builders/try/linux-win-cross-rel/44/overview",
                ],
            ),
            "telemetry_desktop_minidump_unittests": targets.remove(
                reason = "TODO: crbug.com/347165944 - Fix missing dirmd.exe on Linux.",
            ),
            "telemetry_gpu_unittests": targets.remove(
                reason = "TODO: crbug.com/347165944 - Fix missing dirmd.exe on Linux.",
            ),
            "telemetry_perf_unittests": targets.remove(
                reason = "Shadow Win10 Tests x64.",
            ),
            "telemetry_unittests": targets.remove(
                reason = "Shadow Win10 Tests x64.",
            ),
            "webui_resources_tools_python_unittests": targets.remove(
                reason = "Unneeded; only run on non-cross-compiling bots",
            ),
        },
    ),
    cores = 32,
    os = os.LINUX_DEFAULT,
    ssd = None,
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "misc",
        short_name = "lxw",
    ),
    contact_team_email = "chrome-build-team@google.com",
    execution_timeout = 4 * time.hour,
)

ci.builder(
    name = "win-webdriver-bidi-rel",
    description_html = "Builder for WebDriver BiDi implementation",
    builder_spec = builder_config.copy_from("ci/Win x64 Builder"),
    gn_args = "ci/Win x64 Builder",
    targets = targets.bundle(
        targets = [
            "webdriver_bidi_e2e_tests",
            "webdriver_bidi_unittests",
        ],
        mixins = [
            "x86-64",
            "win10",
        ],
        per_test_modifications = {
            "webdriver_bidi_e2e_tests": [
                targets.mixin(
                    swarming = targets.swarming(
                        shards = 8,
                    ),
                ),
                # TODO(crbug.com/579036421): Remove once e4 failures are fixed.
                "e2-standard-8",
            ],
        },
    ),
    ssd = None,
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "webdriver",
        short_name = "bidi",
    ),
    contact_team_email = "chrome-devtools@google.com",
)
