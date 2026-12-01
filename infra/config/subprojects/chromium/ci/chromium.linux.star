# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Definitions of builders in the chromium.linux builder group."""

load("@chromium-luci//args.star", "args")
load("@chromium-luci//branches.star", "branches")
load("@chromium-luci//builder_config.star", "builder_config")
load("@chromium-luci//builder_health_indicators.star", "health_spec")
load("@chromium-luci//builders.star", "builders", "os")
load("@chromium-luci//ci.star", "ci")
load("@chromium-luci//consoles.star", "consoles")
load("@chromium-luci//gn_args.star", "gn_args")
load("@chromium-luci//html.star", "linkify")
load("@chromium-luci//targets.star", "targets")
load("//lib/ci_constants.star", "ci_constants")
load("//lib/gardener_rotations.star", "gardener_rotations")
load("//lib/siso.star", "siso")

ci.defaults.set(
    executable = ci_constants.DEFAULT_EXECUTABLE,
    builder_group = "chromium.linux",
    builder_config_settings = builder_config.ci_settings(
        retry_failed_shards = True,
    ),
    pool = ci_constants.DEFAULT_POOL,
    cores = 8,
    os = os.LINUX_DEFAULT,
    ssd = None,
    gardener_rotations = gardener_rotations.CHROMIUM,
    tree_closing = True,
    tree_closing_notifiers = ci_constants.DEFAULT_TREE_CLOSING_NOTIFIERS,
    main_console_view = "main",
    execution_timeout = ci_constants.DEFAULT_EXECUTION_TIMEOUT,
    experiments = {
        "chromium_tests.resultdb_module": 100,
    },
    health_spec = health_spec.default(),
    notifies = ["chromium.linux"],
    service_account = ci_constants.DEFAULT_SERVICE_ACCOUNT,
    shadow_service_account = ci_constants.DEFAULT_SHADOW_SERVICE_ACCOUNT,
    siso_project = siso.project.DEFAULT_TRUSTED,
    siso_remote_jobs = siso.remote_jobs.HIGH_JOBS_FOR_CI,
    siso_remote_linking = True,
)

consoles.console_view(
    name = "chromium.linux",
    branch_selector = branches.selector.LINUX_BRANCHES,
    ordering = {
        None: ["release", "debug", "arm64"],
        "release": consoles.ordering(short_names = ["bld", "tst", "nsl", "gcc"]),
        "cast": ["arm", "arm64", "x64"],
    },
)

targets.builder_defaults.set(
    mixins = ["chromium-tester-service-account"],
)

ci.builder(
    name = "linux-cast-arm-rel",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Run Linux and Cast Receiver build on Linux ARM",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "arm",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium_clang",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 32,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "cast_linux",
            "cast_release",
            "remoteexec",
            "arm",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_cast_receiver",
        ],
    ),
    tree_closing = True,
    console_view_entry = consoles.console_view_entry(
        category = "cast",
        short_name = "arm32rel",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "cast-eng@google.com",
)

ci.builder(
    name = "linux-cast-arm64-rel",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Run Linux and Cast Receiver build on Linux ARM64",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "arm64",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium_clang",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "cast_linux",
            "cast_release",
            "remoteexec",
            "arm64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_cast_receiver",
        ],
    ),
    tree_closing = True,
    console_view_entry = consoles.console_view_entry(
        category = "cast",
        short_name = "arm64rel",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "cast-eng@google.com",
)

ci.builder(
    name = "linux-cast-x64-dbg",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Run Linux and Cast Receiver tests on Linux x64 Debug",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium_clang",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.DEBUG,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "cast_linux",
            "cast_debug",
            "remoteexec",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_cast_receiver",
            "chromium_linux_cast_receiver_gtests",
        ],
    ),
    tree_closing = True,
    console_view_entry = consoles.console_view_entry(
        category = "cast",
        short_name = "x64dbg",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "cast-eng@google.com",
)

