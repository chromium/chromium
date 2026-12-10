# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Definitions of builders in the chromium.dawn builder group."""

load("@chromium-luci//args.star", "args")
load("@chromium-luci//branches.star", "branches")
load("@chromium-luci//builder_config.star", "builder_config")
load("@chromium-luci//builder_health_indicators.star", "health_spec")
load("@chromium-luci//ci.star", "ci")
load("@chromium-luci//consoles.star", "consoles")
load("@chromium-luci//gn_args.star", "gn_args")
load("@chromium-luci//gpu.star", shared_gpu = "gpu")
load("@chromium-luci//targets.star", "targets")
load("//lib/ci_constants.star", "ci_constants")
load("//lib/gardener_rotations.star", "gardener_rotations")
load("//lib/gpu.star", "gpu")
load("//lib/siso.star", "siso")
load("//project.star", "settings")

# The following throttling rules apply to these builders in order to reduce
# load on the hardware fleets (crbug.com/592278537):
#
# * ToT CI builders are throttled all of the time (in practice, only on the main
#   branch since they are not branched) since they primarily exist to have
#   trybots mirrored for use on the Dawn CQ.
# * DEPS CI builders are throttled on release branches. CLs merged back to
#   release branches must bake on the main branch for at least 24 hours and make
#   it through the branch CQ, so branch-only CI failures are unlikely to occur.

ci.defaults.set(
    executable = ci_constants.DEFAULT_EXECUTABLE,
    builder_group = "chromium.dawn",
    pool = shared_gpu.ci.POOL,
    gardener_rotations = gardener_rotations.DAWN,
    contact_team_email = "chrome-gpu-infra@google.com",
    execution_timeout = ci_constants.DEFAULT_EXECUTION_TIMEOUT,
    experiments = {
        "chromium_tests.resultdb_module": 100,
    },
    health_spec = health_spec.default(),
    # This property is read by the the dawn_top_of_tree gclient config and must
    # be set for branched builders in order to check out the appropriate branch.
    # Setting it for the non-branched builders and/or builders not using
    # dawn_top_of_tree shouldn't cause any problems.
    properties = {
        "dawn_ref": settings.dawn_ref,
    },
    service_account = gpu.ci.SERVICE_ACCOUNT,
    shadow_service_account = gpu.ci.SHADOW_SERVICE_ACCOUNT,
    siso_project = siso.project.DEFAULT_TRUSTED,
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
    thin_tester_cores = 2,
)

targets.builder_defaults.set(
    mixins = [
        "chromium-tester-service-account",
        "timeout_30m",
    ],
)

consoles.console_view(
    name = "chromium.dawn",
    branch_selector = [
        branches.selector.ANDROID_BRANCHES,
        branches.selector.DESKTOP_BRANCHES,
    ],
    ordering = {
        None: ["ToT"],
        "*builder*": ["Builder"],
        "*cpu*": consoles.ordering(short_names = ["x86"]),
        "ToT|Mac": "*builder*",
        "ToT|Windows|Builder": "*cpu*",
        "ToT|Windows|Intel": "*cpu*",
        "ToT|Windows|Nvidia": "*cpu*",
        "DEPS|Mac": "*builder*",
        "DEPS|Windows|Builder": "*cpu*",
        "DEPS|Windows|Intel": "*cpu*",
        "DEPS|Windows|Nvidia": "*cpu*",
    },
)

shared_gpu.ci.linux_builder(
    name = "Dawn Chromium Presubmit",
    branch_selector = [
        branches.selector.ANDROID_BRANCHES,
        branches.selector.DESKTOP_BRANCHES,
    ],
    description_html = "Runs Chromium presubmit tests on Dawn CLs",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
    # This builder shouldn't be actually compiling anything, but it does need
    # GN args set in order to generate and isolate targets.
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_common_isolated_scripts",
        ],
        mixins = [
            "gpu_linux_gce_stable",
        ],
    ),
    targets_settings = targets.settings(
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Linux|Presubmit",
        short_name = "psm",
    ),
    execution_timeout = 30 * time.minute,
)

shared_gpu.ci.linux_builder(
    name = "Dawn Linux x64 Builder",
    description_html = "Builds Linux x64 binaries using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
        gn_check_generated = True,
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Linux|Builder",
        short_name = "x64",
    ),
    **gpu.ci.parent_builder_always_throttle_args
)

shared_gpu.ci.linux_builder(
    name = "Dawn Linux x64 DEPS Builder",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Builds Linux x64 binaries using DEPS-ed in Dawn",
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
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "linux",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "dawn_standalone_tests_compile_only",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Linux|Builder",
        short_name = "x64",
    ),
    cq_mirrors_console_view = "mirrors",
    **gpu.ci.parent_builder_branch_only_throttle_args
)

shared_gpu.ci.linux_builder(
    name = "Dawn Android arm DEPS Builder",
    description_html = "Builds Android arm binaries using DEPS-ed in Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 32,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "android_builder",
            "android_fastbuild",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "arm",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Android|Builder",
        short_name = "arm",
    ),
    siso_remote_jobs = siso.remote_jobs.HIGH_JOBS_FOR_CI,
    **gpu.ci.parent_builder_branch_only_throttle_args
)

shared_gpu.ci.linux_builder(
    name = "Dawn Android arm64 DEPS Builder",
    description_html = "Builds Android arm64 binaries using DEPS-ed in Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "android_builder",
            "android_fastbuild",
            "arm64",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Android|Builder",
        short_name = "a64",
    ),
    siso_remote_jobs = siso.remote_jobs.HIGH_JOBS_FOR_CI,
    **gpu.ci.parent_builder_branch_only_throttle_args
)

ci.thin_tester(
    name = "Dawn Android arm DEPS Release (Pixel 4)",
    description_html = "Runs DEPS-ed in Dawn tests on stable Pixel 4 configs",
    parent = "ci/Dawn Android arm DEPS Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 32,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_android_telemetry_tests",
            "gpu_dawn_integration_gtests_passthrough",
            "gpu_dawn_android_isolated_scripts",
        ],
        mixins = [
            "has_native_resultdb_integration",
            "gpu_pixel_4_stable",
        ],
        per_test_modifications = {
            "dawn_end2end_skip_validation_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_validation_layers_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_wire_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_perf_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_tests_passthrough": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_unittests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = [
                    "We only need coverage on one GPU per OS, so remove from lower capacity",
                    "configs. Additionally, shared workers are not supported on Android.",
                ],
            ),
            "webgpu_cts_tests": targets.mixin(
                ci_only = True,
            ),
            "webgpu_cts_with_validation_tests": targets.mixin(
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.ANDROID_CHROMIUM,
        os_type = targets.os_type.ANDROID,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Android",
        short_name = "p4",
    ),
)

ci.thin_tester(
    name = "Dawn Android arm64 DEPS Release (Pixel 6)",
    description_html = "Runs DEPS-ed in Dawn tests on stable Pixel 6 configs",
    parent = "ci/Dawn Android arm64 DEPS Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_android_compat_telemetry_tests",
            "gpu_dawn_integration_gtests_passthrough",
            "gpu_dawn_android_isolated_scripts",
        ],
        mixins = [
            "has_native_resultdb_integration",
            "gpu_pixel_6_stable",
        ],
        per_test_modifications = {
            "dawn_end2end_skip_validation_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_validation_layers_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_wire_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_perf_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_tests_passthrough": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_unittests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_cts_compat_min_es31_tests": targets.remove(
                reason = "Too many failures.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = [
                    "We only need coverage on one GPU per OS, so remove from lower capacity",
                    "configs. Additionally, shared workers are not supported on Android.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.ANDROID_CHROMIUM,
        os_type = targets.os_type.ANDROID,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Android",
        short_name = "p6",
    ),
)

