# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

load("@chromium-luci//builders.star", "cpu", "os")
load("@chromium-luci//consoles.star", "consoles")
load("@chromium-luci//gn_args.star", "gn_args")
load("@chromium-luci//try.star", "try_")
load("//lib/siso.star", "siso")

luci.bucket(
    name = "codesearch",
    bindings = [
        luci.binding(
            roles = "role/buildbucket.reader",
            groups = "all",
        ),
        luci.binding(
            roles = "role/buildbucket.triggerer",
            groups = "project-chromium-tryjob-access",
        ),
    ],
)

try_.defaults.set(
    bucket = "codesearch",
    executable = "recipe:chromium_codesearch",
    builder_group = "tryserver.chromium.codesearch",
    pool = "luci.chromium.try",
    builderless = True,
    cores = 8,
    os = os.LINUX_DEFAULT,
    cpu = cpu.X86_64,
    build_numbers = True,
    contact_team_email = "chops-source-team@google.com",
    cq_group = "cq",
    execution_timeout = 9 * time.hour,
    expiration_timeout = 2 * time.hour,
    service_account = "chromium-try-builder@chops-service-accounts.iam.gserviceaccount.com",
    siso_project = siso.project.DEFAULT_UNTRUSTED,
    siso_remote_jobs = siso.remote_jobs.LOW_JOBS_FOR_CQ,
)

consoles.list_view(
    name = "tryserver.chromium.codesearch",
)

try_.builder(
    name = "gen-android-try",
    description_html = "Trybuilder for generating Code Search Kythe index packs and generated files for Android.",
    gn_args = gn_args.config(
        configs = [
            "codesearch_builder",
            "clang",
            "debug_builder",
            "minimal_symbols",
            "remoteexec",
            "android_builder_without_codecs",
            "android_with_static_analysis",
            "static",
            "arm",
        ],
    ),
    ssd = True,
    properties = {
        "recipe_properties": {
            "build_config": "android",
            "platform": "android",
        },
    },
)

try_.builder(
    name = "gen-chromiumos-try",
    description_html = "Trybuilder for generating Code Search Kythe index packs and generated files for ChromiumOS.",
    gn_args = gn_args.config(
        configs = [
            "codesearch_builder",
            "clang",
            "debug_builder",
            "minimal_symbols",
            "remoteexec",
            "chromeos",
            "use_cups",
            "x64",
        ],
    ),
    ssd = True,
    properties = {
        "recipe_properties": {
            "build_config": "chromeos",
            "platform": "chromeos",
        },
    },
)

try_.builder(
    name = "gen-fuchsia-try",
    description_html = "Trybuilder for generating Code Search Kythe index packs and generated files for Fuchsia.",
    gn_args = gn_args.config(
        configs = [
            "codesearch_builder",
            "release_builder",
            "remoteexec",
            "fuchsia",
            "cast_receiver",
            "x64",
        ],
    ),
    ssd = True,
    properties = {
        "recipe_properties": {
            "build_config": "fuchsia",
            "platform": "fuchsia",
        },
    },
)

try_.builder(
    name = "gen-ios-try",
    description_html = "Trybuilder for generating Code Search Kythe index packs and generated files for iOS.",
    gn_args = gn_args.config(
        configs = [
            "codesearch_builder",
            "remoteexec",
            "clang",
            "debug",
            "minimal_symbols",
            "ios",
            "ios_disable_code_signing",
            "arm64",
        ],
    ),
    cores = None,
    os = os.MAC_DEFAULT,
    cpu = cpu.ARM64,
    properties = {
        "recipe_properties": {
            "build_config": "ios",
            "platform": "ios",
        },
        "xcode_build_version": "17a400",
    },
)

try_.builder(
    name = "gen-linux-try",
    description_html = "Trybuilder for generating Code Search Kythe index packs and generated files for Linux.",
    gn_args = gn_args.config(
        configs = [
            "codesearch_builder",
            "clang",
            "debug_builder",
            "minimal_symbols",
            "remoteexec",
            "linux",
            "x64",
        ],
    ),
    ssd = True,
)

try_.builder(
    name = "gen-mac-try",
    description_html = "Trybuilder for generating Code Search Kythe index packs and generated files for Mac.",
    gn_args = gn_args.config(
        configs = [
            "codesearch_builder",
            "clang",
            "debug_builder",
            "minimal_symbols",
            "remoteexec",
            "mac",
            "arm64",
        ],
    ),
    cores = None,
    os = os.MAC_DEFAULT,
    cpu = cpu.ARM64,
    properties = {
        "recipe_properties": {
            "build_config": "mac",
            "platform": "mac",
        },
    },
)

try_.builder(
    name = "gen-webview-try",
    description_html = "Trybuilder for generating Code Search Kythe index packs and generated files for Android WebView.",
    gn_args = gn_args.config(
        configs = [
            "codesearch_builder",
            "clang",
            "debug_builder",
            "remoteexec",
            "android_builder_without_codecs",
            "android_with_static_analysis",
            "static",
            "arm",
        ],
    ),
    ssd = True,
    properties = {
        "recipe_properties": {
            "build_config": "webview",
            "platform": "webview",
        },
    },
)

try_.builder(
    name = "gen-win-try",
    description_html = "Trybuilder for generating Code Search Kythe index packs and generated files for Windows.",
    gn_args = gn_args.config(
        configs = [
            "codesearch_builder",
            "clang",
            "debug_builder",
            "minimal_symbols",
            "remoteexec",
            "win",
            "x64",
        ],
    ),
    os = os.WINDOWS_10,
    properties = {
        "recipe_properties": {
            "platform": "win",
        },
    },
)
