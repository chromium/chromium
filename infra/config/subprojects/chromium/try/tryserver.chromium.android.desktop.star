# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Definitions of builders in the tryserver.chromium.android builder group."""

load("@chromium-luci//branches.star", "branches")
load("@chromium-luci//builders.star", "builders", "os")
load("@chromium-luci//consoles.star", "consoles")
load("@chromium-luci//gn_args.star", "gn_args")
load("@chromium-luci//try.star", "try_")
load("//lib/siso.star", "siso")
load("//lib/try_constants.star", "try_constants")
load("//project.star", "settings")

try_.defaults.set(
    executable = try_constants.DEFAULT_EXECUTABLE,
    builder_group = "tryserver.chromium.android",
    pool = try_constants.DEFAULT_POOL,
    builderless = True,
    cores = 8,
    os = os.LINUX_DEFAULT,
    compilator_cores = 32,
    contact_team_email = "clank-engprod@google.com",
    execution_timeout = try_constants.DEFAULT_EXECUTION_TIMEOUT,
    experiments = {
        "chromium_tests.resultdb_module": 100,
        "luci.buildbucket.run_in_turboci.grpc_client": 100,
        "luci.buildbucket.run_in_turboci": 100,
    },
    orchestrator_cores = 4,
    service_account = try_constants.DEFAULT_SERVICE_ACCOUNT,
    siso_keep_going = siso.KEEP_GOING,
    siso_project = siso.project.DEFAULT_UNTRUSTED,
    siso_remote_jobs = siso.remote_jobs.LOW_JOBS_FOR_CQ,
)

consoles.list_view(
    name = "tryserver.chromium.android.desktop",
    branch_selector = branches.selector.ANDROID_BRANCHES,
)

try_.builder(
    name = "android-desktop-arm64-clobber-rel",
    mirrors = [
        "ci/android-desktop-arm64-archive-rel",
    ],
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-arm64-archive-rel",
            "release_try_builder",
            "chrome_with_codecs",
        ],
    ),
    cores = 32,
    ssd = True,
    properties = {
        # The format of these properties is defined at archive/properties.proto
        "$build/archive": {
            "source_side_spec_path": [
                "src",
                "infra",
                "archive_config",
                "android-desktop-arm64-archive-rel.json",
            ],
            "verify_paths_only": True,
        },
    },
)

try_.builder(
    name = "android-desktop-x64-clobber-rel",
    mirrors = [
        "ci/android-desktop-x64-archive-rel",
    ],
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-x64-archive-rel",
            "release_try_builder",
            "chrome_with_codecs",
        ],
    ),
    cores = 32,
    ssd = True,
    properties = {
        # The format of these properties is defined at archive/properties.proto
        "$build/archive": {
            "source_side_spec_path": [
                "src",
                "infra",
                "archive_config",
                "android-desktop-x64-archive-rel.json",
            ],
            "verify_paths_only": True,
        },
    },
)

try_.builder(
    name = "android-desktop-arm64-compile-rel",
    branch_selector = branches.selector.ANDROID_BRANCHES,
    mirrors = [
        "ci/android-desktop-arm64-compile-rel",
    ],
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-arm64-compile-rel",
            "release_try_builder",
        ],
    ),
    cores = 32,
    ssd = True,
)

try_.orchestrator_builder(
    name = "android-desktop-x64-rel",
    branch_selector = branches.selector.ANDROID_BRANCHES,
    mirrors = [
        "ci/android-desktop-x64-compile-rel",
        "ci/android-desktop-x64-rel-15-tests",
    ],
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-x64-compile-rel",
            "release_try_builder",
            "use_clang_coverage",
            "use_java_coverage",
            "partial_code_coverage_instrumentation",
        ],
    ),
    compilator = "android-desktop-x64-rel-compilator",
    coverage_test_types = ["unit", "overall"],
    # TODO(crbug.com/40241638): Use orchestrator pool once overloaded test pools
    # are addressed
    # use_orchestrator_pool = True,
    cq_settings = try_.cq_settings(
        equivalent_builder = "{}:try/android-internal-desktop-x64-rel".format(settings.chrome_project),
        equivalent_builder_percentage = 100,
        equivalent_builder_whitelist = "google/chrome-al-eng@google.com",
        on_default_cq = True,
    ),
    experiments = {
        # crbug.com/40617829
        "chromium.enable_cleandead": 100,
        # go/rts-project-proposal
        "chromium_rts.filter_file_analysis": 100,
        # crbug.com/40280175
        "chromium_checkout.expand_submodules": 100,
    },
    main_list_view = "try",
    use_clang_coverage = True,
    use_java_coverage = True,
)

try_.compilator_builder(
    name = "android-desktop-x64-rel-compilator",
    branch_selector = branches.selector.ANDROID_BRANCHES,
    main_list_view = "try",
)

try_.builder(
    name = "android-desktop-arm64-compile-dbg",
    branch_selector = branches.selector.ANDROID_BRANCHES,
    mirrors = [
        "ci/android-desktop-arm64-compile-dbg",
    ],
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-arm64-compile-dbg",
            "debug_try_builder",
        ],
    ),
    cores = 32,
    ssd = True,
)