ci.builder(
    name = "linux-cast-x64-rel",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Run Linux and Cast Receiver tests on Linux x64 Release",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium_clang",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "cast_linux",
            "cast_release",
            "remoteexec",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_cast_receiver",
            "chromium_linux_cast_receiver_gtests",
        ],
    ),
    tree_closing = True,
    console_view_entry = consoles.console_view_entry(
        category = "cast",
        short_name = "x64rel",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "cast-eng@google.com",
)

ci.builder(
    name = "Deterministic Linux",
    description_html = "Verifies that Linux x64 release builds are deterministic.",
    executable = "recipe:swarming/deterministic_build",
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "remoteexec",
            "minimal_symbols",
            "linux",
            "x64",
        ],
    ),
    builderless = False,
    ssd = True,
    # Don't use the default tree closer, which filters by step name, and instead
    # enable tree closing for any step failure.
    tree_closing_notifiers = args.ignore_default(["close-on-any-step-failure"]),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "det",
    ),
    contact_team_email = "chrome-build-team@google.com",
    execution_timeout = 6 * time.hour,
    notifies = ["Deterministic Linux"],
    # crbug.com/528174631: Deterministic builder needs to download all remote
    # outputs to compare them.
    siso_output_local_strategy = "full",
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

ci.builder(
    name = "Deterministic Linux (dbg)",
    description_html = "Verifies that Linux x64 debug builds are deterministic.",
    executable = "recipe:swarming/deterministic_build",
    gn_args = {
        "local": gn_args.config(
            configs = ["debug_builder", "linux", "x64"],
        ),
        "remoteexec": gn_args.config(
            configs = ["debug_builder", "remoteexec", "linux", "x64"],
        ),
    },
    cores = 32,
    # This builder uses almost as much disk space as is available on a standard
    # VM, which causes issues if there are any caches from other builders. So,
    # target higher disk space instances.
    free_space = builders.free_space.high,
    console_view_entry = consoles.console_view_entry(
        category = "debug|builder",
        short_name = "det",
    ),
    contact_team_email = "chrome-build-team@google.com",
    execution_timeout = 7 * time.hour,
    # crbug.com/528174631: Deterministic builder needs to download all remote
    # outputs to compare them.
    siso_output_local_strategy = "full",
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

ci.builder(
    name = "Leak Detection Linux",
    description_html = "Builds and runs memory leak detection tests on Linux x64 release builds.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(config = "chromium"),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "remoteexec",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "leak_detection_isolated_scripts",
        ],
        mixins = [
            "linux-jammy",
        ],
    ),
    gardener_rotations = args.ignore_default(None),
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        console_view = "chromium.fyi",
        category = "linux",
        short_name = "lk",
    ),
    main_console_view = None,
    notifies = args.ignore_default([]),
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

ci.builder(
    name = "Linux Builder",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Compiles Linux x64 release builds for triggered testers.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "use_clang_coverage",
                # This is necessary due to child builders running the
                # telemetry_perf_unittests suite.
                "chromium_with_telemetry_dependencies",
                # Checks out the snap runtime libraries, which also turns on
                # building the snap package (the `enable_snap_package` GN arg
                # defaults to `checkout_snap_runtime`).
                "checkout_snap_runtime",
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
        # Also enables the check on linux-rel, which mirrors this builder.
        # "ci/GPU Linux Builder" sets the same value for mirroring.
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "gpu_tests",
            "release_builder",
            "remoteexec",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_scripts",
        ],
        additional_compile_targets = [
            "all",
        ],
        mixins = [
            "isolate_profile_data",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "bld",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-linux-engprod@google.com",
)

ci.builder(
    name = "Linux Builder (dbg)",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Compiles Linux x64 debug builds for triggered testers.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                # This is necessary due to child builders running the
                # telemetry_perf_unittests suite.
                "chromium_with_telemetry_dependencies",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.DEBUG,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "gpu_tests",
            "debug_builder",
            "remoteexec",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "all",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "debug|builder",
        short_name = "64",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-linux-engprod@google.com",
    siso_remote_jobs = siso.remote_jobs.HIGH_JOBS_FOR_CI,
)