ci.thin_tester(
    name = "Dawn Android arm64 DEPS Release (Pixel 10)",
    description_html = "Runs DEPS-ed in Dawn tests on stable Pixel 10 configs",
    parent = "ci/Dawn Android arm64 DEPS Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_android_compat_telemetry_tests",
            "gpu_dawn_integration_gtests_passthrough",
            "gpu_dawn_android_isolated_scripts",
        ],
        mixins = [
            "gpu_pixel_10_stable",
            "has_native_resultdb_integration",
        ],
        per_test_modifications = {
            "dawn_end2end_skip_validation_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_validation_layers_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_wire_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_perf_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_tests_passthrough": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_unittests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_cts_compat_min_es31_tests": targets.remove(
                reason = "Too many failures.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = [
                    "We only need coverage on one GPU per OS, so remove from lower capacity",
                    "configs. Additionally, shared workers are not supported on Android.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.ANDROID_CHROMIUM,
        os_type = targets.os_type.ANDROID,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Android",
        short_name = "p10",
    ),
)

ci.thin_tester(
    name = "Dawn Linux x64 DEPS Release (Intel UHD 630)",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Linux/Intel UHD 630 configs",
    parent = "ci/Dawn Linux x64 DEPS Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_compat_telemetry_tests",
        ],
        mixins = [
            "linux_intel_uhd_630_stable",
        ],
        per_test_modifications = {
            # TODO(crbug.com/40932096): Enable on Intel trybots once there is
            # sufficient capacity.
            "webgpu_cts_compat_tests": targets.mixin(
                ci_only = True,
                experiment_percentage = 100,
            ),
            "webgpu_cts_compat_min_es31_tests": targets.remove(
                reason = "Limited capacity, and already many suppressions in default compat, so remove.",
            ),
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            # ci_only for bots where capacity is constrained.
            "webgpu_cts_with_validation_tests": targets.mixin(
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Linux|Intel",
        short_name = "x64",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Linux x64 DEPS Release (NVIDIA)",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Linux/NVIDIA GTX 1660 configs",
    parent = "ci/Dawn Linux x64 DEPS Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_compat_telemetry_tests",
        ],
        mixins = [
            "linux_nvidia_gtx_1660_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_compat_min_es31_tests": targets.mixin(
                # CI-only since `webgpu_cts_compat_tests` largely provides the
                # same test coverage and this hardware configuration is over
                # capacity.
                # TODO(crbug.com/559526702): Remove this if sufficient capacity
                # becomes available again.
                ci_only = True,
            ),
            "webgpu_cts_tests": targets.mixin(
                # Mostly equivalent test coverage is provided by the version
                # with backend validation enabled and the GTX 1660 fleet is
                # overloaded. See crbug.com/559526702.
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Linux|Nvidia",
        short_name = "x64",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Linux x64 DEPS Release (Software)",
    branch_selector = branches.selector.LINUX_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on Linux with software renderers",
    parent = "ci/Dawn Linux x64 DEPS Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_software",
            "gpu_dawn_web_platform_webgpu_cts_force_swiftshader",
        ],
        mixins = [
            "gpu_linux_gce_stable",
        ],
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Linux",
        short_name = "sw",
    ),
    cq_mirrors_console_view = "mirrors",
)

shared_gpu.ci.linux_builder(
    name = "Dawn Android arm Builder",
    description_html = "Builds Android arm binaries using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
                "dawn_top_of_tree",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 32,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "android_builder",
            "android_fastbuild",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "arm",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Android|Builder",
        short_name = "arm",
    ),
    siso_remote_jobs = siso.remote_jobs.HIGH_JOBS_FOR_CI,
    **gpu.ci.parent_builder_always_throttle_args
)

shared_gpu.ci.linux_builder(
    name = "Dawn Android arm64 Builder",
    description_html = "Builds Android arm64 binaries using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
                "dawn_top_of_tree",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "android_builder",
            "android_fastbuild",
            "arm64",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Android|Builder",
        short_name = "a64",
    ),
    siso_remote_jobs = siso.remote_jobs.HIGH_JOBS_FOR_CI,
    **gpu.ci.parent_builder_always_throttle_args
)

ci.thin_tester(
    name = "Dawn Android arm Release (Pixel 4)",
    description_html = "Runs ToT Dawn tests on stable Pixel 4 configs",
    parent = "ci/Dawn Android arm Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
                "dawn_top_of_tree",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 32,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_android_telemetry_tests",
            "gpu_dawn_integration_gtests_passthrough",
            "gpu_dawn_android_isolated_scripts",
        ],
        mixins = [
            "has_native_resultdb_integration",
            "gpu_pixel_4_stable",
        ],
        per_test_modifications = {
            "dawn_end2end_skip_validation_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_validation_layers_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_wire_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_perf_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_tests_passthrough": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_unittests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = [
                    "We only need coverage on one GPU per OS, so remove from lower capacity",
                    "configs. Additionally, shared workers are not supported on Android.",
                ],
            ),
            "webgpu_cts_tests": targets.mixin(
                ci_only = True,
            ),
            "webgpu_cts_with_validation_tests": targets.mixin(
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.ANDROID_CHROMIUM,
        os_type = targets.os_type.ANDROID,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Android",
        short_name = "p4",
    ),
)

ci.thin_tester(
    name = "Dawn Android arm64 Release (Pixel 6)",
    description_html = "Runs ToT Dawn tests on stable Pixel 6 configs",
    parent = "ci/Dawn Android arm64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
                "dawn_top_of_tree",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_android_compat_telemetry_tests",
            "gpu_dawn_integration_gtests_passthrough",
            "gpu_dawn_android_isolated_scripts",
        ],
        mixins = [
            "has_native_resultdb_integration",
            "gpu_pixel_6_stable",
        ],
        per_test_modifications = {
            "dawn_end2end_skip_validation_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_validation_layers_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_wire_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_perf_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_tests_passthrough": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_unittests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_cts_compat_min_es31_tests": targets.remove(
                reason = "Too many failures.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = [
                    "We only need coverage on one GPU per OS, so remove from lower capacity",
                    "configs. Additionally, shared workers are not supported on Android.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.ANDROID_CHROMIUM,
        os_type = targets.os_type.ANDROID,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Android",
        short_name = "p6",
    ),
)

