# Copyright 2022 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Definitions of builders in the chromium.fuchsia builder group."""

load("@chromium-luci//branches.star", "branches")
load("@chromium-luci//builder_config.star", "builder_config")
load("@chromium-luci//builder_health_indicators.star", "health_spec")
load("@chromium-luci//builders.star", "free_space", "os")
load("@chromium-luci//ci.star", "ci")
load("@chromium-luci//consoles.star", "consoles")
load("@chromium-luci//gn_args.star", "gn_args")
load("@chromium-luci//targets.star", "targets")
load("//lib/ci_constants.star", "ci_constants")
load("//lib/gardener_rotations.star", "gardener_rotations")
load("//lib/siso.star", "siso")

ci.defaults.set(
    executable = ci_constants.DEFAULT_EXECUTABLE,
    builder_group = "chromium.fuchsia",
    builder_config_settings = builder_config.ci_settings(
        retry_failed_shards = True,
    ),
    pool = ci_constants.DEFAULT_POOL,
    cores = 8,
    os = os.LINUX_DEFAULT,
    gardener_rotations = gardener_rotations.CHROMIUM,
    tree_closing = True,
    tree_closing_notifiers = ci_constants.DEFAULT_TREE_CLOSING_NOTIFIERS,
    main_console_view = "main",
    cq_mirrors_console_view = "mirrors",
    execution_timeout = ci_constants.DEFAULT_EXECUTION_TIMEOUT,
    experiments = {
        "chromium_tests.resultdb_module": 100,
    },
    health_spec = health_spec.default(),
    notifies = ["cr-fuchsia"],
    service_account = ci_constants.DEFAULT_SERVICE_ACCOUNT,
    shadow_service_account = ci_constants.DEFAULT_SHADOW_SERVICE_ACCOUNT,
    siso_project = siso.project.DEFAULT_TRUSTED,
    siso_remote_jobs = siso.remote_jobs.HIGH_JOBS_FOR_CI,
)

consoles.console_view(
    name = "chromium.fuchsia",
    branch_selector = branches.selector.FUCHSIA_BRANCHES,
    ordering = {
        None: ["release", "debug"],
    },
)

targets.builder_defaults.set(
    mixins = ["chromium-tester-service-account"],
)

targets.settings_defaults.set(
    browser_config = targets.browser_config.WEB_ENGINE_SHELL,
    os_type = targets.os_type.FUCHSIA,
)

ci.builder(
    name = "Deterministic Fuchsia (dbg)",
    description_html = "Verifies that Fuchsia x64 debug builds are deterministic.",
    executable = "recipe:swarming/deterministic_build",
    gn_args = gn_args.config(
        configs = [
            "debug_builder",
            "remoteexec",
            "fuchsia_smart_display",
            "x64",
        ],
    ),
    ssd = None,
    # Runs two builds, which can cause the builder to run out of disk space
    # with standard free space.
    free_space = free_space.high,
    console_view_entry = [
        consoles.console_view_entry(
            category = "det",
            short_name = "x64",
        ),
        consoles.console_view_entry(
            branch_selector = branches.selector.MAIN,
            console_view = "sheriff.fuchsia",
            category = "ci|x64",
            short_name = "det",
        ),
    ],
    contact_team_email = "chrome-fuchsia-engprod@google.com",
    execution_timeout = 6 * time.hour,
)

ci.builder(
    name = "fuchsia-arm64-cast-receiver-rel",
    branch_selector = branches.selector.FUCHSIA_BRANCHES,
    description_html = "ARM64 release build of Fuchsia components with Cast Receiver.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "fuchsia_arm64",
                "fuchsia_arm64_host",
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
            target_platform = builder_config.target_platform.FUCHSIA,
        ),
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "remoteexec",
            "fuchsia",
            "arm64_host",
            "cast_receiver_size_optimized",
            "dcheck_always_on",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "fuchsia_arm64_tests",
            "gtests_once",
        ],
        additional_compile_targets = [
            "all",
            "cast_test_lists",
        ],
        mixins = [
            "arm64",
            "docker",
            "fuchsia-arm64-large-device-spec",
            "linux-ubuntu",
        ],
        per_test_modifications = {
            "content_browsertests": [
                targets.mixin(
                    swarming = targets.swarming(
                        shards = 24,
                    ),
                ),
            ],
            "context_lost_validating_tests": targets.remove(
                reason = "crbug.com/42050042, crbug.com/42050537 this test does not work on swiftshader on arm64",
            ),
            "expected_color_pixel_validating_test": targets.remove(
                reason = "crbug.com/42050042, crbug.com/42050537 this test does not work on swiftshader on arm64",
            ),
            "gpu_process_launch_tests": targets.remove(
                reason = "crbug.com/42050042, crbug.com/42050537 this test does not work on swiftshader on arm64",
            ),
            "hardware_accelerated_feature_tests": targets.remove(
                reason = "crbug.com/42050042, crbug.com/42050537 this test does not work on swiftshader on arm64",
            ),
            "pixel_skia_gold_validating_test": targets.remove(
                reason = "crbug.com/42050042, crbug.com/42050537 this test does not work on swiftshader on arm64",
            ),
            "screenshot_sync_validating_tests": targets.remove(
                reason = "crbug.com/42050042, crbug.com/42050537 this test does not work on swiftshader on arm64",
            ),
            "fuchsia_sizes": targets.per_test_modification(
                remove_mixins = [
                    "fuchsia-arm64-large-device-spec",
                ],
            ),
        },
    ),
    ssd = None,
    console_view_entry = [
        consoles.console_view_entry(
            category = "cast-receiver",
            short_name = "arm64",
        ),
        consoles.console_view_entry(
            branch_selector = branches.selector.MAIN,
            console_view = "sheriff.fuchsia",
            category = "ci|arm64",
            short_name = "cast",
        ),
    ],
    contact_team_email = "chrome-fuchsia-engprod@google.com",
    execution_timeout = 6 * time.hour,
)