ci.builder(
    name = "linux-arm64-rel",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Linux ARM64 Release builder.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "arm64",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "remoteexec",
            "minimal_symbols",
            "linux",
            "arm64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_gtests",
        ],
        mixins = [
            "linux-jammy",
            "arm64",
            "gce",  # So as not to take up baremetal arm bots for VM testing.
        ],
        per_test_modifications = {
            "browser_tests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/linux-arm64-rel.browser_tests.filter",
                ],
            ),
            "content_browsertests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/linux-arm64-rel.content_browsertests.filter",
                ],
            ),
            "interactive_ui_tests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/linux-arm64-rel.interactive_ui_tests.filter",
                ],
                swarming = targets.swarming(
                    shards = 5,
                ),
            ),
            "sync_integration_tests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/linux-arm64-rel.sync_integration_tests.filter",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    os = os.LINUX_DEFAULT,
    # TODO(crbug.com/536928103): Enable gardening after verifying stability on CI.
    gardener_rotations = args.ignore_default(None),
    console_view_entry = consoles.console_view_entry(
        category = "arm64",
        short_name = "rel",
    ),
    contact_team_email = "chrome-linux-engprod@google.com",
    execution_timeout = 4 * time.hour,
)

ci.builder(
    name = "linux-arm64-dbg",
    description_html = "Linux ARM64 Debug builder.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "arm64",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.DEBUG,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "debug_builder",
            "remoteexec",
            "linux",
            "arm64",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "all",
        ],
    ),
    cores = 32,
    ssd = True,
    console_view_entry = consoles.console_view_entry(
        category = "arm64",
        short_name = "bld",
    ),
    contact_team_email = "chrome-linux-engprod@google.com",
    execution_timeout = 6 * time.hour,
)

ci.thin_tester(
    name = "linux-arm64-dbg-tests",
    description_html = "Linux ARM64 Debug tests.",
    parent = "ci/linux-arm64-dbg",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "arm64",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.DEBUG,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_gtests",
        ],
        mixins = [
            "linux-jammy",
            "arm64",
            "gce",  # So as not to take up baremetal arm bots for VM testing.
            # TODO(crbug.com/493903786): Can remove the increased expirations
            # if/when the full resources are delivered.
            "very_limited_capacity_bot",
        ],
        per_test_modifications = {
            "browser_tests": targets.mixin(
                swarming = targets.swarming(
                    # TODO(crbug.com/493903786): Drop back down to 1h timeout
                    # after resources are deployed.
                    hard_timeout_sec = 7200,
                    shards = 40,
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 24,
                ),
            ),
            "sync_integration_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 5,
                ),
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.DEBUG,
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "arm64",
        short_name = "dbg",
    ),
    contact_team_email = "chrome-linux-engprod@google.com",
    execution_timeout = 6 * time.hour,
)

ci.builder(
    name = "linux-arm64-wayland-rel",
    description_html = "Linux ARM64 Wayland Release builder.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "arm64",
                "checkout_mutter",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "gpu_tests",
            "release_builder",
            "remoteexec",
            "minimal_symbols",
            "linux_wayland",
            "ozone_headless",
            "arm64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "chromium_gtests_for_linux_wayland_mutter",
        ],
        mixins = [
            targets.mixin(
                args = [
                    "--no-xvfb",
                    "--use-mutter",
                    "--ozone-platform=wayland",
                ],
            ),
            "linux-jammy",
            "arm64",
            "gce",
        ],
        per_test_modifications = {
            "browser_tests": targets.mixin(
                args = [
                    "--mutter-display=1280x800",
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.browser_tests_mutter.filter;../../testing/buildbot/filters/linux-arm64-wayland-rel.browser_tests.filter",
                ],
                swarming = targets.swarming(
                    shards = 20,
                ),
            ),
            "content_browsertests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/linux-arm64-wayland-rel.content_browsertests.filter",
                ],
            ),
            "interactive_ui_tests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.interactive_ui_tests_mutter.filter;../../testing/buildbot/filters/linux-arm64-wayland-rel.interactive_ui_tests.filter",
                ],
                swarming = targets.swarming(
                    shards = 24,
                ),
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    os = os.LINUX_DEFAULT,
    ssd = None,
    # TODO(crbug.com/536934845): Enable gardening, tree closing, notifications,
    # and release branches after verifying stability on CI.
    gardener_rotations = args.ignore_default(None),
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "arm64",
        short_name = "wl",
    ),
    contact_team_email = "chrome-linux-engprod@google.com",
    execution_timeout = 10 * time.hour,
    notifies = args.ignore_default([]),
)