ci.thin_tester(
    name = "Dawn Android arm64 Experimental Release (Pixel 6)",
    description_html = "Runs ToT Dawn tests on experimental Pixel 6 configs",
    parent = "ci/Dawn Android arm64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
                "dawn_top_of_tree",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental OS version is identical to the stable version,
        # the gpu_noop_sleep_telemetry_test test should be used. Otherwise, this
        # should have the same test_suites as 'Dawn Android arm64 Release (Pixel 6)'.
        targets = [
            "gpu_dawn_android_compat_telemetry_tests",
            "gpu_dawn_integration_gtests_passthrough",
            "gpu_dawn_android_isolated_scripts",
        ],
        mixins = [
            "has_native_resultdb_integration",
            "gpu_pixel_6_experimental",
            "limited_capacity_bot",
        ],
        per_test_modifications = {
            "dawn_end2end_skip_validation_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_validation_layers_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_wire_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_perf_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_tests_passthrough": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_unittests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_cts_compat_min_es31_tests": targets.remove(
                reason = "Too many failures.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = [
                    "We only need coverage on one GPU per OS, so remove from lower capacity",
                    "configs. Additionally, shared workers are not supported on Android.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.ANDROID_CHROMIUM,
        os_type = targets.os_type.ANDROID,
    ),
    # TODO(crbug.com/41489949): This config is experimental. It is not part of
    # the WebGPU CTS roller for capacity reasons, so it goes red with each roll.
    # Gardeners don't need to fix this, so exclude it from Sheriff-o-Matic.
    # It should be added back to SoM once the roller runs it.
    gardener_rotations = args.ignore_default(None),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Android",
        short_name = "exp",
    ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Android arm64 Release (Pixel 10)",
    description_html = "Runs ToT Dawn tests on stable Pixel 10 configs",
    parent = "ci/Dawn Android arm64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
                "dawn_top_of_tree",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_android_compat_telemetry_tests",
            "gpu_dawn_integration_gtests_passthrough",
            "gpu_dawn_android_isolated_scripts",
        ],
        mixins = [
            "gpu_pixel_10_stable",
            "has_native_resultdb_integration",
        ],
        per_test_modifications = {
            "dawn_end2end_skip_validation_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_validation_layers_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_end2end_wire_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "dawn_perf_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_tests_passthrough": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "gl_unittests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "TODO(crbug.com/40238674): Enable once it's shown to work on Android.",
            ),
            "webgpu_cts_compat_min_es31_tests": targets.remove(
                reason = "Too many failures.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = [
                    "We only need coverage on one GPU per OS, so remove from lower capacity",
                    "configs. Additionally, shared workers are not supported on Android.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.ANDROID_CHROMIUM,
        os_type = targets.os_type.ANDROID,
    ),
    gardener_rotations = args.ignore_default(None),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Android",
        short_name = "p10",
    ),
)

ci.thin_tester(
    name = "Dawn Android arm64 Release (Samsung S24)",
    description_html = "Runs ToT Dawn tests on stable Samsung S24 configs",
    parent = "ci/Dawn Android arm64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "android",
                "dawn_top_of_tree",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "main_builder",
            apply_configs = ["mb"],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.ANDROID,
        ),
        android_config = builder_config.android_config(
            config = "base_config",
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_galaxy_s24_gtests",
            "gpu_dawn_galaxy_s24_telemetry_tests",
        ],
        mixins = [
            "has_native_resultdb_integration",
            "gpu_samsung_s24_stable",
            "limited_capacity_bot",
            "no_tombstones",
        ],
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.ANDROID_CHROMIUM,
        os_type = targets.os_type.ANDROID,
        use_android_merge_script_by_default = False,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Android",
        short_name = "s24",
    ),
    execution_timeout = 6 * time.hour,
)

ci.thin_tester(
    name = "Dawn Linux x64 Experimental Release (Intel UHD 630)",
    description_html = "Runs ToT Dawn tests on experimental Linux/Intel UHD 630 configs",
    parent = "Dawn Linux x64 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental OS version is identical to the stable version,
        # the gpu_noop_sleep_telemetry_test test should be used. Otherwise, this
        # should have the same test_suites as 'Dawn Linux x64 Release (Intel UHD
        # 630)'.
        targets = [
            "gpu_noop_sleep_telemetry_test",
        ],
        mixins = [
            "linux_intel_uhd_630_experimental",
            "limited_capacity_bot",
        ],
        per_test_modifications = {
            # "gl_tests_passthrough": targets.mixin(
            #     args = [
            #         "--test-launcher-filter-file=../../testing/buildbot/filters/linux.uhd_630.gl_tests_passthrough.filter",
            #     ],
            # ),
            # # TODO(crbug.com/40932096): Enable on Intel trybots once there is
            # # sufficient capacity.
            # "webgpu_cts_compat_tests": targets.mixin(
            #     ci_only = True,
            #     experiment_percentage = 100,
            # ),
            # "webgpu_cts_compat_min_es31_tests": targets.remove(
            #     reason = "Limited capacity, and already many suppressions in default compat, so remove.",
            # ),
            # "webgpu_cts_dedicated_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
            # "webgpu_cts_service_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
            # "webgpu_cts_shared_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
            # # ci_only for bots where capacity is constrained.
            # "webgpu_cts_with_validation_tests": targets.mixin(
            #     ci_only = True,
            # ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Linux|Intel",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Linux x64 Experimental Release (NVIDIA GTX 1660)",
    description_html = "Runs ToT Dawn tests on experimental Linux/NVIDIA GTX 1660 configs",
    parent = "Dawn Linux x64 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # If the experimental configuration is the same as stable, this should
        # only be running 'gpu_noop_sleep_telemetry_test'. Otherwise, this
        # should be running the same tests as 'Dawn Linux x64 Release (NVIDIA
        # GTX 1660)'.
        targets = [
            "gpu_noop_sleep_telemetry_test",
        ],
        mixins = [
            "linux_nvidia_gtx_1660_experimental",
            "limited_capacity_bot",
        ],
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Linux|Nvidia",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Linux x64 Release (Intel UHD 630)",
    description_html = "Runs ToT Dawn tests on stable Linux/Intel UHD 630 configs",
    parent = "Dawn Linux x64 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_compat_telemetry_tests",
            "gpu_dawn_webgpu_cts_default_features",
        ],
        mixins = [
            "linux_intel_uhd_630_stable",
        ],
        per_test_modifications = {
            # TODO(crbug.com/40932096): Enable on Intel trybots once there is
            # sufficient capacity.
            "webgpu_cts_compat_tests": targets.mixin(
                ci_only = True,
                experiment_percentage = 100,
            ),
            "webgpu_cts_compat_min_es31_tests": targets.remove(
                reason = "Limited capacity, and already many suppressions in default compat, so remove.",
            ),
            "webgpu_cts_default_features_tests": targets.mixin(
                ci_only = True,
            ),
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            # ci_only for bots where capacity is constrained.
            "webgpu_cts_with_validation_tests": targets.mixin(
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Linux|Intel",
        short_name = "630",
    ),
)

ci.thin_tester(
    name = "Dawn Linux x64 Release (Intel UHD 770)",
    description_html = "Runs ToT Dawn tests on stable Linux/Intel UHD 770 configs",
    parent = "Dawn Linux x64 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_compat_telemetry_tests",
        ],
        mixins = [
            "linux_intel_uhd_770_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_compat_min_es31_tests": targets.remove(
                reason = "Limited capacity, and already many suppressions in default compat, so remove.",
            ),
            "gl_tests_passthrough": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/linux.uhd_770.gl_tests_passthrough.filter",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Linux|Intel",
        short_name = "770",
    ),
)

ci.thin_tester(
    name = "Dawn Linux x64 Release (NVIDIA)",
    description_html = "Runs ToT Dawn tests on stable Linux/NVIDIA GTX 1660 configs",
    parent = "Dawn Linux x64 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_compat_telemetry_tests",
        ],
        mixins = [
            "linux_nvidia_gtx_1660_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_compat_min_es31_tests": targets.mixin(
                # CI-only since `webgpu_cts_compat_tests` largely provides the
                # same test coverage and this hardware configuration is over
                # capacity.
                # TODO(crbug.com/559526702): Remove this if sufficient capacity
                # becomes available again.
                ci_only = True,
            ),
            "webgpu_cts_tests": targets.mixin(
                # Mostly equivalent test coverage is provided by the version
                # with backend validation enabled and the GTX 1660 fleet is
                # overloaded. See crbug.com/559526702.
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Linux|Nvidia",
        short_name = "x64",
    ),
)

