#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for check_cronet_dependencies.py and GN graph dep helpers."""

import json
import os
import sys
import unittest
from unittest import mock

REPOSITORY_ROOT = os.path.abspath(
    os.path.join(os.path.dirname(__file__), os.pardir, os.pardir, os.pardir)
)

sys.path.insert(0, REPOSITORY_ROOT)
import components.cronet.tools.check_cronet_dependencies as check_deps  # noqa: E402
import components.cronet.tools.utils as cronet_utils  # noqa: E402


class CheckCronetDependenciesTest(unittest.TestCase):
    def test_collect_transitive_deps_skips_build_tool_edges(self):
        deps_by_target = {
            "//components/cronet/android:cronet": {
                "deps": [
                    "//base:base",
                    "//net/base/registry_controlled_domains:gen_gperf",
                    "//third_party/rust/serde/v1:lib",
                    "//chrome/updater:extract_syms",
                ],
            },
            "//base:base": {"deps": []},
            "//net/base/registry_controlled_domains:gen_gperf": {
                "deps": [
                    "//net/tools/tld_cleanup:tld_cleanup("
                    "//build/toolchain/linux:clang_x64)",
                    "//third_party/icu:copy_icudata("
                    "//build/toolchain/linux:clang_x64)",
                ],
            },
            (
                "//net/tools/tld_cleanup:tld_cleanup("
                "//build/toolchain/linux:clang_x64)"
            ): {
                "deps": [
                    "//third_party/icu:icuuc("
                    "//build/toolchain/linux:clang_x64)",
                    "//third_party/ced:ced(//build/toolchain/linux:clang_x64)",
                ],
            },
            "//third_party/rust/serde/v1:lib": {
                "deps": [
                    "//third_party/rust/syn/v2:lib("
                    "//build/toolchain/linux:"
                    "clang_x64_for_rust_host_build_tools)",
                ],
            },
            "//chrome/updater:extract_syms": {
                "deps": [
                    "//third_party/breakpad:dump_syms("
                    "//build/toolchain/linux:"
                    "clang_x64_host_with_system_allocator)",
                ],
            },
        }
        metadata_by_target = {
            "//net/base/registry_controlled_domains:gen_gperf": {
                "metadata": {
                    "build_tool_deps": [
                        "//net/tools/tld_cleanup:tld_cleanup("
                        "//build/toolchain/linux:clang_x64)",
                        "//third_party/icu:copy_icudata("
                        "//build/toolchain/linux:clang_x64)",
                    ],
                },
            },
        }
        reachable = cronet_utils.collect_transitive_deps(
            ["//components/cronet/android:cronet"],
            deps_by_target,
            metadata_by_target,
            include_build_tool_deps=False,
        )
        self.assertEqual(
            check_deps.normalize_and_dedup_deps(reachable),
            [
                "//base",
                "//chrome/updater",
                "//net/base/registry_controlled_domains",
                "//third_party/rust/serde",
            ],
        )

    def test_detects_target_icu_even_when_build_tool_uses_icu(self):
        deps_by_target = {
            "//components/cronet/android:cronet": {
                "deps": [
                    "//base:base",
                    "//net:gen_gperf",
                    "//third_party/icu:icuuc",
                ],
            },
            "//base:base": {"deps": []},
            "//net:gen_gperf": {
                "deps": ["//net/tools/tld_cleanup:tld_cleanup"],
            },
            "//net/tools/tld_cleanup:tld_cleanup": {
                "deps": ["//third_party/icu:icuuc"],
            },
            "//third_party/icu:icuuc": {"deps": []},
        }
        metadata_by_target = {
            "//net:gen_gperf": {
                "metadata": {
                    "build_tool_deps": [
                        "//net/tools/tld_cleanup:tld_cleanup("
                        "//build/toolchain/linux:clang_x64)",
                    ],
                },
            },
        }
        reachable = cronet_utils.collect_transitive_deps(
            ["//components/cronet/android:cronet"],
            deps_by_target,
            metadata_by_target,
            include_build_tool_deps=False,
        )
        self.assertEqual(
            check_deps.normalize_and_dedup_deps(reachable),
            [
                "//base",
                "//net",
                "//third_party/icu",
            ],
        )

    def test_cross_build_host_tool_tag_retains_same_target_in_default_tc(self):
        deps_by_target = {
            "//components/cronet/android:cronet": {
                "deps": [
                    "//shared/tool:tool",
                    "//shared/tool:tool(//build/toolchain/linux:clang_x64)",
                ],
            },
            "//shared/tool:tool": {"deps": ["//third_party/shipped:lib"]},
            "//third_party/shipped:lib": {"deps": []},
            "//shared/tool:tool(//build/toolchain/linux:clang_x64)": {
                "deps": [
                    "//third_party/icu:icuuc("
                    "//build/toolchain/linux:clang_x64)",
                ],
            },
            "//third_party/icu:icuuc(//build/toolchain/linux:clang_x64)": {
                "deps": [],
            },
        }
        metadata_by_target = {
            "//components/cronet/android:cronet": {
                "metadata": {
                    "build_tool_deps": [
                        "//shared/tool:tool(//build/toolchain/linux:clang_x64)",
                    ],
                },
            },
        }
        reachable = cronet_utils.collect_transitive_deps(
            ["//components/cronet/android:cronet"],
            deps_by_target,
            metadata_by_target,
            include_build_tool_deps=False,
        )
        self.assertEqual(
            check_deps.normalize_and_dedup_deps(reachable),
            [
                "//shared/tool",
                "//third_party/shipped",
            ],
        )

    def test_canonicalize_gn_label_strips_trailing_slash(self):
        self.assertEqual(
            cronet_utils.canonicalize_gn_label("//components/cronet/android/"),
            "//components/cronet/android:android",
        )
        self.assertEqual(
            cronet_utils.canonicalize_gn_label(
                "//tools/android/devil_util/(//build/toolchain/linux:clang_x64)"
            ),
            "//tools/android/devil_util:devil_util("
            "//build/toolchain/linux:clang_x64)",
        )

    def test_retains_secondary_target_toolchain_and_strips_suffix(self):
        deps = {
            "//third_party/icu:icuuc("
            "//build/toolchain/android:android_clang_arm)",
            "//third_party/androidx:androidx_core_core_java("
            "//build/toolchain/android:android_clang_arm)",
        }
        self.assertEqual(
            check_deps.normalize_and_dedup_deps(deps),
            [
                "//third_party/androidx:androidx_core_core_java",
                "//third_party/icu",
            ],
        )

    def test_preserves_androidx_and_third_party_normalization(self):
        deps = {
            "//build/modules/android-arm64:sysroot",
            "//third_party/androidx:androidx_annotation_annotation_java",
            "//third_party/androidx:"
            "androidx_annotation_annotation_java__assetres",
            "//third_party/boringssl/src/third_party/fiat:fiat_license",
            "//third_party/rust/serde/v1:lib",
        }
        self.assertEqual(
            check_deps.normalize_and_dedup_deps(deps),
            [
                "//third_party/androidx",
                "//third_party/androidx:androidx_annotation_annotation_java",
                "//third_party/boringssl/src/third_party/fiat",
                "//third_party/rust/serde",
            ],
        )

    def test_parse_gn_desc_json_skips_warnings(self):
        stdout = (
            "WARNING at build arg file:1:1: Build argument has no effect.\n"
            "foo = { bar = 1 }\n"
            '{"//a:b": {"deps": []}}\n'
        )
        self.assertEqual(
            cronet_utils.parse_gn_desc_json(stdout), {"//a:b": {"deps": []}}
        )

    def test_get_transitive_deps_build_files_excludes_build_tool_deps(self):
        deps_json = json.dumps(
            {
                "//components/cronet/android:cronet_non_test_package": {
                    "deps": [
                        "//:root_helper",
                        "//base:base",
                        "//net:gen_gperf",
                        "//third_party/cpu_features:ndk_compat("
                        "//build/toolchain/android:android_clang_arm)",
                    ],
                },
                "//:root_helper": {"deps": []},
                "//base:base": {
                    "deps": [
                        "//third_party/boringssl:boringssl",
                        "//third_party/rust/syn/v2:lib("
                        "//build/toolchain/linux:"
                        "clang_x64_for_rust_host_build_tools)",
                    ],
                },
                "//third_party/boringssl:boringssl": {"deps": []},
                "//net:gen_gperf": {
                    "deps": [
                        "//net/tools/tld_cleanup:tld_cleanup("
                        "//build/toolchain/linux:clang_x64)",
                    ],
                },
                (
                    "//net/tools/tld_cleanup:tld_cleanup("
                    "//build/toolchain/linux:clang_x64)"
                ): {
                    "deps": [
                        "//third_party/icu:icuuc("
                        "//build/toolchain/linux:clang_x64)",
                    ],
                },
                (
                    "//third_party/cpu_features:ndk_compat("
                    "//build/toolchain/android:android_clang_arm)"
                ): {"deps": []},
            }
        ).encode("utf-8")
        metadata_json = json.dumps(
            {
                "//net:gen_gperf": {
                    "metadata": {
                        "build_tool_deps": [
                            "//net/tools/tld_cleanup:tld_cleanup("
                            "//build/toolchain/linux:clang_x64)",
                        ],
                    },
                },
            }
        ).encode("utf-8")
        with mock.patch(
            "subprocess.check_output", side_effect=[deps_json, metadata_json]
        ) as mock_check_output:
            result = cronet_utils.get_transitive_deps_build_files(
                "/repo",
                "/repo/out/tmp",
                ["//components/cronet/android:cronet_non_test_package"],
                include_build_tool_deps=False,
            )
            self.assertEqual(
                mock_check_output.call_args_list,
                [
                    mock.call(
                        [
                            cronet_utils.GN_PATH,
                            "desc",
                            "/repo/out/tmp",
                            "//*",
                            "deps",
                            "--format=json",
                        ]
                    ),
                    mock.call(
                        [
                            cronet_utils.GN_PATH,
                            "desc",
                            "/repo/out/tmp",
                            "//*",
                            "metadata",
                            "--format=json",
                        ]
                    ),
                ],
            )
        self.assertEqual(
            result,
            {
                "/repo/BUILD.gn",
                "/repo/base/BUILD.gn",
                "/repo/components/cronet/android/BUILD.gn",
                "/repo/net/BUILD.gn",
                "/repo/third_party/boringssl/BUILD.gn",
                "/repo/third_party/cpu_features/BUILD.gn",
            },
        )


if __name__ == "__main__":
    unittest.main()