ci.builder(
    name = "Linux Builder (Wayland)",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Compiles Linux x64 Wayland release builds for triggered testers.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "checkout_mutter",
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
    gn_args = gn_args.config(
        configs = [
            "gpu_tests",
            "release_builder",
            "remoteexec",
            "linux_wayland",
            "ozone_headless",
            "x64",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = "chrome",
    ),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "bld-wl",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-linux-engprod@google.com",
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

ci.thin_tester(
    name = "linux-no-initial-webui-rel",
    description_html = "Runs tests with Initial WebUI disabled to check legacy UI path. See b/505579819.",
    parent = "ci/Linux Builder",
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
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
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
            "linux-jammy",
        ],
        per_test_modifications = {
            "browser_tests": targets.mixin(
                args = [
                    "--disable-features=InitialWebUI,WebUIReloadButton,SkipIPCChannelPausingForNonGuests,WebUIInProcessResourceLoadingV2,InitialWebUISyncNavStartToCommit",
                ],
                swarming = targets.swarming(
                    shards = 20,
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                args = [
                    "--disable-features=InitialWebUI,WebUIReloadButton,SkipIPCChannelPausingForNonGuests,WebUIInProcessResourceLoadingV2,InitialWebUISyncNavStartToCommit",
                ],
                swarming = targets.swarming(
                    shards = 4,
                ),
            ),
            "unit_tests": targets.mixin(
                args = [
                    "--disable-features=InitialWebUI,WebUIReloadButton,SkipIPCChannelPausingForNonGuests,WebUIInProcessResourceLoadingV2,InitialWebUISyncNavStartToCommit",
                ],
            ),
        },
    ),
    console_view_entry = consoles.console_view_entry(
        category = "linux",
        short_name = "no-webui",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-webium-product-eng@google.com",
)

ci.thin_tester(
    name = "Linux Tests",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Runs standard Chromium test suites against Linux x64 release builds.",
    parent = "ci/Linux Builder",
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
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_gtests",
            "chromium_linux_rel_isolated_scripts_once",
            "gtests_once",
        ],
        mixins = [
            "isolate_profile_data",
            "linux-jammy",
        ],
        per_test_modifications = {
            "blink_web_tests": targets.mixin(
                args = [
                    "--additional-env-var=LLVM_PROFILE_FILE=${ISOLATED_OUTDIR}/profraw/default-%2m.profraw",
                ],
                swarming = targets.swarming(
                    # Move to faster machine types to reduce capacity impact.
                    # TODO(crbug.com/541675870): Can remove this if/when
                    # everything's been migrated.
                    optional_dimensions = {
                        30: {
                            "cpu": "x86-64-e4",
                        },
                    },
                    shards = 8,
                ),
            ),
            "blink_wpt_tests": targets.mixin(
                args = [
                    "--additional-env-var=LLVM_PROFILE_FILE=${ISOLATED_OUTDIR}/profraw/default-%2m.profraw",
                ],
                enable_rts_filtering = True,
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
                    shards = 20,
                ),
            ),
            "chrome_wpt_tests": targets.mixin(
                enable_rts_filtering = True,
            ),
            "components_unittests": targets.mixin(
                enable_rts_filtering = True,
            ),
            "content_browsertests": targets.mixin(
                ci_only = True,
            ),
            "devtools_api_tests": targets.mixin(
                experiment_percentage = 1,
            ),
            "devtools_e2e_tests": targets.mixin(
                experiment_percentage = 1,
                swarming = targets.swarming(
                    shards = 8,
                ),
            ),
            "devtools_node_unit_tests": targets.mixin(
                experiment_percentage = 1,
            ),
            "devtools_unit_tests": targets.mixin(
                experiment_percentage = 1,
                swarming = targets.swarming(
                    shards = 4,
                ),
            ),
            "headless_shell_wpt_tests": targets.mixin(
                swarming = targets.swarming(
                    # Move to faster machine types to reduce capacity impact.
                    # TODO(crbug.com/541675870): Can remove this if/when
                    # everything's been migrated.
                    optional_dimensions = {
                        30: {
                            "cpu": "x86-64-e4",
                        },
                    },
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                swarming = targets.swarming(
                    # Move to faster machine types to reduce capacity impact.
                    # TODO(crbug.com/541675870): Can remove this if/when
                    # everything's been migrated.
                    optional_dimensions = {
                        30: {
                            "cpu": "x86-64-e4",
                        },
                    },
                ),
            ),
            "sync_integration_tests": targets.mixin(
                enable_rts_filtering = True,
            ),
            "not_site_per_process_blink_web_tests": targets.mixin(
                args = [
                    "--additional-env-var=LLVM_PROFILE_FILE=${ISOLATED_OUTDIR}/profraw/default-%2m.profraw",
                ],
            ),
            "not_site_per_process_blink_wpt_tests": targets.mixin(
                ci_only = True,
            ),
            "not_site_per_process_headless_shell_wpt_tests": targets.mixin(
                swarming = targets.swarming(
                    # Move to faster machine types to reduce capacity impact.
                    # TODO(crbug.com/541675870): Can remove this if/when
                    # everything's been migrated.
                    optional_dimensions = {
                        30: {
                            "cpu": "x86-64-e4",
                        },
                    },
                ),
            ),
            "telemetry_perf_unittests": targets.mixin(
                args = [
                    "--xvfb",
                    "--jobs=1",
                ],
            ),
            "webdriver_wpt_tests": targets.mixin(
                ci_only = True,
            ),
            "webdriver_bidi_e2e_tests": [
                targets.mixin(
                    experiment_percentage = 10,
                    # The test depends on //chrome, so gn analyze selects it
                    # for almost any browser change. Only run it on try
                    # builders when WebDriver BiDi, ChromeDriver or the common
                    # CDP backend is touched. CI builders always run it.
                    location_filters = [
                        "third_party/chromium-bidi/.+",
                        "chrome/test/chromedriver/.+",
                        "content/browser/devtools/.+",
                        "chrome/browser/devtools/.+",
                        "third_party/blink/public/devtools_protocol/.+",
                        "third_party/blink/renderer/core/inspector/.+",
                    ],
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
        },
    ),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "tst",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-linux-engprod@google.com",
    # TODO(crbug.com/40197817): Roll this out more broadly.
    resultdb_bigquery_exports = [
        resultdb.export_text_artifacts(
            bq_table = "chrome-luci-data.chromium.ci_text_artifacts",
            predicate = resultdb.artifact_predicate(
                # Only archive output snippets since some tests can generate
                # very large supplementary files.
                content_type_regexp = "snippet",
            ),
        ),
    ],
)

ci.thin_tester(
    name = "Linux Tests (dbg)(1)",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Runs standard Chromium test suites against Linux x64 debug builds.",
    parent = "ci/Linux Builder (dbg)",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.DEBUG,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_gtests",
            "chromium_linux_dbg_isolated_scripts",
        ],
        mixins = [
            "linux-jammy",
        ],
        per_test_modifications = {
            "blink_web_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 15,
                ),
            ),
            "browser_tests": [
                targets.mixin(
                    # crbug.com/1066161
                    # crbug.com/1459645
                    # crbug.com/1508286
                    # crbug.com/404871436
                    swarming = targets.swarming(
                        shards = 152,
                    ),
                ),
                "no_ssd",
            ],
            "content_browsertests": targets.mixin(
                # crbug.com/1508286
                # crbug.com/404871436
                swarming = targets.swarming(
                    shards = 13,
                ),
            ),
            "content_unittests": targets.mixin(
                swarming = targets.swarming(
                    shards = 4,
                ),
            ),
            "headless_shell_wpt_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 26,
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.interactive_ui_tests.filter",
                ],
                # Slow on certain debug builders, see crbug.com/1513713.
                swarming = targets.swarming(
                    shards = 41,
                ),
            ),
            "leveldb_unittests": targets.mixin(
                args = [
                    "--test-launcher-timeout=90000",
                ],
            ),
            "net_unittests": targets.mixin(
                # The suite runs signficantly slower on linux dbg, so increase shards.
                swarming = targets.swarming(
                    shards = 2,
                ),
            ),
            # TODO(dpranke): Should we be running this step on Linux Tests (dbg)(1)?
            "not_site_per_process_blink_web_tests": targets.remove(
                reason = "removal was present before migration to starlark",
            ),
            "not_site_per_process_headless_shell_wpt_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 24,
                ),
            ),
            "sync_integration_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 16,
                ),
            ),
            "telemetry_perf_unittests": [
                targets.mixin(
                    args = [
                        "--xvfb",
                        "--jobs=1",
                    ],
                ),
                "no_ssd",
            ],
            "unit_tests": targets.mixin(
                # The suite runs signficantly slower on linux dbg, so increase shards.
                swarming = targets.swarming(
                    shards = 2,
                ),
            ),
            "webdriver_wpt_tests": targets.mixin(
                args = [
                    "--debug",
                ],
                swarming = targets.swarming(
                    shards = 12,
                ),
            ),
        },
    ),
    console_view_entry = consoles.console_view_entry(
        category = "debug|tester",
        short_name = "64",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-linux-engprod@google.com",
    experiments = {
        "luci.buildbucket.run_in_turboci": 100,
        "luci.buildbucket.run_in_turboci.grpc_client": 100,
    },
)

