# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# Execute this file to set up some common GN arg configs for Chromium builders.

load("@chromium-luci//gn_args.star", "gn_args")

gn_args.config(
    name = "amd64-generic",
    args_file = "//build/args/chromeos/amd64-generic.gni",
)

gn_args.config(
    name = "amd64-generic-crostoolchain",
    args_file = "//build/args/chromeos/amd64-generic-crostoolchain.gni",
)

gn_args.config(
    name = "amd64-generic-vm",
    args_file = "//build/args/chromeos/amd64-generic-vm.gni",
)

gn_args.config(
    name = "android",
    args = {
        "target_os": "android",
    },
)

gn_args.config(
    name = "android_asan",
    args = {
        "is_asan": True,
        "default_min_sdk_version": 27,
    },
)

# We build Android with codecs on most bots to ensure maximum test
# coverage, but use 'android_builder_without_codecs' on bots responsible for
# building publicly advertised non-Official Android builds --
# which are not allowed to have proprietary codecs enabled.
gn_args.config(
    name = "android_builder",
    configs = [
        "android_builder_without_codecs",
        "chrome_with_codecs",
    ],
)

# Builders never have a use for android:debuggable="true". They do not use
# JWDP (java debugger), and do not need it to access application files
# since they always use userdebug OS builds (which have root access).
# android:debuggable="true" causes ART to run more slowly, so tests run
# faster without it. https://crbug.com/1276429
gn_args.config(
    name = "android_non_debuggable",
    args = {
        "debuggable_apks": False,
    },
)

gn_args.config(
    name = "android_builder_without_codecs",
    configs = [
        "android",
        "android_non_debuggable",
    ],
)

# For builds requiring debuggable_apks.
gn_args.config(
    name = "debuggable_apks",
    args = {
        "debuggable_apks": True,
    },
)

# For Android builds requiring is_desktop_android.
gn_args.config(
    name = "android_desktop",
    args = {
        "is_desktop_android": True,
    },
)

# Representative GN args for Android developer builds.
gn_args.config(
    name = "android_developer",
    args = {
        # Developer uses build_server, but that needs autoninja. So disable static analysis on bots.
        "android_static_analysis": "off",
    },
    configs = [
        "android",
        "debug",
        "minimal_symbols",
        "x64",
    ],
)

# It's significantly faster to build without static analysis checks.
gn_args.config(
    name = "android_fastbuild",
    args = {
        "android_static_analysis": "off",
        # Still want TraceReferences checks, which impact targets that enable R8.
        "enable_r8_tracerefs": True,
    },
)

# This will not be the default anymore so must explicitly be set on bots.
gn_args.config(
    name = "android_with_static_analysis",
    args = {
        "android_static_analysis": "on",
    },
)

gn_args.config(
    name = "android_low_end_secondary_toolchain",
    args = {
        "is_high_end_android_secondary_toolchain": False,
    },
)

# TODO(crbug.com/40105916): This is temporary. We'd like to run a
# smoke test on android_binary_sizes to ensure coverage of proguard, at
# which point we can merge this into android_fastbuild. Until then, only
# disable proguard on a few bots to gather metrics on the effect on build
# times.
gn_args.config(
    name = "android_no_proguard",
    args = {
        "is_java_debug": True,
    },
)

gn_args.config(
    name = "angle_deqp_tests",
    args = {
        "build_angle_deqp_tests": True,
    },
)

gn_args.config(
    name = "arm",
    args = {
        "target_cpu": "arm",
    },
)

gn_args.config(
    name = "arm-generic",
    args_file = "//build/args/chromeos/arm-generic.gni",
)

gn_args.config(
    name = "arm-generic-crostoolchain",
    args_file = "//build/args/chromeos/arm-generic-crostoolchain.gni",
)

gn_args.config(
    name = "arm64",
    args = {
        "target_cpu": "arm64",
    },
)

gn_args.config(
    name = "arm64-generic",
    args_file = "//build/args/chromeos/arm64-generic.gni",
)

gn_args.config(
    name = "arm64-generic-crostoolchain",
    args_file = "//build/args/chromeos/arm64-generic-crostoolchain.gni",
)