ci.builder(
    name = "fuchsia-x64-cast-receiver-dbg",
    branch_selector = branches.selector.FUCHSIA_BRANCHES,
    description_html = "x64 debug build of fuchsia components with cast receiver",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "fuchsia_x64",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.DEBUG,
            target_bits = 64,
            target_platform = builder_config.target_platform.FUCHSIA,
        ),
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "debug_builder",
            "remoteexec",
            "fuchsia",
            "cast_receiver_size_optimized",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            # Passthrough is used since these emulators use SwiftShader, which
            # forces use of the passthrough decoder even if validating is
            # specified.
            "fuchsia_standard_passthrough_tests",
        ],
        additional_compile_targets = [
            "all",
            "cast_test_lists",
        ],
        mixins = [
            "fuchsia-large-device-spec",
            "isolate_profile_data",
            "linux-ubuntu",
            "no_ssd",
            targets.mixin(
                swarming = targets.swarming(
                    dimensions = {
                        "kvm": "1",
                    },
                ),
            ),
        ],
        per_test_modifications = {
            "blink_unittests": [
                targets.mixin(
                    swarming = targets.swarming(
                        shards = 3,
                    ),
                ),
            ],
            "blink_web_tests": [
                targets.mixin(
                    swarming = targets.swarming(
                        shards = 1,
                    ),
                ),
            ],
            "blink_wpt_tests": [
                targets.mixin(
                    swarming = targets.swarming(
                        shards = 1,
                    ),
                ),
            ],
            "content_browsertests": [
                targets.mixin(
                    swarming = targets.swarming(
                        shards = 24,
                    ),
                ),
            ],
            "chrome_wpt_tests": targets.remove(
                reason = "Wptrunner does not work on Fuchsia",
            ),
            "headless_shell_wpt_tests": targets.remove(
                reason = "Wptrunner does not work on Fuchsia",
            ),
        },
    ),
    ssd = None,
    free_space = free_space.high,
    console_view_entry = [
        consoles.console_view_entry(
            category = "cast-receiver",
            short_name = "x64-dbg",
        ),
        consoles.console_view_entry(
            branch_selector = branches.selector.MAIN,
            console_view = "sheriff.fuchsia",
            category = "ci|x64",
            short_name = "cast-dbg",
        ),
    ],
    contact_team_email = "chrome-fuchsia-engprod@google.com",
    execution_timeout = 4 * time.hour,
)

ci.builder(
    name = "fuchsia-x64-cast-receiver-rel",
    branch_selector = branches.selector.FUCHSIA_BRANCHES,
    description_html = "x64 release build of Fuchsia components with Cast Receiver.",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "fuchsia_x64",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_bits = 64,
            target_platform = builder_config.target_platform.FUCHSIA,
        ),
        # Also enables the check on try/fuchsia-x64-cast-receiver-rel, which
        # mirrors this builder.
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "release_builder",
            "remoteexec",
            "fuchsia",
            "cast_receiver_size_optimized",
            "x64",
            "dcheck_always_on",
        ],
    ),
    # Do not forget to update
    # infra/config/subprojects/chromium/ci/chromium.clang.star when adding or
    # removing targets.
    targets = targets.bundle(
        targets = [
            # Passthrough is used since these emulators use SwiftShader, which
            # forces use of the passthrough decoder even if validating is
            # specified.
            "fuchsia_standard_passthrough_tests",
        ],
        additional_compile_targets = [
            "all",
            "cast_test_lists",
        ],
        mixins = [
            "fuchsia-large-device-spec",
            "isolate_profile_data",
            "linux-ubuntu",
            targets.mixin(
                swarming = targets.swarming(
                    dimensions = {
                        "kvm": "1",
                    },
                ),
            ),
        ],
        per_test_modifications = {
            "blink_web_tests": [
                targets.mixin(
                    swarming = targets.swarming(
                        shards = 1,
                    ),
                ),
            ],
            "blink_wpt_tests": [
                targets.mixin(
                    swarming = targets.swarming(
                        shards = 1,
                    ),
                ),
            ],
            "chrome_wpt_tests": targets.remove(
                reason = "Wptrunner does not work on Fuchsia",
            ),
            "headless_shell_wpt_tests": targets.remove(
                reason = "Wptrunner does not work on Fuchsia",
            ),
            "content_browsertests": [
                # Temporarily only run this on CI due to resource requirements.
                # TODO(crbug.com/40872145): Remove this once resources are available.
                "ci_only",
            ],
        },
    ),
    ssd = None,
    console_view_entry = [
        consoles.console_view_entry(
            category = "cast-receiver",
            short_name = "x64",
        ),
        consoles.console_view_entry(
            branch_selector = branches.selector.MAIN,
            console_view = "sheriff.fuchsia",
            category = "ci|x64",
            short_name = "cast",
        ),
    ],
    contact_team_email = "chrome-fuchsia-engprod@google.com",
)