ci.thin_tester(
    name = "linux-wayland-weston-rel-tests",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html =
        "Runs Wayland tests on Weston. See the {} for details.".format(
            linkify(
                "https://chromium.googlesource.com/chromium/src/+/main/docs/ozone_overview.md#wayland",
                "ozone wayland doc",
            ),
        ),
    parent = "ci/Linux Builder (Wayland)",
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
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "chromium_linux_gtests",
        ],
        mixins = [
            targets.mixin(
                args = [
                    "--no-xvfb",
                    "--use-weston",
                    "--ozone-platform=wayland",
                ],
            ),
            "linux-jammy",
            "isolate_profile_data",
        ],
        per_test_modifications = {
            # https://crbug.com/1084469
            "browser_tests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.browser_tests_weston.filter",
                ],
                swarming = targets.swarming(
                    shards = 20,
                ),
            ),
            "content_browsertests": targets.mixin(
            ),
            "content_unittests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.content_unittests_weston.filter",
                ],
            ),
            "headless_browsertests": targets.remove(
                reason = "Wayland bot doesn't support headless mode",
            ),
            "interactive_ui_tests": targets.mixin(
                # https://crbug.com/1192997
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.interactive_ui_tests_weston.filter",
                    # TODO(crbug.com/334413759) Until bubble subsurfaces can be
                    # properly tested using weston, disable the feature when
                    # running tests there.
                    "--disable-accelerated-subwindows-for-testing",
                ],
                swarming = targets.swarming(
                    shards = 10,
                ),
            ),
            "ozone_x11_unittests": targets.remove(
                reason = "x11 tests don't make sense for wayland",
            ),
            # https://crbug.com/1184127
            "unit_tests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.unit_tests_wayland.filter",
                ],
                swarming = targets.swarming(
                    shards = 4,
                ),
            ),
            "views_unittests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.wayland_views_unittests.filter",
                ],
            ),
        },
    ),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "tst-wl",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-linux-engprod@google.com",
)