try_.builder(
    name = "android-desktop-x64-compile-dbg",
    branch_selector = branches.selector.ANDROID_BRANCHES,
    mirrors = [
        "ci/android-desktop-x64-compile-dbg",
    ],
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-x64-compile-dbg",
            "debug_try_builder",
        ],
    ),
    cores = 32,
    ssd = True,
)

try_.builder(
    name = "android-desktop-arm64-deterministic-rel",
    description_html = "Deterministic arm64 release trybot for Android Desktop.",
    executable = "recipe:swarming/deterministic_build",
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-arm64-deterministic-rel",
        ],
    ),
    ssd = True,
    execution_timeout = 6 * time.hour,
)

try_.builder(
    name = "android-desktop-arm64-deterministic-dbg",
    description_html = "Deterministic arm64 dbg build for Android Desktop.",
    executable = "recipe:swarming/deterministic_build",
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-arm64-deterministic-dbg",
        ],
    ),
    free_space = builders.free_space.high,
    execution_timeout = 6 * time.hour,
)

try_.builder(
    name = "android-desktop-x64-deterministic-rel",
    description_html = "Deterministic x64 release trybot for Android Desktop.",
    executable = "recipe:swarming/deterministic_build",
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-x64-deterministic-rel",
        ],
    ),
    ssd = True,
    execution_timeout = 6 * time.hour,
)

try_.builder(
    name = "android-desktop-x64-deterministic-dbg",
    description_html = "Deterministic x64 dbg build for Android Desktop.",
    executable = "recipe:swarming/deterministic_build",
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-x64-deterministic-dbg",
        ],
    ),
    free_space = builders.free_space.high,
    execution_timeout = 6 * time.hour,
)

try_.builder(
    name = "android-desktop-15-x64-fyi-rel",
    mirrors = [
        "ci/android-desktop-15-x64-fyi-rel",
    ],
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-15-x64-fyi-rel",
            "release_try_builder",
        ],
    ),
    ssd = True,
)

try_.builder(
    name = "android-desktop-x64-rel-17-tests",
    description_html = "Run Chromium tests on Android 17 Desktop emulator.",
    mirrors = [
        "ci/android-desktop-x64-compile-rel",
        "ci/android-desktop-x64-rel-17-tests",
    ],
    gn_args = gn_args.config(
        configs = [
            "ci/android-desktop-x64-compile-rel",
            "release_try_builder",
        ],
    ),
    ssd = True,
    experiments = {
        "chromium_rts.filter_file_analysis": 100,
    },
)

try_.builder(
    name = "android-desktop-arm64-binary-size",
    # TODO(crbug.com/439887309): Enable on ANDROID_BRANCHES
    #branch_selector = branches.selector.ANDROID_BRANCHES,
    description_html = "Measures binary size of android-desktop on arm64.",
    executable = "recipe:binary_size_trybot",
    gn_args = gn_args.config(
        configs = [
            "android_desktop",
            "android_builder",
            "arm64",
            "chrome_with_codecs",
            "remoteexec",
            "minimal_symbols",
            "official_optimize",
            # TODO(crbug.com/433988303): Swap to stable.
            "dev_channel",
            "no_v8_builtins_optimization",
        ],
    ),
    cores = 32,
    ssd = True,
    contact_team_email = "clank-engprod@google.com",
    main_list_view = "try",
    properties = {
        "$build/binary_size": {
            # Static initializer and expectation checks are not configured for
            # desktop.
            "analyze_targets": [
                "//chrome/android:chrome_public_minimal_apks",
                "//tools/binary_size:binary_size_trybot_py",
            ],
            "compile_targets": [
                "chrome_public_minimal_apks",
            ],
            "size_config_json": "config/ChromeDesktop_size_config.json",
            # Tip-of-tree analysis is uploaded only for android-binary-size,
            # which measures different artifacts.
            "use_tot_analysis": False,
        },
    },
    siso_remote_linking = False,
)

try_.builder(
    name = "android-desktop-x64-binary-size",
    # TODO(crbug.com/439887309): Enable on ANDROID_BRANCHES
    #branch_selector = branches.selector.ANDROID_BRANCHES,
    description_html = "Measures binary size of android-desktop on x64.",
    executable = "recipe:binary_size_trybot",
    gn_args = gn_args.config(
        configs = [
            "android_desktop",
            "android_builder",
            "x64",
            "chrome_with_codecs",
            "remoteexec",
            "minimal_symbols",
            "official_optimize",
            # TODO(crbug.com/433988303): Swap to stable.
            "dev_channel",
            "no_v8_builtins_optimization",
        ],
    ),
    cores = 32,
    ssd = True,
    contact_team_email = "clank-engprod@google.com",
    main_list_view = "try",
    properties = {
        "$build/binary_size": {
            # Static initializer and expectation checks are not configured for
            # desktop.
            "analyze_targets": [
                "//chrome/android:chrome_public_minimal_apks",
                "//tools/binary_size:binary_size_trybot_py",
            ],
            "compile_targets": [
                "chrome_public_minimal_apks",
            ],
            "size_config_json": "config/ChromeDesktop_size_config.json",
            # Tip-of-tree analysis is uploaded only for android-binary-size,
            # which measures different artifacts.
            "use_tot_analysis": False,
        },
    },
    siso_remote_linking = False,
)
