# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Definitions of builders in the chromium.infra builder group."""

load("@chromium-luci//branches.star", "branches")
load("@chromium-luci//builder_health_indicators.star", "health_spec")
load("@chromium-luci//builders.star", "cpu", "os")
load("@chromium-luci//ci.star", "ci")
load("@chromium-luci//consoles.star", "consoles")
load("//lib/ci_constants.star", "ci_constants")
load("//lib/gardener_rotations.star", "gardener_rotations")

ci.defaults.set(
    builder_group = "chromium.infra",
    pool = ci_constants.DEFAULT_POOL,
    cores = 8,
    os = os.LINUX_DEFAULT,
    execution_timeout = ci_constants.DEFAULT_EXECUTION_TIMEOUT,
    health_spec = health_spec.default(),
    service_account = ci_constants.DEFAULT_SERVICE_ACCOUNT,
    shadow_service_account = ci_constants.DEFAULT_SHADOW_SERVICE_ACCOUNT,
)

consoles.console_view(
    name = "chromium.infra",
)

# Builders monitored by go/clank-autoroll
consoles.list_view(
    name = "android.autoroll",
    title = "Android Autoroll Gardening",
)
[branches.list_view_entry(
    list_view = "android.autoroll",
    builder = "chromium:ci/{}".format(name),
) for name in (
    "android-androidx-packager",
    "android-sdk-packager",
    "3pp-linux-amd64-packager",
)]

def packager_builder(**kwargs):
    return ci.builder(
        service_account = "chromium-cipd-builder@chops-service-accounts.iam.gserviceaccount.com",
        shadow_service_account = "chromium-cipd-try-builder@chops-service-accounts.iam.gserviceaccount.com",
        **kwargs
    )

packager_builder(
    name = "3pp-linux-amd64-packager",
    description_html = "Chromium 3PP packager on Linux AMD64 platform.",
    executable = "recipe:chromium_3pp",
    # Every 6 hours starting at 5am UTC.
    schedule = "0 5/6 * * * *",
    triggered_by = [],
    pool = "luci.chromium.provenance.ci",
    builderless = False,
    console_view_entry = consoles.console_view_entry(
        category = "packager|3pp|linux",
        short_name = "amd64",
    ),
    execution_timeout = 7 * time.hour,
    notifies = ["chromium-infra"],
    properties = {
        "$build/chromium_3pp": {
            "platform": "linux-amd64",
            "gclient_config": "chromium",
            "gclient_apply_config": ["android"],
        },
    },
)

packager_builder(
    name = "3pp-linux-arm64-packager",
    description_html = "Chromium 3PP packager for the Linux ARM64 platform.",
    executable = "recipe:chromium_3pp",
    # Every 6 hours starting at 5am UTC.
    schedule = "0 5/6 * * * *",
    triggered_by = [],
    pool = "luci.chromium.provenance.ci",
    # Only the snap runtime is built for linux-arm64. It only needs Python (no
    # toolchain or docker), so it is built on builderless Linux AMD64 bots.
    # snapshot.ubuntu.com has no IPv6 address, so this needs IPv4 bots.
    builderless = True,
    ssd = True,
    console_view_entry = consoles.console_view_entry(
        category = "packager|3pp|linux",
        short_name = "arm64",
    ),
    contact_team_email = "chrome-linux-engprod@google.com",
    execution_timeout = 7 * time.hour,
    notifies = ["chromium-infra"],
    properties = {
        "$build/chromium_3pp": {
            "platform": "linux-arm64",
            "gclient_config": "chromium",
            "package_paths_to_build": [
                "chrome/installer/linux/snap/runtime",
            ],
        },
    },
)

packager_builder(
    name = "3pp-mac-amd64-packager",
    description_html = "Chromium 3PP packager on Mac AMD64 platform.",
    executable = "recipe:chromium_3pp",
    # Every 6 hours starting at 5am UTC.
    schedule = "0 5/6 * * * *",
    triggered_by = [],
    builderless = True,
    cores = None,
    # TODO(crbug.com/543006750): Revert to MAC_DEFAULT after arm migration.
    os = os.MAC_15,
    console_view_entry = consoles.console_view_entry(
        category = "packager|3pp|mac",
        short_name = "amd64",
    ),
    notifies = ["chromium-infra"],
    properties = {
        "$build/chromium_3pp": {
            "platform": "mac-amd64",
            "gclient_config": "chromium",
        },
    },
)