ci.thin_tester(
    name = "Dawn Linux x64 Release (Software)",
    description_html = "Runs ToT Dawn tests on Linux with software renderers",
    parent = "Dawn Linux x64 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_software",
            "gpu_dawn_web_platform_webgpu_cts_force_swiftshader",
        ],
        mixins = [
            "gpu_linux_gce_stable",
        ],
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.LINUX,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Linux",
        short_name = "sw",
    ),
)

shared_gpu.ci.mac_builder(
    name = "Dawn Mac arm64 Builder",
    description_html = "Builds Mac arm64 binaries using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
            target_platform = builder_config.target_platform.MAC,
        ),
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "arm64",
            "gpu_tests",
            "mac",
        ],
    ),
    targets = targets.bundle(),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Mac|Builder",
        short_name = "arm64",
    ),
    **gpu.ci.parent_builder_always_throttle_args
)

shared_gpu.ci.mac_builder(
    name = "Dawn Mac arm64 DEPS Builder",
    branch_selector = branches.selector.MAC_BRANCHES,
    description_html = "Builds Mac arm64 binaries using DEPS-ed in Dawn",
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
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "arm64",
            "gpu_tests",
            "mac",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "dawn_standalone_tests_compile_only",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Mac|Builder",
        short_name = "arm64",
    ),
    **gpu.ci.parent_builder_branch_only_throttle_args
)

ci.thin_tester(
    name = "Dawn Mac arm64 DEPS Release (Apple M2)",
    branch_selector = branches.selector.MAC_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Mac/M2 Macbook Pro configs",
    parent = "Dawn Mac arm64 DEPS Builder",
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
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_tests",
        ],
        mixins = [
            "mac_arm64_apple_m2_retina_gpu_stable",
        ],
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Mac",
        short_name = "arm64",
    ),
)

ci.thin_tester(
    name = "Dawn Mac arm64 Experimental Release (Apple M2)",
    description_html = "Runs ToT Dawn tests on experimental Mac/M2 Macbook Pro configs",
    parent = "Dawn Mac arm64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental OS version is identical to the stable version,
        # the gpu_noop_sleep_telemetry_test test should be used. Otherwise, this
        # should have the same test_suites as 'Dawn Mac arm64 Release (Apple
        # M2)'.
        targets = [
            "gpu_noop_sleep_telemetry_test",
        ],
        mixins = [
            "mac_arm64_apple_m2_retina_gpu_experimental",
        ],
        # per_test_modifications = {
        #     "webgpu_cts_default_features_tests": targets.mixin(
        #         ci_only = True,
        #     ),
        # },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Mac",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Mac arm64 Release (Apple M2)",
    description_html = "Runs ToT Dawn tests on stable Mac/M2 Macbook Pro configs",
    parent = "Dawn Mac arm64 Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_tests",
            "gpu_dawn_webgpu_cts_default_features",
        ],
        mixins = [
            "mac_arm64_apple_m2_retina_gpu_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_default_features_tests": targets.mixin(
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Mac",
        short_name = "arm64",
    ),
)

shared_gpu.ci.mac_builder(
    name = "Dawn Mac x64 Builder",
    description_html = "Builds Mac x64 binaries using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
            ],
        ),
        chromium_config = builder_config.chromium_config(
            config = "chromium",
            apply_configs = [
                "mb",
            ],
            build_config = builder_config.build_config.RELEASE,
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        gn_check_generated = True,
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "x64",
            "gpu_tests",
            "mac",
        ],
    ),
    targets = targets.bundle(),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Mac|Builder",
        short_name = "x64",
    ),
    **gpu.ci.parent_builder_always_throttle_args
)

shared_gpu.ci.mac_builder(
    name = "Dawn Mac x64 DEPS Builder",
    branch_selector = branches.selector.MAC_BRANCHES,
    description_html = "Builds Mac x64 binaries using DEPS-ed in Dawn",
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
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "x64",
            "gpu_tests",
            "mac",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "dawn_standalone_tests_compile_only",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Mac|Builder",
        short_name = "x64",
    ),
    cq_mirrors_console_view = "mirrors",
    **gpu.ci.parent_builder_branch_only_throttle_args
)

# Note that the Mac testers are all thin Linux VMs, triggering jobs on the
# physical Mac hardware in the Swarming pool which is why they run on linux
ci.thin_tester(
    name = "Dawn Mac x64 DEPS Release (AMD)",
    branch_selector = branches.selector.MAC_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Mac/AMD Macbook Pro configs",
    parent = "ci/Dawn Mac x64 DEPS Builder",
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
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_tests",
        ],
        mixins = [
            "mac_retina_amd_gpu_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_tests": targets.mixin(
                # The vast majority of coverage is already provided by
                # webgpu_cts_with_validation_tests, so mark as CI-only to
                # maintain some amount of coverage of what we ship without
                # wasting as many resources on a low capacity config. See
                # crbug.com/578581697.
                ci_only = True,
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_swiftshader_blink_web_tests": targets.remove(
                reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
            ),
            "webgpu_swiftshader_blink_web_tests_with_backend_validation": targets.remove(
                reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
            ),
            "webgpu_swiftshader_web_platform_cts_tests": targets.remove(
                reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
            ),
            "webgpu_swiftshader_web_platform_cts_with_validation_tests": targets.remove(
                reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Mac|AMD",
        short_name = "x64",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Mac x64 DEPS Release (Intel)",
    branch_selector = branches.selector.MAC_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Mac/Intel UHD 630 Mac Mini configs",
    parent = "ci/Dawn Mac x64 DEPS Builder",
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
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_tests",
        ],
        mixins = [
            "mac_mini_intel_gpu_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Mac|Intel",
        short_name = "x64",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Mac x64 Experimental Release (AMD)",
    description_html = "Runs ToT Dawn tests on experimental Mac/AMD Macbook Pro configs",
    parent = "Dawn Mac x64 Builder",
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
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental OS version is identical to the stable version,
        # the gpu_noop_sleep_telemetry_test test should be used. Otherwise, this
        # should have the same test_suites as 'Dawn Mac x64 Release (AMD)'.
        targets = [
            "gpu_noop_sleep_telemetry_test",
        ],
        mixins = [
            "limited_capacity_bot",
            "mac_retina_amd_gpu_experimental",
        ],
        # per_test_modifications = {
        #     "webgpu_cts_dedicated_worker_tests": targets.remove(
        #         reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
        #     ),
        #     "webgpu_cts_tests": targets.mixin(
        #        # The vast majority of coverage is already provided by
        #        # webgpu_cts_with_validation_tests, so mark as CI-only to
        #        # maintain some amount of coverage of what we ship without
        #        # wasting as many resources on a low capacity config. See
        #        # crbug.com/578581697.
        #        ci_only = True,
        #    ),
        #     "webgpu_cts_service_worker_tests": targets.remove(
        #         reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
        #     ),
        #     "webgpu_cts_shared_worker_tests": targets.remove(
        #         reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
        #     ),
        #     "webgpu_swiftshader_blink_web_tests": targets.remove(
        #         reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
        #     ),
        #     "webgpu_swiftshader_blink_web_tests_with_backend_validation": targets.remove(
        #         reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
        #     ),
        #     "webgpu_swiftshader_web_platform_cts_tests": targets.remove(
        #         reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
        #     ),
        #     "webgpu_swiftshader_web_platform_cts_with_validation_tests": targets.remove(
        #         reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
        #     ),
        # },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Mac|AMD",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Mac x64 Experimental Release (Intel)",
    description_html = "Runs ToT Dawn tests on experimental Mac/Intel UHD 630 Mac Mini configs",
    parent = "Dawn Mac x64 Builder",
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
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental OS version is identical to the stable version,
        # the gpu_noop_sleep_telemetry_test test should be used. Otherwise, this
        # should have the same test_suites as 'Dawn Mac x64 Release (Intel)'.
        targets = [
            "gpu_noop_sleep_telemetry_test",
        ],
        mixins = [
            "limited_capacity_bot",
            "mac_mini_intel_gpu_experimental",
        ],
        # per_test_modifications = {
        #     "webgpu_cts_dedicated_worker_tests": targets.remove(
        #         reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
        #     ),
        #     "webgpu_cts_service_worker_tests": targets.remove(
        #         reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
        #     ),
        #     "webgpu_cts_shared_worker_tests": targets.remove(
        #         reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
        #     ),
        #     "webgpu_cts_tests": targets.mixin(
        #         swarming = targets.swarming(
        #             shards = 20,
        #         ),
        #     ),
        # },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Mac|Intel",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Mac x64 Release (AMD Radeon Pro 555X)",
    description_html = "Runs ToT Dawn tests on 15\" 2019 Macbook Pros w/ AMD Radeon Pro 555X GPUs",
    parent = "Dawn Mac x64 Builder",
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
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_tests",
        ],
        mixins = [
            "limited_capacity_bot",
            "mac_retina_amd_555x_gpu_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Mac|AMD",
        short_name = "555x",
    ),
)