gn_args.config(
    name = "arm64-generic-vm",
    args_file = "//build/args/chromeos/arm64-generic-vm.gni",
)

gn_args.config(
    name = "arm64_host",
    args = {
        "test_host_cpu": "arm64",
    },
    configs = [
        "arm64",
    ],
)

gn_args.config(
    name = "asan",
    args = {
        "is_asan": True,
    },
)

gn_args.config(
    name = "blink_enable_generated_code_formatting",
    args = {
        "blink_enable_generated_code_formatting": True,
    },
)

gn_args.config(
    name = "blink_symbol",
    args = {
        "blink_symbol_level": 1,
    },
)

gn_args.config(
    name = "cast_android",
    args_file = "//chromecast/build/args/config/android.gni",
    configs = [
        "cast_receiver",
        "android",
        "minimal_symbols",
        "static",
    ],
)

gn_args.config(
    name = "cast_linux",
    args_file = "//chromecast/build/args/config/linux.gni",
    configs = [
        "cast_receiver",
        "linux",
        "minimal_symbols",
        "static",
    ],
)

gn_args.config(
    name = "cast_debug",
    args = {
        "cast_is_debug": True,
    },
    configs = [
        "debug",
        "dcheck_always_on",
    ],
)

gn_args.config(
    name = "cast_java_debug",
    args = {
        "is_java_debug": True,
    },
)

gn_args.config(
    name = "cast_java_release",
    args = {
        "is_java_debug": False,
    },
)

gn_args.config(
    name = "cast_release",
    args = {
        "cast_is_debug": False,
    },
    configs = [
        "dcheck_off",
        "release",
    ],
)

gn_args.config(
    name = "disable_jni_multiplexing",
    args = {
        "enable_jni_multiplexing": False,
    },
)

gn_args.config(
    name = "cast_receiver",
    args = {
        "enable_cast_receiver": True,
    },
)

gn_args.config(
    name = "cast_receiver_perf_optimized",
    args_file = "//build/config/fuchsia/perf_optimized_cast_receiver_args.gn",
)

gn_args.config(
    name = "cast_receiver_size_optimized",
    args_file = "//build/config/fuchsia/size_optimized_cast_receiver_args.gn",
)

gn_args.config(
    name = "centipede",
    args = {
        "use_centipede": True,
    },
)

gn_args.config(
    name = "cfi",
    args = {
        "is_cfi": True,
    },
)

gn_args.config(
    name = "cfi_diag",
    args = {
        "use_cfi_diag": True,
    },
)

gn_args.config(
    name = "cfi_full",
    args = {
        "use_cfi_cast": True,
    },
    configs = [
        "cfi",
    ],
)

gn_args.config(
    name = "cfi_icall",
    args = {
        "use_cfi_icall": True,
    },
)

gn_args.config(
    name = "cfi_recover",
    args = {
        "use_cfi_recover": True,
    },
)

gn_args.config(
    name = "cfm",
    args = {
        "is_cfm": True,
    },
)

gn_args.config(
    name = "chrome_for_testing",
    args = {
        "is_chrome_for_testing": True,
    },
)

gn_args.config(
    name = "chrome_with_codecs",
    args = {
        "proprietary_codecs": True,
    },
    configs = [
        "ffmpeg_branding_chrome",
    ],
)

gn_args.config(
    name = "chromeos",
    args = {
        "target_os": "chromeos",
    },
)

gn_args.config(
    name = "chromeos_codecs",
    args = {
        "proprietary_codecs": True,
    },
    configs = [
        "ffmpeg_branding_chromeos",
    ],
)

gn_args.config(
    name = "chromeos_with_codecs",
    configs = [
        "chromeos",
        "chromeos_codecs",
    ],
)

gn_args.config(
    name = "chromeos_device",
    configs = [
        "chromeos",
    ],
    args = {
        "is_chromeos_device": True,
    },
)

gn_args.config(
    name = "clang",
    args = {
        "is_clang": True,
    },
)

# The gn suffix distinguishes this from the "clang_tot" gclient config
gn_args.config(
    name = "clang_tot_gn",
    args = {
        "llvm_force_head_revision": True,
    },
    configs = [
        "clang",
    ],
)