packager_builder(
    name = "3pp-mac-arm64-packager",
    description_html = "chromium 3pp packager on Mac ARM64 platform.",
    executable = "recipe:chromium_3pp",
    # Every 6 hours starting at 5am UTC.
    schedule = "0 5/6 * * * *",
    triggered_by = [],
    builderless = True,
    cores = None,
    os = os.MAC_DEFAULT,
    cpu = cpu.ARM64,
    console_view_entry = consoles.console_view_entry(
        category = "packager|3pp|mac",
        short_name = "arm64",
    ),
    contact_team_email = "clank-engprod@google.com",
    notifies = ["chromium-infra"],
    properties = {
        "$build/chromium_3pp": {
            "platform": "mac-arm64",
            "gclient_config": "chromium",
        },
    },
)

packager_builder(
    name = "3pp-windows-amd64-packager",
    description_html = "3PP Packager for Windows",
    executable = "recipe:chromium_3pp",
    # Every 6 hours starting at 5am UTC.
    schedule = "0 5/6 * * * *",
    triggered_by = [],
    builderless = True,
    cores = None,
    os = os.WINDOWS_DEFAULT,
    ssd = None,
    console_view_entry = consoles.console_view_entry(
        category = "packager|3pp|win",
        short_name = "amd64",
    ),
    contact_team_email = "chrome-browser-infra-team@google.com",
    notifies = ["chromium-infra"],
    properties = {
        "$build/chromium_3pp": {
            "platform": "windows-amd64",
            "gclient_config": "chromium",
        },
    },
)

packager_builder(
    name = "android-androidx-packager",
    description_html = "Packages AndroidX dependencies for Chromium Android builds.",
    executable = "recipe:android/androidx_packager",
    schedule = "0 7,14,22 * * * *",
    triggered_by = [],
    pool = "luci.chromium.provenance.ci",
    ssd = True,
    gardener_rotations = gardener_rotations.ANDROID,
    console_view_entry = consoles.console_view_entry(
        category = "packager|android",
        short_name = "androidx",
    ),
    contact_team_email = "clank-build@google.com",
    notifies = ["chromium-androidx-packager"],
)

packager_builder(
    name = "android-avd-packager",
    description_html = "Packages Android Virtual Device (AVD) system images for Chromium Android emulators.",
    executable = "recipe:android/avd_packager",
    # Triggered manually through the scheduler UI
    # https://luci-scheduler.appspot.com/jobs/chromium/android-avd-packager
    schedule = "triggered",
    triggered_by = [],
    ssd = None,
    console_view_entry = consoles.console_view_entry(
        category = "packager|android",
        short_name = "avd",
    ),
    # Allow build triggers to override this prop. Overriding any other prop
    # will lead to a buildbucket rejection.
    allowed_property_overrides = ["$build/avd_packager"],
    properties = {
        "$build/avd_packager": {
            "avd_configs": [
                # google_apis system images
                "tools/android/avd/proto_creation/android_28_google_apis_x86.textpb",
                "tools/android/avd/proto_creation/android_29_google_apis_x86.textpb",
                "tools/android/avd/proto_creation/android_30_google_apis_x86.textpb",
                "tools/android/avd/proto_creation/android_31_google_apis_x64.textpb",
                "tools/android/avd/proto_creation/android_32_google_apis_x64_foldable.textpb",
                "tools/android/avd/proto_creation/android_33_google_apis_x64.textpb",
                "tools/android/avd/proto_creation/android_34_google_apis_x64.textpb",
                "tools/android/avd/proto_creation/android_35_google_apis_x64.textpb",
                "tools/android/avd/proto_creation/android_36_google_apis_x64.textpb",

                # google_apis_tablet system images
                "tools/android/avd/proto_creation/android_35_google_apis_tablet_x64.textpb",

                # TODO(hypan): Using more specific names for the configs below.
                "tools/android/avd/proto_creation/generic_android26.textpb",
                "tools/android/avd/proto_creation/generic_android27.textpb",
            ],
            "gclient_config": "chromium",
            "gclient_apply_config": ["android"],
        },
    },
)

def _android_sdk_system_image(sdk_version, image_type, arch, *, sdk_channel = None):
    pkg = {
        "sdk_package_name": "system-images/{}/{}/{}".format(
            sdk_version,
            image_type,
            arch,
        ),
        "cipd_yaml": "third_party/android_sdk/cipd/system_images/{}/{}/{}.yaml".format(
            sdk_version,
            image_type,
            arch,
        ),
    }
    if sdk_channel:
        pkg["sdk_channel"] = sdk_channel
    return pkg