ci.thin_tester(
    name = "Dawn Mac x64 Release (AMD)",
    description_html = "Runs ToT Dawn tests on stable Mac/AMD Macbook Pro configs",
    parent = "Dawn Mac x64 Builder",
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
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_tests",
        ],
        mixins = [
            "mac_retina_amd_gpu_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_tests": targets.mixin(
                # The vast majority of coverage is already provided by
                # webgpu_cts_with_validation_tests, so mark as CI-only to
                # maintain some amount of coverage of what we ship without
                # wasting as many resources on a low capacity config. See
                # crbug.com/578581697.
                ci_only = True,
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_swiftshader_blink_web_tests": targets.remove(
                reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
            ),
            "webgpu_swiftshader_blink_web_tests_with_backend_validation": targets.remove(
                reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
            ),
            "webgpu_swiftshader_web_platform_cts_tests": targets.remove(
                reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
            ),
            "webgpu_swiftshader_web_platform_cts_with_validation_tests": targets.remove(
                reason = "SwiftShader coverage is provided by the Intel config which has more capacity. See crbug.com/578581697",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Mac|AMD",
        short_name = "x64",
    ),
)

ci.thin_tester(
    name = "Dawn Mac x64 Release (Intel)",
    description_html = "Runs ToT Dawn tests on stable Mac/Intel UHD 630 Mac Mini configs",
    parent = "Dawn Mac x64 Builder",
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
            target_arch = builder_config.target_arch.INTEL,
            target_bits = 64,
            target_platform = builder_config.target_platform.MAC,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_tests",
        ],
        mixins = [
            "mac_mini_intel_gpu_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 20,
                ),
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.MAC,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Mac|Intel",
        short_name = "x64",
    ),
)

shared_gpu.ci.windows_builder(
    name = "Dawn Win10 x64 ASAN Builder",
    description_html = "Builds Windows x64 binaries with ASan enabled using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
        gn_check_generated = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_use_built_dxc",
            "dawn_enable_opengles",
            "asan",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "win",
            "x64",
        ],
    ),
    targets = targets.bundle(),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|Builder",
        short_name = "asn",
    ),
    # Can hit the default build timeout when building with clean cache.
    execution_timeout = 5 * time.hour,
    siso_remote_jobs = siso.remote_jobs.LOW_JOBS_FOR_CI,
    **gpu.ci.parent_builder_always_throttle_args
)

ci.thin_tester(
    name = "Dawn Win10 x64 ASAN Release (Intel)",
    description_html = "Runs ToT Dawn tests with ASan enabled on stable Windows 10/Intel UHD 630 configs",
    parent = "ci/Dawn Win10 x64 ASAN Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_webgpu_cts_asan",
        ],
        mixins = [
            # TODO(crbug.com/581458341): Remove the limited capacity mixin if
            # we ever manage to get the fleet usage under control.
            "limited_capacity_bot",
            "win10_intel_uhd_630_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_fxc_tests": targets.remove(
                reason = "Tests timeout, pool oversubscribed crbug.com/506180945",
            ),
            # "webgpu_cts_fxc_tests": targets.mixin(
            #     # ASAN builds taking a bit longer so needs extra shards to not timeout.
            #     swarming = targets.swarming(
            #         shards = 14,
            #     ),
            # ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_tests": targets.remove(
                reason = "Tests timeout, pool oversubscribed crbug.com/506180945",
            ),
            # "webgpu_cts_tests": targets.mixin(
            #     # ASAN builds taking a bit longer so needs extra shards to not timeout.
            #     swarming = targets.swarming(
            #         shards = 16,
            #     ),
            # ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    # Remove from the gardening rotation due to instability.
    # TODO(crbug.com/380912395): Add back to a gardening rotation when green.
    gardener_rotations = args.ignore_default(None),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x64|Intel",
        short_name = "asn",
    ),
    # Building DXC from source + ASAN results in longer run times, so
    # increase default timeout.
    execution_timeout = 4 * time.hour,
)

ci.thin_tester(
    name = "Dawn Win10 x64 ASAN Release (NVIDIA)",
    description_html = "Runs ToT Dawn tests with ASan enabled on stable Windows 10/NVIDIA GTX 1660 configs",
    parent = "ci/Dawn Win10 x64 ASAN Builder",
    builder_spec = builder_config.builder_spec(
        execution_mode = builder_config.execution_mode.TEST,
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_webgpu_cts_asan",
        ],
        mixins = [
            "win10_nvidia_gtx_1660_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 24,
                ),
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    # Remove from the gardening rotation due to instability.
    # TODO(crbug.com/380912395): Add back to a gardening rotation when green.
    gardener_rotations = args.ignore_default(None),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x64|Nvidia",
        short_name = "asn",
    ),
    # Building DXC from source + ASAN results in longer run times, so
    # increase default timeout.
    execution_timeout = 4 * time.hour,
)

shared_gpu.ci.windows_builder(
    name = "Dawn Win10 x64 Builder",
    description_html = "Builds Windows x64 binaries using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
        gn_check_generated = True,
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_use_built_dxc",
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "win",
            "x64",
        ],
    ),
    targets = targets.bundle(),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|Builder",
        short_name = "x64",
    ),
    siso_remote_jobs = siso.remote_jobs.LOW_JOBS_FOR_CI,
    **gpu.ci.parent_builder_always_throttle_args
)