# The gn suffix distinguishes this from the "rust_tot" gclient config
gn_args.config(
    name = "rust_tot_gn",
    args = {
        "rust_force_head_revision": True,
    },
    configs = [
        "clang",
        "enable_rust_clippy",
    ],
)

gn_args.config(
    name = "no_treat_warnings_as_errors",
    args = {
        "treat_warnings_as_errors": False,
    },
)

gn_args.config(
    name = "codesearch_builder",
    args = {
        "clang_use_chrome_plugins": False,
        "enable_kythe_annotations": True,
    },
    configs = [
        "blink_enable_generated_code_formatting",
    ],
)

gn_args.config(
    name = "compile_only",
    configs = [
        "no_symbols",
    ],
)

gn_args.config(
    name = "cronet_android",
    args = {
        # DO NOT ADD GN ARGS HERE. Special snowflake gn args are a pain to
        # maintain; see https://crbug.com/40287068. Instead, change the GN arg
        # declaration so that the default value for the arg is derived from the
        # `is_cronet_build` GN arg.
    },
    configs = [
        "android",
        "cronet_common",
    ],
)

gn_args.config(
    name = "cronet_common",
    args = {
        # DO NOT ADD GN ARGS HERE. Special snowflake gn args are a pain to
        # maintain; see https://crbug.com/40287068. Instead, change the GN arg
        # declaration so that the default value for the arg is derived from the
        # `is_cronet_build` GN arg.
        "is_cronet_build": True,
    },
)

gn_args.config(
    name = "dawn_enable_opengles",
    args = {
        "dawn_enable_opengles": True,
    },
)

gn_args.config(
    name = "dawn_use_built_dxc",
    args = {
        "dawn_use_built_dxc": True,
    },
)

gn_args.config(
    name = "dawn_use_swiftshader",
    args = {
        "dawn_use_swiftshader": True,
    },
)

gn_args.config(
    name = "dcheck_always_on",
    args = {
        "dcheck_always_on": True,
    },
)

gn_args.config(
    name = "dcheck_off",
    args = {
        "dcheck_always_on": False,
    },
)

gn_args.config(
    name = "debug",
    args = {
        "is_debug": True,
    },
)

gn_args.config(
    name = "debug_builder",
    configs = [
        "debug",
        "minimal_symbols",
    ],
)

gn_args.config(
    name = "debug_try_builder",
    configs = [
        "debug_builder",
    ],
)

gn_args.config(
    name = "debug_static_builder",
    configs = [
        "debug",
        "static",
        "minimal_symbols",
    ],
)

gn_args.config(
    name = "dev_channel",
    args = {
        "android_channel": "dev",
    },
)

gn_args.config(
    name = "developer",
    configs = [
        "debug",
        "full_symbols",
    ],
)

gn_args.config(
    name = "disable_seed_corpus",
    args = {
        "archive_seed_corpus": False,
    },
)

# TODO(crbug.com/40101527): Explicitly enable DirectX 12.
gn_args.config(
    name = "dx12vk",
    configs = [
        "enable_vulkan",
    ],
)

gn_args.config(
    name = "enable_android_secondary_abi",
    args = {
        "enable_android_secondary_abi": True,
    },
)

# Enables Asan backup ref ptr v2 service for Asan build. This enables raw_ptr
# refcount emulation on Asan build, but at the cost of some runtime
# performance. This feature depends on Asan, BackupRefPtr, and Asan hooks.
gn_args.config(
    name = "enable_asan_backup_ref_ptr_v2",
    args = {
        "use_asan_backup_ref_ptr_v2": True,
    },
)

# Enables backup ref ptr by changing the default value of the feature flag.
# This sets the default value of PartitionAllocBackupRefPtr to enabled, with
# enabled-processes = non-renderer:
# https://source.chromium.org/chromium/chromium/src/+/main:base/allocator/partition_alloc_features.cc;drc=ec53a834a53b2d2f780e83614036a8dc89a247b5;l=105
gn_args.config(
    name = "enable_backup_ref_ptr_feature_flag",
    args = {
        "enable_backup_ref_ptr_feature_flag": True,
    },
)