ci.thin_tester(
    name = "linux-wayland-mutter-rel-tests",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html =
        "Runs Wayland tests on Mutter. See the {} for details.".format(
            linkify(
                "https://chromium.googlesource.com/chromium/src/+/main/docs/ozone_overview.md#wayland",
                "ozone wayland doc",
            ),
        ),
    parent = "ci/Linux Builder (Wayland)",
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
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    targets = targets.bundle(
        targets = [
            "chromium_gtests_for_linux_wayland_mutter",
        ],
        mixins = [
            targets.mixin(
                args = [
                    "--no-xvfb",
                    "--use-mutter",
                    "--ozone-platform=wayland",
                ],
            ),
            "linux-noble",
            "isolate_profile_data",
        ],
        per_test_modifications = {
            # https://crbug.com/1084469
            "browser_tests": targets.mixin(
                args = [
                    # crbug.com/414750476 PDF extension tests fail with the
                    # default 1920x1200 resolution used for mutter.
                    "--mutter-display=1280x800",
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.browser_tests_mutter.filter",
                ],
                swarming = targets.swarming(
                    expiration_sec = 18000,
                    hard_timeout_sec = 14400,
                    shards = 46,
                ),
            ),
            "content_browsertests": targets.mixin(
                swarming = targets.swarming(
                    expiration_sec = 18000,
                    hard_timeout_sec = 14400,
                    shards = 8,
                ),
            ),
            "interactive_ui_tests": targets.mixin(
                # https://crbug.com/1192997
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/ozone-linux.interactive_ui_tests_mutter.filter",
                ],
                swarming = targets.swarming(
                    expiration_sec = 18000,
                    hard_timeout_sec = 14400,
                    shards = 12,
                ),
            ),
        },
    ),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "tst-mt",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-linux-engprod@google.com",
)