shared_gpu.ci.windows_builder(
    name = "Dawn Win10 x64 DEPS Builder",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Builds Windows x64 binaries using DEPS-ed in Dawn",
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
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_use_built_dxc",
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "win",
            "x64",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "dawn_standalone_tests_compile_only",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|Builder",
        short_name = "x64",
    ),
    cq_mirrors_console_view = "mirrors",
    siso_remote_jobs = siso.remote_jobs.LOW_JOBS_FOR_CI,
    **gpu.ci.parent_builder_branch_only_throttle_args
)

shared_gpu.ci.windows_builder(
    name = "Dawn Win11 arm64 Builder",
    description_html = "Builds Windows arm64 binaries using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
            "dawn_use_built_dxc",
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "win",
        ],
    ),
    targets = targets.bundle(
        # TODO(crbug.com/452840618): Change this to just dawn_standalone_tests_compile_only
        # once tests are enabled on Snapdragon X Elite devices in both Dawn and
        # Chromium.
        additional_compile_targets = [
            "dawn_end2end_tests",
            "dawn_perf_tests",
            "gl_tests",
            "gl_unittests",
            "telemetry_gpu_integration_test",
            "telemetry_gpu_unittests",
            "webgpu_blink_web_tests",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|Builder",
        short_name = "arm64",
    ),
    **gpu.ci.parent_builder_always_throttle_args
)

shared_gpu.ci.windows_builder(
    name = "Dawn Win11 arm64 DEPS Builder",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Builds Windows arm64 binaries using DEPS-ed in Dawn",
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
            target_arch = builder_config.target_arch.ARM,
            target_bits = 64,
            target_platform = builder_config.target_platform.WIN,
        ),
    ),
    gn_args = gn_args.config(
        configs = [
            "arm64",
            "dawn_use_built_dxc",
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "gpu_tests",
            "win",
        ],
    ),
    targets = targets.bundle(
        # TODO(crbug.com/452840618): Change this to just dawn_standalone_tests_compile_only
        # once tests are enabled on Snapdragon X Elite devices in both Dawn and
        # Chromium.
        additional_compile_targets = [
            "dawn_end2end_tests",
            "dawn_perf_tests",
            "gl_tests",
            "gl_unittests",
            "telemetry_gpu_integration_test",
            "telemetry_gpu_unittests",
            "webgpu_blink_web_tests",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|Builder",
        short_name = "arm64",
    ),
    **gpu.ci.parent_builder_branch_only_throttle_args
)

ci.thin_tester(
    name = "Dawn Win11 arm64 DEPS Release (Qualcomm Snapdragon X Elite)",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Windows 11/Qualcomm Snapdragon X Elite configs (Dell Latitude 7455)",
    parent = "ci/Dawn Win11 arm64 DEPS Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_win_x64_tests",
            # Software test coverage kept on this config since there are no
            # Win/ARM64 GCE instances.
            "gpu_dawn_web_platform_webgpu_cts_force_swiftshader",
        ],
        mixins = [
            "win11_qualcomm_snapdragon_x_elite_stable",
        ],
        per_test_modifications = {
            "gl_tests_passthrough": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/win.qualcomm.snapdragon_x_elite.gl_tests_passthrough.filter",
                ],
            ),
            "gl_unittests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/win.qualcomm.snapdragon_x_elite.gl_unittests.filter",
                ],
            ),
            "webgpu_cts_fxc_tests": targets.remove(
                reason = "WebGPU is only enabled on Qualcomm Windows devices where DXC is available. See crbug.com/475891205",
            ),
            "webgpu_cts_fxc_with_validation_tests": targets.remove(
                reason = "WebGPU is only enabled on Qualcomm Windows devices where DXC is available. See crbug.com/475891205",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|arm64|Qualcomm",
        short_name = "sdx",
    ),
)

ci.thin_tester(
    name = "Dawn Win11 arm64 Release (Qualcomm Snapdragon X Elite)",
    description_html = "Runs ToT Dawn tests on stable Windows 11/Qualcomm Snapdragon X Elite configs (Dell Latitude 7455)",
    parent = "ci/Dawn Win11 arm64 Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_win_x64_tests",
            # Software test coverage kept on this config since there are no
            # Win/ARM64 GCE instances.
            "gpu_dawn_web_platform_webgpu_cts_force_swiftshader",
        ],
        mixins = [
            "win11_qualcomm_snapdragon_x_elite_stable",
        ],
        per_test_modifications = {
            "gl_tests_passthrough": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/win.qualcomm.snapdragon_x_elite.gl_tests_passthrough.filter",
                ],
            ),
            "gl_unittests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/win.qualcomm.snapdragon_x_elite.gl_unittests.filter",
                ],
            ),
            "webgpu_cts_fxc_tests": targets.remove(
                reason = "WebGPU is only enabled on Qualcomm Windows devices where DXC is available. See crbug.com/475891205",
            ),
            "webgpu_cts_fxc_with_validation_tests": targets.remove(
                reason = "WebGPU is only enabled on Qualcomm Windows devices where DXC is available. See crbug.com/475891205",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|arm64|Qualcomm",
        short_name = "sdx",
    ),
)

# Note that the Win testers are all thin Linux VMs, triggering jobs on the
# physical Win hardware in the Swarming pool, which is why they run on linux
ci.thin_tester(
    name = "Dawn Win10 x64 DEPS Release (Intel)",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Windows 10/Intel UHD 630 configs",
    parent = "ci/Dawn Win10 x64 DEPS Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_win_x64_tests",
        ],
        mixins = [
            # TODO(crbug.com/581458341): Remove the limited capacity mixin if
            # we ever manage to get the fleet usage under control.
            "limited_capacity_bot",
            "win10_intel_uhd_630_stable",
        ],
        per_test_modifications = {
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "Remove from bots where capacity is constrained.",
            ),
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_with_validation_tests": targets.remove(
                reason = "Remove from bots where capacity is constrained.",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|x64|Intel",
        short_name = "630",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Win10 x64 DEPS Release (NVIDIA)",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Windows 10/NVIDIA GTX 1660 configs",
    parent = "ci/Dawn Win10 x64 DEPS Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_win_x64_tests",
        ],
        mixins = [
            "win10_nvidia_gtx_1660_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_tests": targets.mixin(
                # Mostly equivalent test coverage is provided by the version
                # with backend validation enabled and the GTX 1660 fleet is
                # overloaded. See crbug.com/559526702.
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|x64|Nvidia",
        short_name = "1660",
    ),
    cq_mirrors_console_view = "mirrors",
    # Can hit the default build timeout if no tasks end up being deduped.
    execution_timeout = 4 * time.hour,
)