# Enables the instance tracer for BackupRefPtr. This provides more useful stack
# traces when triggering the dangling pointer detector, but at the cost of some
# runtime performance (last measured at ~10% in release builds).
gn_args.config(
    name = "enable_backup_ref_ptr_instance_tracer",
    args = {
        "enable_backup_ref_ptr_instance_tracer": True,
    },
)

gn_args.config(
    name = "enable_blink_animation_use_time_delta",
    args = {
        "blink_animation_use_time_delta": True,
    },
)

gn_args.config(
    name = "enable_blink_heap_verification",
    args = {
        "cppgc_enable_verify_heap": True,
    },
)

# Enables dangling raw pointer detection.
# This configuration will silently deactivate the ref count cookie in:
# https://crsrc.org/c/base/allocator/partition_allocator/partition_alloc_config.h;l=208-216;drc=2d195004c75699bdd87c69cdb7e8d293249dcfdd
gn_args.config(
    name = "enable_dangling_raw_ptr_checks",
    args = {
        "enable_dangling_raw_ptr_checks": True,
    },
)

# iOS can't use enable_dangling_raw_ptr_checks, since there are some configurations
# that do not build with backup ref ptr. Instead, enable dangling_raw_ptr via
# ios_enable_dangling_raw_ptr_checks
gn_args.config(
    name = "ios_enable_dangling_raw_ptr_checks",
    args = {
        "ios_enable_dangling_raw_ptr_checks": True,
    },
)

# Changes the default of the dangling raw pointer detection feature flag,
# enabling it on all runs.
gn_args.config(
    name = "enable_dangling_raw_ptr_feature_flag",
    args = {
        "enable_dangling_raw_ptr_feature_flag": True,
    },
    configs = [
        "enable_dangling_raw_ptr_checks",
    ],
)

gn_args.config(
    name = "enable_rust_clippy",
    args = {
        "enable_rust_clippy": True,
    },
)

gn_args.config(
    name = "enable_vulkan",
    args = {
        "enable_vulkan": True,
    },
)

gn_args.config(
    name = "extended_tracing",
    args = {
        "extended_tracing_enabled": True,
    },
)

gn_args.config(
    name = "no_fatal_linker_warnings",
    args = {
        "fatal_linker_warnings": False,
    },
)

gn_args.config(
    name = "fail_on_android_expectations",
    args = {
        "fail_on_android_expectations": True,
    },
)

gn_args.config(
    name = "fail_on_san_warnings",
    args = {
        "fail_on_san_warnings": True,
    },
)

gn_args.config(
    name = "ffmpeg_branding_chrome",
    args = {
        "ffmpeg_branding": "Chrome",
    },
)

gn_args.config(
    name = "ffmpeg_branding_chromeos",
    args = {
        "ffmpeg_branding": "ChromeOS",
    },
)

gn_args.config(
    name = "fuchsia",
    args = {
        "target_os": "fuchsia",
    },
)

gn_args.config(
    name = "fuchsia_code_coverage",
    args = {
        "fuchsia_code_coverage": True,
    },
)

gn_args.config(
    name = "fuchsia_smart_display",
    args = {
        "enable_cast_receiver": True,
        "cast_streaming_enable_remoting": True,
    },
    configs = [
        "fuchsia",
    ],
)

gn_args.config(
    name = "full_symbols",
    args = {
        "symbol_level": 2,
    },
)

gn_args.config(
    name = "fuzzer",
    args = {
        "enable_ipc_fuzzer": True,
    },
)

gn_args.config(
    name = "gpu_fyi_tests",
    configs = [
        "gpu_tests",
    ],
)

gn_args.config(
    name = "gpu_tests",
    configs = [
        "chrome_with_codecs",
    ],
)

gn_args.config(
    name = "headless",
    args_file = "//build/args/headless.gn",
)

gn_args.config(
    name = "headless_shell",
    configs = [
        "headless",
        "no_codecs",
    ],
)

gn_args.config(
    name = "hwasan",
    args = {
        "is_hwasan": True,
    },
)

gn_args.config(
    name = "include_unwind_tables",
    args = {
        "exclude_unwind_tables": False,
    },
)