packager_builder(
    name = "android-sdk-packager",
    description_html = "Packages Android SDK tools and platforms for Chromium Android builds.",
    executable = "recipe:android/sdk_packager",
    schedule = "0 7 * * *",
    triggered_by = [],
    ssd = None,
    console_view_entry = consoles.console_view_entry(
        category = "packager|android",
        short_name = "sdk",
    ),
    properties = {
        "packages": [
            {
                "sdk_package_name": "build-tools/37.0.0",
                "cipd_yaml": "third_party/android_sdk/cipd/build-tools/37.0.0/linux.yaml",
            },
            {
                "sdk_package_name": "build-tools/37.0.0",
                "cipd_yaml": "third_party/android_sdk/cipd/build-tools/37.0.0/mac.yaml",
                "target_os": "mac",
            },
            {
                "sdk_package_name": "cmdline-tools/latest",
                "cipd_yaml": "third_party/android_sdk/cipd/cmdline-tools/linux.yaml",
            },
            {
                "sdk_package_name": "cmdline-tools/latest",
                "cipd_yaml": "third_party/android_sdk/cipd/cmdline-tools/mac.yaml",
                "target_os": "mac",
            },
            {
                "sdk_package_name": "emulator",
                "cipd_yaml": "third_party/android_sdk/cipd/emulator/linux-amd64.yaml",
            },
            {
                "sdk_package_name": "emulator",
                "cipd_yaml": "third_party/android_sdk/cipd/emulator/linux-amd64.yaml",
                "sdk_channel": "BETA",
            },
            {
                "sdk_package_name": "emulator",
                "cipd_yaml": "third_party/android_sdk/cipd/emulator/linux-amd64.yaml",
                "sdk_channel": "CANARY",
            },
            {
                "sdk_package_name": "emulator",
                "cipd_yaml": "third_party/android_sdk/cipd/emulator/mac-arm64.yaml",
                "target_os": "mac",
                "target_arch": "arm64",
            },
            {
                "sdk_package_name": "platforms/android-37.2",
                "cipd_yaml": "third_party/android_sdk/cipd/platforms/android-37.2.yaml",
            },
            {
                "sdk_package_name": "platform-tools",
                "cipd_yaml": "third_party/android_sdk/cipd/platform-tools/linux.yaml",
            },
            {
                "sdk_package_name": "platform-tools",
                "cipd_yaml": "third_party/android_sdk/cipd/platform-tools/mac.yaml",
                "target_os": "mac",
            },
            _android_sdk_system_image("android-29", "google_apis", "x86"),
            _android_sdk_system_image("android-30", "google_apis", "x86"),
            # Use x86_64 since sdkmanager doesn't ship x86 for android-31 and above.
            _android_sdk_system_image("android-31", "google_apis", "x86_64"),
            _android_sdk_system_image("android-32", "google_apis", "x86_64"),
            _android_sdk_system_image("android-33", "google_apis", "x86_64"),
            _android_sdk_system_image("android-34", "google_apis", "x86_64"),
            _android_sdk_system_image("android-34-ext9", "android-automotive", "x86_64"),
            _android_sdk_system_image("android-35", "google_apis", "x86_64"),
            _android_sdk_system_image("android-35", "google_apis_tablet", "x86_64"),
            _android_sdk_system_image("android-36", "google_apis", "arm64-v8a"),
            _android_sdk_system_image("android-36", "google_apis", "x86_64"),
            _android_sdk_system_image("android-37.1", "android-desktop", "arm64-v8a", sdk_channel = "BETA"),
            _android_sdk_system_image("android-37.1", "android-desktop", "x86_64", sdk_channel = "BETA"),
            _android_sdk_system_image("android-37.2", "google_apis_ps16k", "arm64-v8a"),
            _android_sdk_system_image("android-37.2", "google_apis_ps16k", "x86_64"),
            _android_sdk_system_image("android-canary-20261104", "google_apis_ps16k", "arm64-v8a", sdk_channel = "CANARY"),
            _android_sdk_system_image("android-canary-20261104", "google_apis_ps16k", "x86_64", sdk_channel = "CANARY"),
        ],
    },
)