ci.thin_tester(
    name = "Dawn Win x64 DEPS Release (Software)",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on Windows with software renderers",
    parent = "ci/Dawn Win10 x64 DEPS Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_software",
            "gpu_dawn_web_platform_webgpu_cts_force_swiftshader",
        ],
        mixins = [
            "gpu_win_gce_stable",
        ],
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|x64",
        short_name = "sw",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Win10 x64 Experimental Release (Intel)",
    description_html = "Runs ToT Dawn tests on experimental Windows 10/Intel UHD 630 configs",
    parent = "Dawn Win10 x64 Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental driver is identical to the stable driver, this
        # should be running the gpu_noop_sleep_telemetry_test. Otherwise, it
        # should be running the same test_suites as
        # 'Dawn Win10 x64 Release (Intel)'
        targets = [
            "gpu_noop_sleep_telemetry_test",
        ],
        mixins = [
            "limited_capacity_bot",
            "win10_intel_uhd_630_experimental",
        ],
        per_test_modifications = {
            # "webgpu_blink_web_tests_with_backend_validation": targets.remove(
            #     reason = "Remove from bots where capacity is constrained.",
            # ),
            # "webgpu_cts_dedicated_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
            # "webgpu_cts_service_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
            # "webgpu_cts_shared_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
            # "webgpu_cts_with_validation_tests": targets.remove(
            #     reason = "Remove from bots where capacity is constrained.",
            # ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Windows|x64|Intel",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Win10 x64 Release (Intel)",
    description_html = "Runs ToT Dawn tests on stable Windows 10/Intel UHD 630 configs",
    parent = "Dawn Win10 x64 Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_telemetry_win_x64_tests",
        ],
        mixins = [
            # TODO(crbug.com/581458341): Remove the limited capacity mixin if
            # we ever manage to get the fleet usage under control.
            "limited_capacity_bot",
            "win10_intel_uhd_630_stable",
        ],
        per_test_modifications = {
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "Remove from bots where capacity is constrained.",
            ),
            "webgpu_cts_dedicated_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_service_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_shared_worker_tests": targets.remove(
                reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            ),
            "webgpu_cts_with_validation_tests": targets.remove(
                reason = "Remove from bots where capacity is constrained.",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x64|Intel",
        short_name = "630",
    ),
)

ci.thin_tester(
    name = "Dawn Win10 x64 Release (Intel UHD 770)",
    description_html = "Runs ToT Dawn tests on stable Windows 10/Intel UHD 770 configs",
    parent = "Dawn Win10 x64 Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "gpu_dawn_telemetry_win_x64_tests",
            "gpu_dawn_integration_gtests_passthrough_win_x64",
            "gpu_dawn_isolated_scripts_hardware",
        ],
        mixins = [
            "win10_intel_uhd_770_stable",
            # TODO(b/400462723): Remove the limited_capacity_bot mixin once the
            # issue with machines going offline is resolved.
            "limited_capacity_bot",
        ],
        per_test_modifications = {
            "gl_tests_passthrough": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/win.uhd_770.gl_tests_passthrough.filter",
                ],
            ),
            # TODO(crbug.com/453705239): Extra shards are needed here because UHD 770 bots are
            # unexpectedly slow compared to UHD 630. Fix this and remove these modifications.
            "dawn_end2end_validation_layers_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 16,
                ),
            ),
            "dawn_end2end_no_dxc_validation_layers_tests": targets.mixin(
                swarming = targets.swarming(
                    shards = 16,
                ),
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x64|Intel",
        short_name = "770",
    ),
    # Can hit the default build timeout if no tasks end up being deduped.
    execution_timeout = 5 * time.hour,
)

ci.thin_tester(
    name = "Dawn Win10 x64 Experimental Release (NVIDIA)",
    description_html = "Runs ToT Dawn tests on experimental Windows 10/NVIDIA GTX 1660 configs",
    parent = "Dawn Win10 x64 Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental driver is identical to the stable driver, this
        # should be running the gpu_noop_sleep_telemetry_test. Otherwise, it
        # should be running the same test_suites as
        # 'Dawn Win10 x64 Release (NVIDIA)'
        targets = [
            "gpu_noop_sleep_telemetry_test",
        ],
        mixins = [
            "limited_capacity_bot",
            "win10_nvidia_gtx_1660_experimental",
        ],
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Windows|x64|Nvidia",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
    execution_timeout = 6 * time.hour,
)

ci.thin_tester(
    name = "Dawn Win10 x64 Release (NVIDIA)",
    description_html = "Runs ToT Dawn tests on stable Windows 10/NVIDIA GTX 1660 configs",
    parent = "Dawn Win10 x64 Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_webgpu_cts_default_features",
            targets.bundle(
                targets = "gpu_dawn_telemetry_win_x64_tests",
                mixins = [
                    targets.mixin(
                        args = [
                            # TODO(crbug.com/574658973): Remove this once the
                            # driver shader cache slowdown is resolved.
                            "--clear-system-shader-cache",
                        ],
                    ),
                ],
            ),
        ],
        mixins = [
            "win10_nvidia_gtx_1660_stable",
        ],
        per_test_modifications = {
            "webgpu_cts_default_features_tests": targets.mixin(
                ci_only = True,
            ),
            "webgpu_cts_tests": targets.mixin(
                # Mostly equivalent test coverage is provided by the version
                # with backend validation enabled and the GTX 1660 fleet is
                # overloaded. See crbug.com/559526702.
                ci_only = True,
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x64|Nvidia",
        short_name = "1660",
    ),
    # Can hit the default build timeout if no tasks end up being deduped.
    execution_timeout = 4 * time.hour,
)

ci.thin_tester(
    name = "Dawn Win x64 Release (Software)",
    description_html = "Runs ToT Dawn tests on Windows with software renderers",
    parent = "Dawn Win10 x64 Builder",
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
            target_platform = builder_config.target_platform.WIN,
        ),
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_software",
            "gpu_dawn_web_platform_webgpu_cts_force_swiftshader",
        ],
        mixins = [
            "gpu_win_gce_stable",
        ],
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE_X64,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x64",
        short_name = "sw",
    ),
)

shared_gpu.ci.windows_builder(
    name = "Dawn Win10 x86 Builder",
    description_html = "Builds Windows x86 binaries using ToT Dawn",
    builder_spec = builder_config.builder_spec(
        gclient_config = builder_config.gclient_config(
            config = "chromium",
            apply_configs = [
                "dawn_top_of_tree",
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
        gn_check_generated = True,
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "x86",
            "gpu_tests",
            "win",
        ],
    ),
    targets = targets.bundle(),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|Builder",
        short_name = "x86",
    ),
    siso_remote_jobs = siso.remote_jobs.LOW_JOBS_FOR_CI,
    **gpu.ci.parent_builder_always_throttle_args
)

shared_gpu.ci.windows_builder(
    name = "Dawn Win10 x86 DEPS Builder",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Builds Windows x86 binaries using DEPS-ed in Dawn",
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
        run_tests_serially = True,
    ),
    gn_args = gn_args.config(
        configs = [
            "dawn_enable_opengles",
            "release_builder",
            "dcheck_always_on",
            "minimal_symbols",
            "remoteexec",
            "x86",
            "gpu_tests",
            "win",
        ],
    ),
    targets = targets.bundle(
        targets = [
            "dawn_standalone_tests_compile_only",
        ],
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|Builder",
        short_name = "x86",
    ),
    cq_mirrors_console_view = "mirrors",
    siso_remote_jobs = siso.remote_jobs.LOW_JOBS_FOR_CI,
    **gpu.ci.parent_builder_branch_only_throttle_args
)