gn_args.config(
    name = "ios",
    args = {
        "target_os": "ios",
    },
)

gn_args.config(
    name = "ios_build_chrome_false",
    args = {
        "ios_build_chrome": False,
    },
)

gn_args.config(
    name = "ios_catalyst",
    args = {
        "target_environment": "catalyst",
        "use_lld": False,
    },
    configs = [
        "ios",
    ],
)

gn_args.config(
    name = "ios_developer",
    # Settings from ios/build/tools/setup-gn.py, which is used by 90% of iOS developer builds now.
    args = {
        "bundle_pool_depth": 64,
        "enable_dsyms": False,
        "enable_remoting": False,
        "enable_stripping": False,
        "is_chrome_branded": False,
        "is_official_build": False,
        "target_platform": "iphoneos",
        "use_official_google_api_keys": False,
    },
    configs = ["ios_simulator"],
)

gn_args.config(
    name = "ios_device",
    args = {"target_environment": "device"},
    configs = ["ios"],
)

# defaults to true under ios_sdk.gni
gn_args.config(
    name = "ios_disable_code_signing",
    args = {
        "ios_enable_code_signing": False,
    },
)

gn_args.config(
    name = "ios_google_cert",
    args = {
        "ios_code_signing_identity_description": "Apple Development",
    },
)

gn_args.config(
    name = "ios_simulator",
    args = {"target_environment": "simulator"},
    configs = ["ios"],
)

gn_args.config(
    name = "tvos_platform",
    args = {"target_platform": "tvos"},
)

gn_args.config(
    name = "is_skylab",
    args = {
        "is_skylab": True,
    },
)

gn_args.config(
    name = "jacuzzi",
    args_file = "//build/args/chromeos/jacuzzi.gni",
)

gn_args.config(
    name = "chromeos_on_linux",
    configs = [
        "chromeos",
    ],
)

gn_args.config(
    name = "no_clang_modules",
    args = {
        "use_clang_modules": False,
    },
)

gn_args.config(
    name = "libfuzzer",
    args = {
        "use_libfuzzer": True,
    },
)

gn_args.config(
    name = "linux",
    args = {
        "target_os": "linux",
    },
)

gn_args.config(
    name = "linux_native_wayland",
    configs = [
        "linux",
    ],
    args = {
        "ozone_auto_platforms": False,
        "ozone_platform_wayland": True,
        "ozone_platform": "wayland",
        "use_bundled_weston": False,
        "use_bundled_mutter": False,
    },
)

gn_args.config(
    name = "linux_wayland",
    configs = [
        "linux",
    ],
    args = {
        "ozone_auto_platforms": False,
        "ozone_platform_wayland": True,
        "ozone_platform": "wayland",
        "use_bundled_weston": True,
        "use_bundled_mutter": True,
    },
)

gn_args.config(
    name = "lld",
    args = {
        "use_lld": True,
    },
)

gn_args.config(
    name = "lsan",
    args = {
        "is_lsan": True,
    },
)

gn_args.config(
    name = "mac",
    args = {
        "target_os": "mac",
    },
)

gn_args.config(
    name = "mac_developer",
    # This configuration is commonly used, but there are other frequently used
    # configurations as well.
    args = {
        "is_debug": False,
    },
    configs = [
        "no_symbols",
        "static",
        "mac",
        "arm64",
    ],
)

gn_args.config(
    name = "mac_strip",
    args = {
        "enable_stripping": True,
    },
)

gn_args.config(
    name = "mbi_mode_per_render_process_host",
    args = {
        "mbi_mode": "per_render_process_host",
    },
)

gn_args.config(
    name = "minimal_symbols",
    args = {
        "symbol_level": 1,
    },
)

gn_args.config(
    name = "mojo_fuzzer",
    args = {
        "enable_mojom_fuzzer": True,
    },
)

gn_args.config(
    name = "msan",
    args = {
        "is_msan": True,
        "msan_track_origins": 2,
    },
)

gn_args.config(
    name = "msan_no_origins",
    args = {
        "is_msan": True,
        "msan_track_origins": 0,
    },
)

gn_args.config(
    name = "no_clang",
    args = {
        "is_clang": False,
    },
)