ci.builder(
    name = "android-device-flasher",
    description_html = "Flashes Android device system images in Swarming test pools.",
    executable = "recipe:android/device_flasher",
    schedule = "0 9 * * 1,3",  # at 9am UTC every Monday and Wednesday.
    triggered_by = [],
    ssd = None,
    console_view_entry = consoles.console_view_entry(
        short_name = "flash",
    ),
    notifies = ["chromium-android-device-flasher"],
    properties = {
        "flash_criteria": [
            # Used by ci/android-14-arm64-rel
            # This is mirrored by the CQ builder android-arm64-rel
            {
                "pool": "chromium.tests",
                "device_type": "panther",
                "device_os": "AP2A.240705.004",
                "max_uid_threshold": 18000,
                "min_disk_free_threshold": 10,
            },
            # Used by ci/Android Release (Pixel 2)
            # This is mirrored by the CQ builder android-arm64-rel
            {
                "pool": "chromium.tests",
                "device_type": "walleye",
                "device_os": "QQ1A.191205.008",
                "max_uid_threshold": 18000,
                "min_disk_free_threshold": 10,
            },
            # Used by GPU team
            {
                "pool": "chromium.tests.gpu",
                "device_type": "oriole",
                "device_os": "TP1A.220624.021",
                "max_uid_threshold": 18000,
                "min_disk_free_threshold": 10,
            },
        ],
    },
)

packager_builder(
    name = "rts-model-packager",
    description_html = "Builds and packages the Regression Test Selection (RTS) model daily.",
    executable = "recipe:chromium_rts/create_model",
    schedule = "0 6 * * *",  # at 10PM or 11PM PT (depending on DST), once a day.
    triggered_by = [],
    builderless = False,
    cores = None,
    console_view_entry = consoles.console_view_entry(
        category = "packager|rts",
        short_name = "create-model",
    ),
    contact_team_email = "chrome-test-infra-mx@google.com",
    # TODO(crbug.com/586929050): Tighten back down once create-model is faster.
    execution_timeout = 12 * time.hour,
    notifies = [
        luci.notifier(
            name = "rts-model-packager-notifier",
            notify_emails = ["chrome-test-infra-mx+alerts@google.com"],
            on_occurrence = ["FAILURE", "INFRA_FAILURE"],
        ),
    ],
)

ci.builder(
    name = "rts-suite-analysis",
    description_html = "Analyzes test suite execution data for Regression Test Selection (RTS).",
    executable = "recipe:chromium_rts/rts_analyze",
    schedule = "0 9 * * *",  # at 1AM or 2AM PT (depending on DST), once a day.
    triggered_by = [],
    builderless = False,
    cores = None,
    console_view_entry = consoles.console_view_entry(
        category = "analysis|rts",
        short_name = "suite-analysis",
    ),
    execution_timeout = 10 * time.hour,
    service_account = "chromium-cipd-builder@chops-service-accounts.iam.gserviceaccount.com",
)

luci.bucket(
    name = "ssci",
    bindings = [
        luci.binding(
            roles = [
                "role/buildbucket.reader",
                "role/scheduler.reader",
            ],
            groups = "all",
        ),
        luci.binding(
            roles = "role/scheduler.owner",
            groups = ["mdb/chrome-troopers", "mdb/chops-security-oncallers"],
        ),
    ],
)

def crowbar_ci_builder(*, crowbar_role, **kwargs):
    return ci.builder(
        bucket = "ssci",
        executable = "recipe:chromium/crowbar",
        # TODO(b/464370790): Enable poller / routine schedules after verifying
        # end-to-end functionality.
        schedule = "triggered",
        triggered_by = [],
        pool = "luci.chromium.provenance.ci",
        builderless = False,
        cores = None,
        os = os.LINUX_ANY,
        caches = [
            swarming.cache(
                name = "crowbar",
                path = "crowbar",
            ),
        ],
        console_view_entry = consoles.console_view_entry(
            category = "packager|crowbar",
        ),
        contact_team_email = "chops-security-core@google.com",
        properties = {
            "crowbar_role": crowbar_role,
        },
        service_account = "chromium-roller@chops-crowbar.iam.gserviceaccount.com",
        shadow_pool = None,
        shadow_service_account = None,
        **kwargs
    )

crowbar_ci_builder(
    name = "crowbar-builder-linux-amd64",
    description_html = "Builds Crowbar packages and reconciles checked-in third-party code on chromium/src.",
    crowbar_role = "ROLE_CI_BUILDER",
)

crowbar_ci_builder(
    name = "crowbar-resolver-linux-amd64",
    description_html = "Resolves latest upstream releases of Crowbar packages on chromium/src.",
    crowbar_role = "ROLE_CI_RESOLVER",
)

crowbar_ci_builder(
    name = "crowbar-promoter-linux-amd64",
    description_html = "Promotes mature upstreams of Crowbar packages on chromium/src.",
    crowbar_role = "ROLE_CI_PROMOTER",
)