# Note that the Win testers are all thin Linux VMs, triggering jobs on the
# physical Win hardware in the Swarming pool, which is why they run on linux
ci.thin_tester(
    name = "Dawn Win10 x86 DEPS Release (Intel)",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Windows 10/Intel UHD 630 configs",
    parent = "ci/Dawn Win10 x86 DEPS Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_webgpu_cts_fxc",
        ],
        mixins = [
            # TODO(crbug.com/581458341): Remove the limited capacity mixin if
            # we ever manage to get the fleet usage under control.
            "limited_capacity_bot",
            "win10_intel_uhd_630_stable",
        ],
        per_test_modifications = {
            "webgpu_blink_web_tests": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_cts_fxc_with_validation_tests": targets.remove(
                reason = [
                    "Disable testing with validation on x86 where they frequently OOM.",
                    "See crbug.com/1444815.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|x86|Intel",
        short_name = "630",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Win10 x86 DEPS Release (NVIDIA)",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on stable Windows 10/NVIDIA GTX 1660 configs",
    parent = "ci/Dawn Win10 x86 DEPS Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_webgpu_cts_fxc",
        ],
        mixins = [
            "win10_nvidia_gtx_1660_stable",
        ],
        per_test_modifications = {
            "webgpu_blink_web_tests": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_cts_fxc_with_validation_tests": targets.remove(
                reason = [
                    "Disable testing with validation on x86 where they frequently OOM.",
                    "See crbug.com/1444815.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|x86|Nvidia",
        short_name = "1660",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Win x86 DEPS Release (Software)",
    branch_selector = branches.selector.WINDOWS_BRANCHES,
    description_html = "Runs DEPS-ed in Dawn tests on Windows with software renderers",
    parent = "ci/Dawn Win10 x86 DEPS Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_software",
            "gpu_dawn_web_platform_webgpu_cts_force_swiftshader",
        ],
        mixins = [
            "gpu_win_gce_stable",
        ],
        per_test_modifications = {
            "webgpu_swiftshader_blink_web_tests": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_swiftshader_blink_web_tests_with_backend_validation": targets.remove(
                reason = "crbug.com/570690123",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "DEPS|Windows|x86",
        short_name = "sw",
    ),
    cq_mirrors_console_view = "mirrors",
)

ci.thin_tester(
    name = "Dawn Win10 x86 Experimental Release (Intel)",
    description_html = "Runs ToT Dawn tests on experimental Windows 10/Intel UHD 630 configs",
    parent = "Dawn Win10 x86 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental driver is identical to the stable driver, this
        # should be running the gpu_noop_sleep_telemetry_test. Otherwise, it
        # should be running the same test_suites as
        # 'Dawn Win10 x86 Release (Intel)'
        targets = [
            "gpu_noop_sleep_telemetry_test",
        ],
        mixins = [
            "limited_capacity_bot",
            "win10_intel_uhd_630_experimental",
        ],
        per_test_modifications = {
            # "webgpu_cts_dedicated_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
            # "webgpu_cts_fxc_with_validation_tests": targets.remove(
            #     reason = [
            #         "Disable testing with validation on x86 where they frequently OOM.",
            #         "See crbug.com/1444815.",
            #     ],
            # ),
            # "webgpu_cts_service_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
            # "webgpu_cts_shared_worker_tests": targets.remove(
            #     reason = "We only need coverage on one GPU per OS, so remove from lower capacity configs.",
            # ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Windows|x86|Intel",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Win10 x86 Experimental Release (NVIDIA)",
    description_html = "Runs ToT Dawn tests on experimental Windows 10/NVIDIA GTX 1660 configs",
    parent = "Dawn Win10 x86 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        # When the experimental driver is identical to the stable driver, this
        # should be running the gpu_noop_sleep_telemetry_test. Otherwise, it
        # should be running the same test_suites as 'Dawn Win10 x86 Release
        # (NVIDIA)'.
        targets = [
            targets.bundle(
                targets = "gpu_dawn_webgpu_cts_fxc",
                mixins = [
                    targets.mixin(
                        args = [
                            # TODO(crbug.com/574658973): Remove this once the
                            # driver shader cache slowdown is resolved.
                            "--clear-system-shader-cache",
                        ],
                    ),
                ],
            ),
            "gpu_dawn_integration_gtests_passthrough",
            "gpu_dawn_isolated_scripts_hardware",
        ],
        mixins = [
            "limited_capacity_bot",
            "win10_nvidia_gtx_1660_experimental",
        ],
        per_test_modifications = {
            "gl_unittests": targets.mixin(
                args = [
                    "--test-launcher-filter-file=../../testing/buildbot/filters/win.nvidia.gtx.1660.gl_unittests.filter",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    # Uncomment this entry when this experimental tester is actually in use.
    # NEXT TIME THIS IS ENABLED: Remove this builder from the GPU UPF's
    # GetFakeCiBuilders list. Buildbucket builds are only kept for ~2 years and
    # this experimental builder has been unused for long enough that all of its
    # builds have aged out, which then breaks the UPF.
    # console_view_entry = consoles.console_view_entry(
    #     category = "ToT|Windows|x86|Nvidia",
    #     short_name = "exp",
    # ),
    list_view = "chromium.gpu.experimental",
)

ci.thin_tester(
    name = "Dawn Win10 x86 Release (Intel)",
    description_html = "Runs ToT Dawn tests on stable Windows 10/Intel UHD 630 configs",
    parent = "Dawn Win10 x86 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_webgpu_cts_fxc",
        ],
        mixins = [
            # TODO(crbug.com/581458341): Remove the limited capacity mixin if
            # we ever manage to get the fleet usage under control.
            "limited_capacity_bot",
            "win10_intel_uhd_630_stable",
        ],
        per_test_modifications = {
            "webgpu_blink_web_tests": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_cts_fxc_with_validation_tests": targets.remove(
                reason = [
                    "Disable testing with validation on x86 where they frequently OOM.",
                    "See crbug.com/1444815.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x86|Intel",
        short_name = "630",
    ),
)

ci.thin_tester(
    name = "Dawn Win10 x86 Release (NVIDIA)",
    description_html = "Runs ToT Dawn tests on stable Windows 10/NVIDIA GTX 1660 configs",
    parent = "Dawn Win10 x86 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_hardware",
            "gpu_common_gtests_passthrough",
            "gpu_dawn_webgpu_cts_fxc",
        ],
        mixins = [
            "win10_nvidia_gtx_1660_stable",
        ],
        per_test_modifications = {
            "webgpu_blink_web_tests": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_blink_web_tests_with_backend_validation": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_cts_fxc_with_validation_tests": targets.remove(
                reason = [
                    "Disable testing with validation on x86 where they frequently OOM.",
                    "See crbug.com/1444815.",
                ],
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x86|Nvidia",
        short_name = "1660",
    ),
)

ci.thin_tester(
    name = "Dawn Win x86 Release (Software)",
    description_html = "Runs ToT Dawn tests on Windows with software renderers",
    parent = "Dawn Win10 x86 Builder",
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
        run_tests_serially = True,
    ),
    targets = targets.bundle(
        targets = [
            "dawn_chromium_isolated_scripts_software",
            "gpu_dawn_web_platform_webgpu_cts_force_swiftshader",
        ],
        mixins = [
            "gpu_win_gce_stable",
        ],
        per_test_modifications = {
            "webgpu_swiftshader_blink_web_tests": targets.remove(
                reason = "crbug.com/570690123",
            ),
            "webgpu_swiftshader_blink_web_tests_with_backend_validation": targets.remove(
                reason = "crbug.com/570690123",
            ),
        },
    ),
    targets_settings = targets.settings(
        browser_config = targets.browser_config.RELEASE,
        os_type = targets.os_type.WINDOWS,
    ),
    console_view_entry = consoles.console_view_entry(
        category = "ToT|Windows|x86",
        short_name = "sw",
    ),
)