gn_args.config(
    name = "no_codecs",
    args = {
        "media_use_libvpx": False,
        "media_use_ffmpeg": False,
        "proprietary_codecs": False,
        "enable_ffmpeg_video_decoders": False,
    },
)

gn_args.config(
    name = "no_com_init_hooks",
    args = {
        "com_init_check_hook_disabled": True,
    },
)

gn_args.config(
    name = "no_devtools_bundled_chromium_deps",
    args = {
        "devtools_build_with_bundled_chromium_deps": False,
    },
)

gn_args.config(
    name = "no_dsyms",
    args = {
        "enable_dsyms": False,
    },
)

gn_args.config(
    name = "no_fuzztest_fuzz",
    args = {
        "enable_fuzztest_fuzz": False,
    },
)

gn_args.config(
    name = "no_lld",
    args = {
        "use_lld": False,
    },
)

gn_args.config(
    name = "no_mold",
    args = {
        "use_mold": False,
    },
)

gn_args.config(
    name = "no_remoteexec",
    args = {
        "use_remoteexec": False,
    },
)

gn_args.config(
    name = "no_remoting",
    args = {
        "enable_remoting": False,
    },
)

gn_args.config(
    name = "no_resource_allowlisting",
    args = {
        "enable_resource_allowlist_generation": False,
    },
)

gn_args.config(
    name = "no_safe_browsing",
    args = {
        "safe_browsing_mode": 0,
    },
)

gn_args.config(
    name = "no_siso",
    args = {
        "use_siso": False,
    },
)

gn_args.config(
    name = "no_symbols",
    args = {
        "symbol_level": 0,
    },
)

# Used by binary-size bots so V8 tryjobs (which sync src/v8 to HEAD without
# builtins PGO profiles) can run without clobber builds or separate bots.
# Builtins PGO only reorders blocks/builtins in mksnapshot and does not
# meaningfully affect binary size deltas.
gn_args.config(
    name = "no_v8_builtins_optimization",
    args = {
        "v8_enable_builtins_optimization": False,
    },
)

gn_args.config(
    name = "octopus",
    args_file = "//build/args/chromeos/octopus.gni",
)

gn_args.config(
    name = "official_optimize",
    args = {
        "is_official_build": True,
    },
)

gn_args.config(
    name = "optimize_for_fuzzing",
    args = {
        "optimize_for_fuzzing": True,
    },
)

gn_args.config(
    name = "optimize_webui_off",
    args = {
        "optimize_webui": False,
    },
)

gn_args.config(
    name = "ozone_headless",
    args = {
        "ozone_platform_headless": True,
    },
)

gn_args.config(
    name = "ozone_linux",
    args = {
        "use_ozone": True,
        "ozone_platform": "headless",
        "use_bundled_weston": True,
    },
)

# TODO(anglebug.com/4977): Make angle understand what platform it should
# use. Otherwise, the ozone_platform_x11 && use_ozone config breaks Linux Ozone FYI (Intel) bot
# that exercises angle + ozone (though, it is ozone/drm in reality. We don't support
# angle on Linux Ozone/X11/Wayland yet).
gn_args.config(
    name = "ozone_linux_non_x11",
    args = {
        "ozone_platform_x11": False,
    },
)

# Used to pass the list of files to instrument for coverage to the compile
# wrapper. See:
# https://cs.chromium.org/chromium/build/scripts/slave/recipe_modules/code_coverage/api.py
# and
# https://cs.chromium.org/chromium/src/docs/clang_code_coverage_wrapper.md
# For Java, see:
# https://cs.chromium.org/chromium/src/build/android/gyp/jacoco_instr.py
gn_args.config(
    name = "partial_code_coverage_instrumentation",
    args = {
        "coverage_instrumentation_input_file": "//.code-coverage/files_to_instrument.txt",
    },
)

gn_args.config(
    name = "pdf_xfa",
    args = {
        "pdf_enable_xfa": True,
    },
)

gn_args.config(
    name = "perfetto_zlib",
    args = {
        "enable_perfetto_zlib": True,
    },
)

gn_args.config(
    name = "pgo_phase_1",
    args = {
        "chrome_pgo_phase": 1,
    },
)