# For documentation, see //services/network/README.md.
ci.builder(
    name = "Network Service Linux",
    description_html = "Builds and runs extra Network Service test suites on Linux x64 release builds.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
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
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "remoteexec",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "network_service_extra_gtests",
        ],
        mixins = [
            "linux-jammy",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "nsl",
    ),
    contact_team_email = "chrome-linux-engprod@google.com",
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

ci.builder(
    name = "linux-oi-rel",
    description_html = "This builder runs key test suites with OriginKeyedProcessesByDefault (OriginIsolation) enabled, to provide test coverage with the feature enabled.",
    parent = "ci/Linux Builder",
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
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    targets = targets.bundle(
        name = "linux_oi_tests",
        targets = [
            "browser_tests",
            "unit_tests",
            "content_browsertests",
            "content_unittests",
            "blink_web_tests",
            "blink_wpt_tests",
            "chrome_wpt_tests",
        ],
        mixins = [
            "linux-jammy",
        ],
        per_test_modifications = {
            "browser_tests": targets.mixin(
                args = [
                    "--enable-features=OriginKeyedProcessesByDefault",
                ],
                swarming = targets.swarming(
                    shards = 33,
                ),
            ),
            "unit_tests": targets.mixin(
                args = [
                    "--enable-features=OriginKeyedProcessesByDefault",
                ],
                # Default shards = 1 should be ok here.
            ),
            "content_browsertests": targets.mixin(
                args = [
                    "--enable-features=OriginKeyedProcessesByDefault",
                ],
                swarming = targets.swarming(
                    shards = 8,
                ),
            ),
            "content_unittests": targets.mixin(
                args = [
                    "--enable-features=OriginKeyedProcessesByDefault",
                ],
                # Default shards = 1 should be ok here.
            ),
            "blink_web_tests": targets.mixin(
                args = [
                    "--additional-driver-flag=--enable-features=OriginKeyedProcessesByDefault",
                ],
                swarming = targets.swarming(
                    shards = 9,
                ),
            ),
            "blink_wpt_tests": targets.mixin(
                args = [
                    "--additional-driver-flag=--enable-features=OriginKeyedProcessesByDefault",
                ],
                swarming = targets.swarming(
                    shards = 2,
                ),
            ),
            "chrome_wpt_tests": targets.mixin(
                args = [
                    "--additional-driver-flag=--enable-features=OriginKeyedProcessesByDefault",
                ],
                # Default shards = 1 should be ok here.
            ),
        },
    ),
    console_view_entry = consoles.console_view_entry(
        category = "OriginIsolation",
        short_name = "oi",
    ),
    contact_team_email = "chrome-security-architecture@google.com",
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

ci.builder(
    name = "linux-bfcache-rel",
    description_html = "Builds and runs tests with Back-Forward Cache (bfcache) enabled on Linux x64 release builds.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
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
    gn_args = gn_args.config(
        configs = [
            "release_builder_blink",
            "remoteexec",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "bfcache_linux_gtests",
            "chromium_blink_isolated_scripts",
        ],
        mixins = [
            "linux-jammy",
        ],
        per_test_modifications = {
            "blink_wpt_tests": targets.mixin(
                args = [
                    # TODO(crbug.com/40200069): Re-enable the test.
                    "--ignore-tests=external/wpt/html/browsers/browsing-the-web/back-forward-cache/events.html",
                ],
            ),
        },
    ),
    console_view_entry = consoles.console_view_entry(
        category = "bfcache",
        short_name = "bfc",
    ),
    contact_team_email = "chrome-linux-engprod@google.com",
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

ci.builder(
    name = "linux-extended-tracing-rel",
    description_html = "Builds Chromium with extended tracing enabled on Linux x64 release builds.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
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
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "remoteexec",
            "extended_tracing",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "all",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "trc",
    ),
    contact_team_email = "chrome-linux-engprod@google.com",
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

ci.builder(
    name = "linux-gcc-rel",
    description_html = "This builder builds only empty_main target to ensure GN config works with is_clang=false.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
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
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "minimal_symbols",
            "no_clang",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "empty_main",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "release",
        short_name = "gcc",
    ),
    contact_team_email = "build@chromium.org",
)

ci.builder(
    name = "linux-no-modules-compile-rel",
    branch_selector = branches.selector.MAIN,
    description_html = "Experimental compile with use_clang_modules=false.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(config = "chromium"),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 64,
            target_platform = builder_config.target_platform.LINUX,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "ci/Linux Builder",
            "no_clang_modules",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "all",
        ],
    ),
    gardener_rotations = args.ignore_default(None),
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        console_view = "chromium.fyi",
        category = "linux",
        short_name = "mod",
    ),
    main_console_view = None,
    contact_team_email = "chrome-build-team@google.com",
    execution_timeout = 6 * time.hour,
    notifies = args.ignore_default([]),
    siso_keep_going = 0,
)