gn_args.config(
    name = "remoteexec",
    args = {
        "use_remoteexec": True,
    },
)

gn_args.config(
    name = "release",
    args = {
        "is_debug": False,
        "dcheck_always_on": False,
    },
)

gn_args.config(
    name = "release_builder",
    configs = [
        "release",
        "static",
    ],
)

gn_args.config(
    name = "release_builder_with_dchecks",
    configs = [
        "release_builder",
        # Must come after "release_builder", which turns DCHECKs off.
        "dcheck_always_on",
    ],
)

gn_args.config(
    name = "release_builder_blink",
    configs = [
        "release_builder",
        "chrome_with_codecs",
    ],
)

gn_args.config(
    name = "release_try_builder",
    args = {
        "enable_expensive_dchecks": False,
    },
    configs = [
        "release_builder",
        "try_builder",
        "no_symbols",
    ],
)

gn_args.config(
    name = "release_with_dchecks",
    args = {
        "is_debug": False,
        "dcheck_always_on": True,
    },
)

gn_args.config(
    name = "resource_allowlisting",
    args = {
        "enable_resource_allowlist_generation": True,
    },
)

gn_args.config(
    name = "riscv64",
    args = {
        "target_cpu": "riscv64",
    },
)

gn_args.config(
    name = "sanitizer_coverage_skip_stdlib_and_absl",
    args = {
        "sanitizer_coverage_skip_stdlib_and_absl": True,
    },
)

gn_args.config(
    name = "shared",
    args = {
        "is_component_build": True,
    },
)

gn_args.config(
    name = "save_lld_reproducers",
    args = {
        "save_reproducers_on_lld_crash": True,
    },
)

gn_args.config(
    name = "skip_generate_fuzzer_owners",
    args = {
        "generate_fuzzer_owners": False,
    },
)

gn_args.config(
    name = "stable_channel",
    args = {
        "android_channel": "stable",
    },
)

gn_args.config(
    name = "static",
    args = {
        "is_component_build": False,
    },
)

gn_args.config(
    name = "static_angle",
    args = {
        "use_static_angle": True,
    },
)

gn_args.config(
    name = "siso",
    args = {
        "use_siso": True,
    },
)

gn_args.config(
    name = "strip_debug_info",
    args = {
        "strip_debug_info": True,
    },
)

gn_args.config(
    name = "system_headers_in_deps",
    args = {
        "system_headers_in_deps": True,
    },
)

gn_args.config(
    name = "full_mte",
    args = {
        "use_full_mte": True,
    },
)

gn_args.config(
    name = "thin_lto",
    args = {
        "use_thin_lto": True,
    },
)

gn_args.config(
    name = "tint_mesa_fuzz",
    args = {
        "tint_build_mesa": True,
        "tint_build_fuzzer_vulkan_support": True,
    },
)

gn_args.config(
    name = "translate_kit_mock_library",
    args = {
        "translate_kit_android_use_mock_library": True,
    },
)

gn_args.config(
    name = "try_builder",
    configs = [
        "dcheck_always_on",
        "minimal_symbols",
    ],
)

gn_args.config(
    name = "tsan",
    args = {
        "is_tsan": True,
    },
)

gn_args.config(
    name = "ubsan",
    args = {
        "is_ubsan": True,
    },
)

gn_args.config(
    name = "ubsan_no_recover",
    args = {
        "is_ubsan_no_recover": True,
    },
    configs = [
        "ubsan",
    ],
)

gn_args.config(
    name = "ubsan_security_non_vptr",
    args = {
        "is_ubsan_security": True,
        "is_ubsan_vptr": False,
    },
)

gn_args.config(
    name = "ubsan_vptr",
    args = {
        "is_ubsan_vptr": True,
    },
)

# TODO(krasin): Remove when https://llvm.org/bugs/show_bug.cgi?id=25569
# is fixed and just use ubsan_vptr instead.
gn_args.config(
    name = "ubsan_vptr_no_recover_hack",
    args = {
        "is_ubsan_no_recover": True,
    },
    configs = [
        "ubsan_vptr",
    ],
)

gn_args.config(
    name = "updater",
    args = {
        "enable_updater": True,
    },
)

gn_args.config(
    name = "use_blink",
    args = {
        "use_blink": True,
    },
)

gn_args.config(
    name = "use_clang_coverage",
    args = {
        "use_clang_coverage": True,
    },
)

gn_args.config(
    name = "use_cups",
    args = {
        "use_cups": True,
    },
)

gn_args.config(
    name = "use_fake_dbus_clients",
    args = {
        "use_real_dbus_clients": False,
    },
)

gn_args.config(
    name = "use_java_coverage",
    args = {
        "use_jacoco_coverage": True,
    },
)

gn_args.config(
    name = "use_javascript_coverage",
    args = {
        "use_javascript_coverage": True,
    },
)

gn_args.config(
    name = "v4l2_codec",
    # The build system dislikes enabling both V4L2 and VA-API.
    # Be explicit about which one we want to avoid platform defaults.
    args = {
        "use_v4l2_codec": True,
        "use_vaapi": False,
    },
)

gn_args.config(
    name = "v8_backtrace",
    args = {
        "v8_enable_backtrace": True,
    },
)

gn_args.config(
    name = "v8_debug",
    args = {
        "v8_enable_debug_code": True,
    },
)

gn_args.config(
    name = "v8_heap",
    args = {
        "v8_enable_verify_heap": True,
    },
)

gn_args.config(
    name = "v8_hybrid",
    args = {
        "v8_target_cpu": "arm",
    },
    configs = [
        "x86",
    ],
)

gn_args.config(
    name = "v8_sandbox_testing",
    args = {
        "v8_enable_memory_corruption_api": True,
    },
)

gn_args.config(
    name = "v8_simulate_arm",
    args = {
        "v8_target_cpu": "arm",
    },
    configs = [
        "x86",
    ],
)

gn_args.config(
    name = "v8_simulate_arm64",
    args = {
        "v8_target_cpu": "arm64",
    },
    configs = [
        "x64",
    ],
)

gn_args.config(
    name = "v8_static",
    args = {
        "v8_static_library": True,
    },
)

gn_args.config(
    name = "volteer",
    args_file = "//build/args/chromeos/volteer.gni",
)

gn_args.config(
    name = "webview_google",
    args = {
        "system_webview_package_name": "com.google.android.webview",
    },
)

# Mainly used by builders that use android emulator.
# See https://bit.ly/3B1cyyt for more details.
gn_args.config(
    name = "webview_shell",
    args = {
        "system_webview_shell_package_name": "org.chromium.my_webview_shell",
    },
)

# For Android >=Q, only userdebug/eng
gn_args.config(
    name = "webview_debug_package_name",
    args = {
        "system_webview_package_name": "com.google.android.webview.debug",
    },
)

gn_args.config(
    name = "windows_developer",
    # Currently, 70% of Windows developers use this configuration.
    # See: https://chromium.googlesource.com/chromium/src/+/HEAD/docs/windows_build_instructions.md#faster-builds
    args = {
        "is_component_build": False,
        "is_debug": False,
        "v8_symbol_level": 0,
        "blink_symbol_level": 0,
    },
    configs = [
        "chrome_with_codecs",
        "full_symbols",
        "win",
        "x64",
    ],
)

gn_args.config(
    name = "win",
    args = {
        "target_os": "win",
    },
)

gn_args.config(
    name = "win_cross",
    args = {
        "target_os": "win",
    },
)

gn_args.config(
    name = "x64",
    args = {
        "target_cpu": "x64",
    },
)

gn_args.config(
    name = "x86",
    args = {
        "target_cpu": "x86",
    },
)

gn_args.config(
    name = "xctest",
    args = {"enable_run_ios_unittests_with_xctest": True},
    configs = ["ios"],
)

gn_args.config(
    name = "ios_chrome_enable_profile_altering_tests",
    args = {
        "ios_chrome_enable_profile_altering_tests": True,
    },
)

gn_args.config(
    name = "enable_swift_cxx_interop",
    args = {"enable_swift_cxx_interop": True},
)

gn_args.config(
    name = "separate_renderer",
    args = {
        "enable_separate_renderer_binary": True,
    },
)