ci.builder(
    name = "linux-v4l2-codec-rel",
    branch_selector = branches.selector.MAIN,
    description_html = "Compiles Chromium and V4L2 test targets with Video4Linux2 (V4L2) hardware video codec support enabled on Linux x64 release builds.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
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
    gn_args = gn_args.config(
        configs = [
            "v4l2_codec",
            "chrome_with_codecs",
            "release_builder",
            "remoteexec",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        additional_compile_targets = [
            "image_processor_perf_test",
            "video_decode_accelerator_tests",
            "video_decode_accelerator_perf_tests",
            "video_encode_accelerator_tests",
            "video_encode_accelerator_perf_tests",
            "v4l2_stateless_decoder",
            "v4l2_unittest",
        ],
    ),
    tree_closing = False,
    console_view_entry = consoles.console_view_entry(
        category = "linux",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.builder(
    name = "linux-webdriver-bidi-rel",
    description_html = "Builder for WebDriver BiDi implementation",
    builder_spec = builder_config.copy_from("ci/Linux Builder"),
    gn_args = "ci/Linux Builder",
    targets = targets.bundle(
        targets = [
            "webdriver_bidi_e2e_tests",
            "webdriver_bidi_unittests",
        ],
        mixins = [
            "linux-jammy",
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
    console_view_entry = consoles.console_view_entry(
        category = "webdriver",
        short_name = "bidi",
    ),
    cq_mirrors_console_view = "mirrors",
    contact_team_email = "chrome-devtools@google.com",
)
