#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
import os
import pathlib
import sys
import tempfile
import unittest
import unittest.mock

REPOSITORY_ROOT = os.path.abspath(
    os.path.join(
        os.path.dirname(__file__), os.pardir, os.pardir, os.pardir, os.pardir
    )
)

sys.path.insert(0, REPOSITORY_ROOT)

import components.cronet.gn2bp.gen_android_bp as gen_android_bp  # noqa: E402
import components.cronet.gn2bp.gn_utils as gn_utils  # noqa: E402
import components.cronet.gn2bp.run_gn2bp as run_gn2bp  # noqa: E402
import components.cronet.tools.breakages_constants as breakages_constants  # noqa: E402

sys.path.insert(
    0, os.path.join(REPOSITORY_ROOT, "components", "cronet", "license")
)
import create_android_metadata_license  # noqa: E402


class TestRunGN2BPUnitTest(unittest.TestCase):
    def setUp(self):
        run_gn2bp.GetCurrentCheckoutBranchStableState.cache_clear()

    def test_bad_change_id_no_good_change_id_should_throw(self):
        self.assertRaisesRegex(
            RuntimeError,
            'Stopping the import: there is a breakage that has not been fixed yet.',
            run_gn2bp.validate_release,
            [
                {
                    breakages_constants.BAD_CHANGE_ID_TXT: 'foo',
                    breakages_constants.GOOD_CHANGE_IDS_TXT: [],
                }
            ],
            {'foo': 0},
        )

    def test_bad_change_id_and_no_good_change_id_but_but_both_not_in_history_should_throw(
        self,
    ):
        self.assertRaisesRegex(
            RuntimeError,
            'Stopping the import: there is a breakage that has not been fixed yet.',
            run_gn2bp.validate_release,
            [
                {
                    breakages_constants.BAD_CHANGE_ID_TXT: 'foo',
                    breakages_constants.GOOD_CHANGE_IDS_TXT: [],
                }
            ],
            {},
        )

    def test_bad_change_id_and_good_change_id_but_but_both_not_in_history_should_not_throw(
        self,
    ):
        run_gn2bp.validate_release(
            [
                {
                    breakages_constants.BAD_CHANGE_ID_TXT: 'foo',
                    breakages_constants.GOOD_CHANGE_IDS_TXT: ['bar'],
                }
            ],
            {},
        )

    def test_bad_change_id_and_good_change_id_but_but_bad_not_in_history_should_not_throw(
        self,
    ):
        run_gn2bp.validate_release(
            [
                {
                    breakages_constants.BAD_CHANGE_ID_TXT: 'foo',
                    breakages_constants.GOOD_CHANGE_IDS_TXT: ['bar'],
                }
            ],
            {'bar': 0},
        )

    def test_bad_change_id_and_good_change_id_but_not_in_history_should_throw(
        self,
    ):
        self.assertRaisesRegex(
            RuntimeError,
            'Stopping the import: the current checkout includes a breaking change, but not its fix.',
            run_gn2bp.validate_release,
            [
                {
                    breakages_constants.BAD_CHANGE_ID_TXT: 'foo',
                    breakages_constants.GOOD_CHANGE_IDS_TXT: ['bar'],
                }
            ],
            {'foo': 0},
        )

    def test_sort_versions(self):
        self.assertEqual(
            run_gn2bp.sort_versions(
                ["123.0.1000.0", "123.0.999.0", "123.0.1001.0"]
            ),
            ["123.0.999.0", "123.0.1000.0", "123.0.1001.0"],
        )

    def test_bad_change_id_and_good_change_id_in_history_should_not_throw(self):
        run_gn2bp.validate_release(
            [
                {
                    breakages_constants.BAD_CHANGE_ID_TXT: 'foo',
                    breakages_constants.GOOD_CHANGE_IDS_TXT: ['bar'],
                }
            ],
            {'bar': 0, 'foo': 1},
        )

    def test_bad_change_id_and_good_change_id_but_before_bad_change_id_should_throw(
        self,
    ):
        self.assertRaisesRegex(
            RuntimeError,
            'the local history shows a bad change ID that is more recent than its fix',
            run_gn2bp.validate_release,
            [
                {
                    breakages_constants.BAD_CHANGE_ID_TXT: 'foo',
                    breakages_constants.GOOD_CHANGE_IDS_TXT: ['bar'],
                }
            ],
            {'bar': 1, 'foo': 0},
        )

    def test_bad_change_id_but_two_good_change_ids_should_throw(self):
        self.assertRaisesRegex(
            RuntimeError,
            'Multiple good change IDs are only necessary when a fix has to be cherry-picked into a release',
            run_gn2bp.validate_release,
            [
                {
                    breakages_constants.BAD_CHANGE_ID_TXT: 'foo',
                    breakages_constants.GOOD_CHANGE_IDS_TXT: [
                        'bar',
                        'bar_branch',
                    ],
                }
            ],
            {'bar': 0, 'bar_branch': 1, 'foo': 2},
        )

    @unittest.mock.patch(
        'components.cronet.gn2bp.run_gn2bp._get_current_checkout_version_string'
    )
    @unittest.mock.patch(
        'components.cronet.gn2bp.run_gn2bp._get_latest_stable_version_string'
    )
    def test_GetCurrentCheckoutBranchStableState_stable(
        self, mock_latest_stable, mock_current
    ):
        mock_current.return_value = "123.0.6300.0"
        mock_latest_stable.return_value = "123.0.6300.0"
        self.assertEqual(
            run_gn2bp.GetCurrentCheckoutBranchStableState(),
            run_gn2bp.BranchStableState.BRANCH_IS_STABLE,
        )

    @unittest.mock.patch(
        'components.cronet.gn2bp.run_gn2bp._get_current_checkout_version_string'
    )
    @unittest.mock.patch(
        'components.cronet.gn2bp.run_gn2bp._get_latest_stable_version_string'
    )
    def test_GetCurrentCheckoutBranchStableState_old_stable(
        self, mock_latest_stable, mock_current
    ):
        mock_current.return_value = "123.0.6200.0"
        mock_latest_stable.return_value = "123.0.6300.0"
        self.assertEqual(
            run_gn2bp.GetCurrentCheckoutBranchStableState(),
            run_gn2bp.BranchStableState.BRANCH_IS_OLD_STABLE,
        )

    @unittest.mock.patch(
        'components.cronet.gn2bp.run_gn2bp._get_current_checkout_version_string'
    )
    @unittest.mock.patch(
        'components.cronet.gn2bp.run_gn2bp._get_latest_stable_version_string'
    )
    def test_GetCurrentCheckoutBranchStableState_not_yet_stable(
        self, mock_latest_stable, mock_current
    ):
        mock_current.return_value = "123.0.6400.0"
        mock_latest_stable.return_value = "123.0.6300.0"
        self.assertEqual(
            run_gn2bp.GetCurrentCheckoutBranchStableState(),
            run_gn2bp.BranchStableState.BRANCH_IS_NOT_YET_STABLE,
        )

    def test_get_build_number_from_version_string(self):
        self.assertEqual(
            run_gn2bp._get_build_number_from_version_string("123.0.6300.0"),
            6300,
        )
        self.assertEqual(
            run_gn2bp._get_build_number_from_version_string("1.2.3.4"), 3
        )
        self.assertEqual(
            run_gn2bp._get_build_number_from_version_string(
                "100.200.30000.400"
            ),
            30000,
        )

    def test_extract_copybara_paths(self):
        gn = gn_utils.GnParser({}, {})

        rust_lib = gn_utils.GnParser.Target(
            "//third_party/rust/small_ctor/v0_1:lib", "rust_library"
        )
        rust_lib.build_file_path = "third_party/rust/small_ctor/v0_1"
        rust_lib.crate_root = (
            "//third_party/rust/chromium_crates_io/vendor/"
            "small_ctor-v0_1/src/lib.rs"
        )
        gn.all_targets[rust_lib.name] = rust_lib

        cxx_action = gn_utils.GnParser.Target(
            "//components/prefs:rust_bridge", "action"
        )
        cxx_action.build_file_path = "components/prefs"
        cxx_action.script = (
            "//third_party/rust/cxx/chromium_integration/run_cxxbridge.py"
        )
        cxx_action.common.sources.add(
            "//third_party/rust/chromium_crates_io/vendor/cxx-v1/include/cxx.h"
        )
        cxx_action.common.sources.add("//base/third_party/nspr/prtime.cc")
        cxx_action.common.data.add("//net/data/")
        cxx_action.common.data.add(
            "//components/cronet/android/test/test_server/data/"
        )
        cxx_action.common.inputs.add("//third_party/jdk/bin/java")
        cxx_action.common.inputs.add("//out/tmp/gen/generated.h")
        cxx_action.common.inputs.add("//components/prefs/prefs.gni")
        cxx_action.common.include_dirs.add("//third_party/empty_inc/include")
        gn.all_targets[cxx_action.name] = cxx_action

        libcxx = gn_utils.GnParser.Target(
            "//buildtools/third_party/libc++:libc++", "static_library"
        )
        libcxx.common.inputs.update(
            {
                "//buildtools/third_party/libc++/__assertion_handler",
                "//buildtools/third_party/libc++/__config_site",
            }
        )
        libcxx.common.cflags.append(
            "-isystem../../third_party/libc++/src/include"
        )
        libcxx.common.include_dirs.add("//third_party/libc++/src/src/")
        gn.all_targets[libcxx.name] = libcxx

        top_bp = gen_android_bp.soong_ast.Blueprint()
        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        for extra_mod in gen_android_bp.create_extras_modules(gn, ctx):
            top_bp.add_module(extra_mod)
        mod = gen_android_bp.soong_ast.create_module(
            "cc_genrule", "tot_cronet_prefs_gen", "//components/prefs:gen", ctx
        )
        mod.srcs = {":tot_cronet_other_mod", "components/prefs/pref_service.cc"}
        mod.tool_files = {"tools/metrics/histograms/enums.xml"}
        mod.export_include_dirs = {"third_party/empty_inc/include"}
        top_bp.add_module(mod)

        final_bps = {
            "": top_bp,
            "components/prefs": gen_android_bp.soong_ast.Blueprint(
                "components/prefs"
            ),
        }

        with (
            tempfile.TemporaryDirectory() as tmp_dir,
            unittest.mock.patch.object(
                gen_android_bp, "REPOSITORY_ROOT", tmp_dir
            ),
        ):
            readme_file = (
                pathlib.Path(tmp_dir)
                / "third_party/rust/small_ctor/v0_1/README.chromium"
            )
            readme_file.parent.mkdir(parents=True, exist_ok=True)
            readme_file.write_text(
                "Name: small_ctor\n"
                "URL: https://crates.io/crates/small_ctor\n"
                "Version: 0.1.2\n"
                "License: Apache-2.0\n"
                "License File: //third_party/rust/chromium_crates_io/vendor/"
                "small_ctor-v0_1/LICENSE\n"
            )
            pref_cc = pathlib.Path(tmp_dir) / "components/prefs/pref_service.cc"
            pref_cc.parent.mkdir(parents=True, exist_ok=True)
            pref_cc.write_text(
                '#include "components/prefs/pref_service.h"\n'
                '#include "third_party/zlib/zlib.h"\n'
            )
            zlib_h = pathlib.Path(tmp_dir) / "third_party/zlib/zlib.h"
            zlib_h.parent.mkdir(parents=True, exist_ok=True)
            zlib_h.write_text("// zlib header\n")
            pref_h = pathlib.Path(tmp_dir) / "components/prefs/pref_service.h"
            pref_h.write_text('#include "unlisted_internal.h"\n')
            unlisted_h = (
                pathlib.Path(tmp_dir) / "components/prefs/unlisted_internal.h"
            )
            unlisted_h.write_text("// internal header\n")
            empty_inc_dir = (
                pathlib.Path(tmp_dir) / "third_party/empty_inc/include"
            )
            empty_inc_dir.mkdir(parents=True, exist_ok=True)
            generated_paths = set(
                gen_android_bp.extract_copybara_paths(
                    gn, top_bp, final_bps, ctx
                )
            )
        expected_subset = {
            "base/third_party/nspr/prtime.cc",
            "buildtools/third_party/libc++/__assertion_handler",
            "buildtools/third_party/libc++/__config_site",
            "components/cronet/android/test/test_server/data/**",
            "components/prefs/Android.bp",
            "components/prefs/pref_service.cc",
            "components/prefs/pref_service.h",
            "components/prefs/unlisted_internal.h",
            "net/data/**",
            "third_party/boringssl/**",
            "third_party/empty_inc/include/**",
            "third_party/libc++/src/include/**",
            "third_party/libc++/src/src/**/*.ipp",
            "third_party/rust/chromium_crates_io/vendor/cxx-v1/include/cxx.h",
            "third_party/rust/chromium_crates_io/vendor/small_ctor-v0_1/LICENSE",
            "third_party/rust/chromium_crates_io/vendor/small_ctor-v0_1/METADATA",
            "third_party/rust/chromium_crates_io/vendor/small_ctor-v0_1/MODULE_LICENSE_APACHE_2_0",
            "third_party/rust/chromium_crates_io/vendor/small_ctor-v0_1/src/lib.rs",
            "third_party/rust/small_ctor/v0_1/README.chromium",
            "tools/metrics/histograms/enums.xml",
        }
        self.assertTrue(expected_subset.issubset(generated_paths))
        self.assertNotIn("third_party/jdk/bin/java", generated_paths)
        self.assertNotIn(
            "third_party/rust/cxx/chromium_integration/run_cxxbridge.py",
            generated_paths,
        )
        self.assertNotIn("third_party/zlib/zlib.h", generated_paths)
        self.assertNotIn("out/tmp/gen/generated.h", generated_paths)
        self.assertNotIn("components/prefs/prefs.gni", generated_paths)
        self.assertNotIn(":tot_cronet_other_mod", generated_paths)

    def test_extract_copybara_paths_rust_crate_with_license_of_other_crate(
        self,
    ):
        # Like alloc-stdlib, which doesn't contain its LICENSE: it's the one of
        # alloc-no-stdlib.
        gn = gn_utils.GnParser({}, {})
        rust_lib = gn_utils.GnParser.Target(
            "//third_party/rust/alloc_stdlib/v0_3:lib", "rust_library"
        )
        rust_lib.build_file_path = "third_party/rust/alloc_stdlib/v0_3"
        gn.all_targets[rust_lib.name] = rust_lib

        with (
            tempfile.TemporaryDirectory() as tmp_dir,
            unittest.mock.patch.object(
                gen_android_bp, "REPOSITORY_ROOT", tmp_dir
            ),
        ):
            readme_file = (
                pathlib.Path(tmp_dir)
                / "third_party/rust/alloc_stdlib/v0_3/README.chromium"
            )
            readme_file.parent.mkdir(parents=True, exist_ok=True)
            readme_file.write_text(
                "Name: alloc-stdlib\n"
                "URL: https://crates.io/crates/alloc-stdlib\n"
                "Version: 0.3.0\n"
                "License: BSD-3-Clause\n"
                "License File: //third_party/rust/chromium_crates_io/vendor/"
                "alloc-stdlib-v0_3/../alloc-no-stdlib-v3/LICENSE\n"
            )
            generated_paths = set(gen_android_bp.extract_copybara_paths(gn))

        # The license files of the crate are next to its Android.bp, in the
        # directory of the crate, and its LICENSE links to the other crate's.
        vendor = "third_party/rust/chromium_crates_io/vendor"
        expected_subset = {
            f"{vendor}/alloc-no-stdlib-v3/LICENSE",
            f"{vendor}/alloc-stdlib-v0_3/LICENSE",
            f"{vendor}/alloc-stdlib-v0_3/METADATA",
            f"{vendor}/alloc-stdlib-v0_3/MODULE_LICENSE_BSD_3_CLAUSE",
        }
        self.assertTrue(expected_subset.issubset(generated_paths))
        self.assertNotIn(
            f"{vendor}/alloc-no-stdlib-v3/METADATA", generated_paths
        )

    def test_update_license_rust_crate_with_license_of_other_crate(self):
        # Like alloc-stdlib, which doesn't contain its LICENSE: it's the one of
        # alloc-no-stdlib.
        with (
            tempfile.TemporaryDirectory() as repo_dir,
            tempfile.TemporaryDirectory() as dest_dir,
        ):
            vendor = "third_party/rust/chromium_crates_io/vendor"
            repo_vendor = pathlib.Path(repo_dir) / vendor
            (repo_vendor / "alloc-no-stdlib-v3").mkdir(parents=True)
            (repo_vendor / "alloc-no-stdlib-v3/LICENSE").write_text("License")
            (repo_vendor / "alloc-stdlib-v0_3").mkdir()
            for readme_dir, name, license_file in (
                ("alloc_no_stdlib/v3", "alloc-no-stdlib", "alloc-no-stdlib-v3"),
                (
                    "alloc_stdlib/v0_3",
                    "alloc-stdlib",
                    "alloc-stdlib-v0_3/../alloc-no-stdlib-v3",
                ),
            ):
                readme_file = (
                    pathlib.Path(repo_dir)
                    / "third_party/rust"
                    / readme_dir
                    / "README.chromium"
                )
                readme_file.parent.mkdir(parents=True)
                readme_file.write_text(
                    f"Name: {name}\n"
                    f"URL: https://crates.io/crates/{name}\n"
                    "Version: 1.0.0\n"
                    "License: BSD-3-Clause\n"
                    f"License File: //{vendor}/{license_file}/LICENSE\n"
                )

            create_android_metadata_license.update_license(
                repo_path=repo_dir,
                reachable_through_dependencies=False,
                dest_path=dest_dir,
            )

            # The license files of the crate are next to its Android.bp, in the
            # directory of the crate, and its LICENSE links to the other
            # crate's, whose METADATA stays the other crate's.
            dest_vendor = pathlib.Path(dest_dir) / vendor
            self.assertEqual(
                os.readlink(dest_vendor / "alloc-stdlib-v0_3/LICENSE"),
                "../alloc-no-stdlib-v3/LICENSE",
            )
            self.assertTrue(
                (
                    dest_vendor
                    / "alloc-stdlib-v0_3/MODULE_LICENSE_BSD_3_CLAUSE"
                ).exists()
            )
            self.assertIn(
                'name: "alloc-stdlib"',
                (dest_vendor / "alloc-stdlib-v0_3/METADATA").read_text(),
            )
            self.assertIn(
                'name: "alloc-no-stdlib"',
                (dest_vendor / "alloc-no-stdlib-v3/METADATA").read_text(),
            )

    def test_write_copybara_paths_file(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            gen_android_bp.write_copybara_paths_file(
                tmp_dir,
                [
                    "components/prefs/pref_service.cc",
                    "net/data/**",
                    "third_party/rust/small_ctor/v0_1/README.chromium",
                ],
            )
            sky_path = (
                pathlib.Path(tmp_dir) / "copybara_generated_paths.bara.sky"
            )
            self.assertTrue(sky_path.exists())
            content = sky_path.read_text()
            self.assertIn(
                'GENERATED_ORIGIN_FILES = [\n'
                '    "components/prefs/pref_service.cc",\n'
                '    "third_party/rust/small_ctor/v0_1/README.chromium",\n'
                ']\n\n'
                'GENERATED_ORIGIN_GLOBS = [\n'
                '    "net/data/**",\n'
                ']\n',
                content,
            )

    def test_parse_gn_desc_unwraps_wrapper_targets(self):
        tc = "//build/toolchain/android:android_clang_arm64"
        gn_desc = {
            "//test:root_group": {
                "type": "group",
                "toolchain": tc,
                "deps": [
                    "//test:gtest_wrapper",
                    "//test:instrumentation_apk",
                    "//test:repackage_jars",
                ],
            },
            "//test:gtest_wrapper": {
                "type": "action",
                "script": "//build/util/generate_wrapper.py",
                "toolchain": tc,
                "deps": ["//test:gtest_wrapper__apk"],
            },
            "//test:gtest_wrapper__apk": {
                "type": "group",
                "toolchain": tc,
                "deps": [
                    "//test:gtest_wrapper__library",
                    "//test:gtest_wrapper__apk__java",
                ],
            },
            "//test:gtest_wrapper__library": {
                "type": "shared_library",
                "toolchain": tc,
                "sources": ["//test/unittest.cc"],
                "deps": [],
            },
            "//test:gtest_wrapper__apk__java": {
                "type": "group",
                "toolchain": tc,
                "metadata": {"java_library_deps": []},
                "deps": [
                    "//test:helper_java",
                    "//test:empty_resources",
                    "//test:gtest_wrapper__apk__java_single_jar_java",
                    "//test:gtest_wrapper__apk__java__dex",
                ],
            },
            "//test:gtest_wrapper__apk__java__dex": {
                "type": "action",
                "script": "//build/android/gyp/dex.py",
                "toolchain": tc,
                "deps": [],
            },
            "//test:helper_java": {
                "type": "group",
                "toolchain": tc,
                "metadata": {
                    "java_library_inputs": ["//test/Helper.java"],
                    "java_library_deps": [],
                },
                "deps": [],
            },
            "//test:empty_resources": {
                "type": "group",
                "toolchain": tc,
                "metadata": {
                    "java_library_inputs": [],
                    "java_library_deps": [],
                },
                "deps": [],
            },
            "//test:instrumentation_apk": {
                "type": "action",
                "script": "//build/android/gyp/generate_android_wrapper.py",
                "toolchain": tc,
                "deps": ["//test:instrumentation_apk__write_deps"],
            },
            "//test:instrumentation_apk__write_deps": {
                "type": "group",
                "toolchain": tc,
                "deps": ["//test:instrumentation_apk__test_apk"],
            },
            "//test:instrumentation_apk__test_apk": {
                "type": "group",
                "toolchain": tc,
                "deps": ["//test:native_test_so"],
            },
            "//test:native_test_so": {
                "type": "shared_library",
                "toolchain": tc,
                "sources": ["//test/native_test.cc"],
                "deps": [],
            },
            "//test:repackage_jars": {
                "type": "action",
                "script": "//build/android/gyp/rename_java_classes.py",
                "toolchain": tc,
                "deps": ["//test:repackage_jars_zip"],
            },
            "//test:repackage_jars_zip": {
                "type": "action",
                "script": "//build/android/gyp/zip.py",
                "toolchain": tc,
                "deps": [
                    "//test:prebuilt_jar_java",
                    "//test:repackage_jars_zip__build_config_crbug_908819",
                ],
            },
            "//test:prebuilt_jar_java": {
                "type": "group",
                "toolchain": tc,
                "metadata": {
                    "java_library_inputs": ["//out/Release/gen/repackaged.jar"],
                    "java_library_deps": ["//test:packaged_java"],
                },
                "deps": [],
            },
            "//test:packaged_java": {
                "type": "group",
                "toolchain": tc,
                "metadata": {
                    "java_library_inputs": ["//test/Packaged.java"],
                    "java_library_deps": [],
                },
                "deps": [],
            },
        }

        gn = gn_utils.GnParser({}, {})
        gn.parse_gn_desc(gn_desc, "//test:root_group", is_test_target=True)
        gn.propagate_properties()

        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        bp = gen_android_bp.soong_ast.Blueprint()
        with unittest.mock.patch.object(
            gen_android_bp.translators,
            "_parse_pydeps",
            return_value=["build/android/gyp/filter_zip.py"],
        ):
            modules = gen_android_bp.translators.create_modules_from_target(
                bp,
                gn,
                "//test:root_group__testing",
                None,
                is_test_target=True,
                context=ctx,
            )
        root_module_names = {m.name for m in modules}
        self.assertEqual(
            root_module_names,
            {
                "tot_cronet_test_gtest_wrapper__library__testing",
                "tot_cronet_test_helper_java__testing",
                "tot_cronet_test_native_test_so__testing",
                "tot_cronet_test_packaged_java__testing",
            },
        )
        self.assertIn(
            "tot_cronet_test_gtest_wrapper__library__testing", bp.modules
        )
        self.assertIn("tot_cronet_test_helper_java__testing", bp.modules)
        self.assertIn("tot_cronet_test_native_test_so__testing", bp.modules)
        self.assertIn("tot_cronet_test_packaged_java__testing", bp.modules)
        self.assertNotIn("tot_cronet_test_empty_resources__testing", bp.modules)
        self.assertNotIn(
            "tot_cronet_test_prebuilt_jar_java__testing", bp.modules
        )

    def test_parse_gn_desc_unwraps_python_action(self):
        tc = "//build/toolchain/android:android_clang_arm64"
        gn_desc = {
            "//third_party/jni_zero:jni_zero_py": {
                "inputs": ["//build/create_pyz.py"],
                "outputs": [
                    "//out/Release/obj/third_party/jni_zero/jni_zero_py.pyz"
                ],
                "metadata": {
                    "python_binary_script": [
                        "//third_party/jni_zero/jni_zero.py"
                    ],
                    "python_binary_inputs": [
                        "//third_party/jni_zero/common.py",
                    ],
                },
                "deps": ["//third_party/jni_zero:extra_dep"],
            },
            "//third_party/jni_zero:extra_dep": {
                "type": "group",
                "toolchain": tc,
                "deps": [],
            },
            "//base:base_jni__action": {
                "type": "action",
                "script": (
                    "//out/Release/obj/third_party/jni_zero/jni_zero_py.pyz"
                ),
                "toolchain": tc,
                "inputs": ["//base/android/java/src/Foo.java"],
                "outputs": [],
                "args": [],
                "deps": ["//third_party/jni_zero:jni_zero_py"],
            },
        }

        gn = gn_utils.GnParser({}, {})
        gn.parse_gn_desc(gn_desc, "//base:base_jni__action")
        gn.propagate_properties()

        target = gn.get_target("//base:base_jni__action")
        self.assertEqual(target.script, "//third_party/jni_zero/jni_zero.py")
        self.assertEqual(target.common.deps, set())
        self.assertEqual(
            target.common.inputs,
            {
                "//base/android/java/src/Foo.java",
                "//third_party/jni_zero/jni_zero.py",
                "//third_party/jni_zero/common.py",
            },
        )
        self.assertNotIn("//third_party/jni_zero:jni_zero_py", gn.all_targets)
        self.assertIn("//third_party/jni_zero:extra_dep", gn.all_targets)

        bad_metadata_desc = {
            **gn_desc,
            "//third_party/jni_zero:jni_zero_py": {
                **gn_desc["//third_party/jni_zero:jni_zero_py"],
                "metadata": {},
            },
        }
        with self.assertRaisesRegex(
            ValueError, r"Unexpected python_binary\(\) metadata"
        ):
            gn_utils.GnParser({}, {}).parse_gn_desc(
                bad_metadata_desc, "//base:base_jni__action"
            )

        missing_dep_desc = {
            "//base:base_jni__action": {
                **gn_desc["//base:base_jni__action"],
                "deps": [],
            },
        }
        with self.assertRaisesRegex(
            ValueError, r"Failed to find python_binary\(\) dep"
        ):
            gn_utils.GnParser({}, {}).parse_gn_desc(
                missing_dep_desc, "//base:base_jni__action"
            )

    def test_create_extras_modules_derives_from_gn(self):
        gn = gn_utils.GnParser({}, {})

        def _add_target(name, target_type, testonly=False, deps=(), data=()):
            target = gn_utils.GnParser.Target(name, target_type)
            target.testonly = testonly
            target.common.deps.update(deps)
            target.common.data.update(data)
            gn.all_targets[name] = target
            return target

        _add_target("//components/cronet/android:cronet", "shared_library")
        _add_target(
            "//components/cronet/android:cronet_api_java", "java_library"
        )
        _add_target(
            "//components/cronet/android:cronet_build_config_java",
            "java_library",
        )
        _add_target(
            "//components/cronet/android:cronet_impl_native_java",
            "java_library",
        )
        _add_target(
            "//components/cronet/android:cronet_final_jni_java", "java_library"
        )
        _add_target(
            "//components/cronet/android:gn2bp_production_targets",
            "group",
            deps=[
                "//components/cronet/android:cronet",
                "//components/cronet/android:cronet_api_java",
                "//components/cronet/android:cronet_build_config_java",
                "//components/cronet/android:cronet_impl_native_java",
                "//components/cronet/android:cronet_final_jni_java",
            ],
        )

        _add_target(
            "//components/cronet/android:cronet_tests_final_jni_java__testing",
            "java_library",
            testonly=True,
        )
        _add_target(
            "//components/cronet/android:repackage_test_jars__testing",
            "group",
            testonly=True,
            deps=[
                "//components/cronet/android:cronet_tests_final_jni_java__testing",
            ],
        )

        _add_target(
            "//net/android:net_java__testing",
            "java_library",
            testonly=False,
        )
        _add_target(
            "//net/android:net_java_test_support__testing",
            "java_library",
            testonly=True,
        )
        _add_target(
            "//net/android:net_tests_java__testing",
            "java_library",
            testonly=True,
        )
        _add_target(
            "//net/android:dummy_spnego_authenticator_java__testing",
            "java_library",
            testonly=True,
        )
        _add_target(
            "//net:net_unittests__testing",
            "group",
            testonly=True,
            deps=[
                "//net/android:net_java__testing",
                "//net/android:net_java_test_support__testing",
                "//net/android:net_tests_java__testing",
                "//net/android:dummy_spnego_authenticator_java__testing",
            ],
        )
        _add_target(
            "//net:net_unittests__library__testing",
            "shared_library",
            testonly=True,
            data=[
                "//net/data/ssl/",
                "//net/data/test.html",
            ],
        )
        _add_target(
            "//components/cronet/android:cronet_javatests__testing",
            "java_library",
            testonly=True,
            data=[
                "//components/cronet/android/test/test_server/data/",
                "//net/data/ssl/certificates/",
            ],
        )
        libcxx = _add_target(
            "//buildtools/third_party/libc++:libc++",
            "static_library",
        )
        libcxx.common.inputs.update(
            {
                "//buildtools/third_party/libc++/__assertion_handler",
                "//buildtools/third_party/libc++/__config_site",
            }
        )
        libcxx.arch["android_arm64"] = gn_utils.GnParser.Target.Arch()
        libcxx.arch["android_arm64"].cflags.extend(
            [
                "-mbranch-protection=standard",
                "-isystem../../third_party/libc++/src/include",
            ]
        )
        libcxx.arch["android_x86"] = gn_utils.GnParser.Target.Arch()
        libcxx.arch["android_x86"].cflags.extend(
            [
                "-msse3",
                "-isystem../../third_party/libc++/src/include",
            ]
        )
        libcxx._finalize_attribute("cflags")
        libcxx.common.include_dirs.add("//third_party/libc++/src/src/")

        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        mods = {
            m.name: m for m in gen_android_bp.create_extras_modules(gn, ctx)
        }

        self.assertIn("tot_cronet_api_java", mods)
        self.assertEqual(
            mods["tot_cronet_api_java"].static_libs,
            {"tot_cronet_components_cronet_android_cronet_api_java"},
        )
        self.assertEqual(mods["tot_cronet_java_tests"].type, "java_library")
        self.assertIsNone(
            getattr(mods["tot_cronet_java_tests"], "manifest", None)
        )
        self.assertEqual(
            mods["tot_cronet_libcxx_headers"].srcs,
            {
                "buildtools/third_party/libc++/__assertion_handler",
                "buildtools/third_party/libc++/__config_site",
                "third_party/libc++/src/include/*",
                "third_party/libc++/src/src/**/*.ipp",
            },
        )
        self.assertEqual(
            mods["tot_cronet_libcxx_headers"].exclude_srcs,
            {"third_party/libc++/src/include/*.*"},
        )
        self.assertEqual(
            mods["tot_cronet_java"].static_libs,
            {
                "tot_cronet_components_cronet_android_cronet_build_config_java",
                "tot_cronet_components_cronet_android_cronet_impl_native_java",
                "tot_cronet_components_cronet_android_cronet_final_jni_java",
            },
        )
        self.assertEqual(
            mods["tot_cronet_java__testing"].static_libs,
            {
                "tot_cronet_components_cronet_android_cronet_build_config_java__testing",
                "tot_cronet_components_cronet_android_cronet_impl_native_java__testing",
                "tot_cronet_components_cronet_android_cronet_final_jni_java__testing",
                "tot_cronet_components_cronet_android_cronet_tests_final_jni_java__testing",
            },
        )
        self.assertEqual(
            mods["tot_cronet_for_testing_net_java"].static_libs,
            {
                "tot_cronet_net_android_net_java_test_support__testing",
                "tot_cronet_net_android_net_tests_java__testing",
                "tot_cronet_net_android_dummy_spnego_authenticator_java__testing",
            },
        )
        self.assertEqual(
            mods["tot_cronet_net_unittests_data"].srcs,
            {
                "net/data/ssl/**/*",
                "net/data/test.html",
            },
        )
        self.assertEqual(
            mods["tot_cronet_javatests_resources"].srcs,
            {
                "components/cronet/android/test/test_server/data/**/*",
                "net/data/ssl/certificates/**/*",
            },
        )
        self.assertIn(
            "tot_cronet_components_cronet_android_cronet_javatests__testing",
            mods["tot_cronet_java_tests"].static_libs,
        )
        self.assertTrue(
            mods["tot_cronet_java__testing"].static_libs.issubset(
                mods["tot_cronet_java_tests"].static_libs
            )
        )
        self.assertNotIn(
            "tot_cronet_java__testing",
            mods["tot_cronet_java_tests"].static_libs,
        )
        self.assertIn(
            "tot_cronet_api_java",
            mods["tot_cronet_java_tests"].libs,
        )

    def test_get_cpp_std_ignores_c_standards(self):
        get_cpp_std = gen_android_bp.translators._get_cpp_std
        self.assertIsNone(get_cpp_std(["-O2", "-std=c11", "-std=gnu11"]))
        self.assertIsNone(get_cpp_std(["-std=iso9899:2011"]))
        self.assertEqual(
            get_cpp_std(["-std=c11", "-std=c++23", "-std=gnu11"]), "c++23"
        )
        self.assertEqual(
            get_cpp_std(["-std=c++20", "-fno-rtti", "-std=c++23"]), "c++23"
        )
        self.assertEqual(get_cpp_std(["-std=c++23", "-std=gnu++26"]), "gnu++26")

    def test_make_cc_defaults_from_boringssl_propagates_cpp_std(self):
        ctx = gen_android_bp.translation_context.TranslationContext(
            "tot", default_cpp_std="c++23"
        )
        boringssl_mod = gen_android_bp.soong_ast.create_module(
            "cc_library_static",
            "tot_cronet_third_party_boringssl_boringssl",
            "//third_party/boringssl:boringssl",
            ctx,
        )
        boringssl_mod.cpp_std = "c++23"
        boringssl_mod.cflags = ["-ffunction-sections", "-DFOO"]
        boringssl_mod.ldflags = ["-Wl,--gc-sections", "-Wl,-z,relro"]

        flags_mod, libcrypto_flags_mod = (
            gen_android_bp.make_cc_defaults_from_boringssl(boringssl_mod, ctx)
        )

        self.assertEqual(flags_mod.cpp_std, "c++23")
        self.assertEqual(libcrypto_flags_mod.cpp_std, "c++23")
        self.assertEqual(flags_mod.cflags, ["-ffunction-sections", "-DFOO"])
        self.assertEqual(libcrypto_flags_mod.cflags, ["-DFOO"])
        self.assertEqual(libcrypto_flags_mod.ldflags, ["-Wl,-z,relro"])

    def test_derive_default_cpp_std_and_create_cc_defaults(self):
        gn = gn_utils.GnParser({}, {})
        self.assertRaises(
            ValueError, gen_android_bp._derive_default_cpp_std, gn
        )

        cronet = gn_utils.GnParser.Target(
            "//components/cronet/android:cronet", "shared_library"
        )
        cronet.arch["android_arm64"] = gn_utils.GnParser.Target.Arch()
        cronet.arch["android_arm64"].cflags.extend(["-fno-exceptions"])
        gn.all_targets[cronet.name] = cronet
        self.assertRaises(
            ValueError, gen_android_bp._derive_default_cpp_std, gn
        )

        cronet.arch["android_arm64"].cflags.append("-std=c++23")
        cronet.arch["android_x64"] = gn_utils.GnParser.Target.Arch()
        cronet.arch["android_x64"].cflags.extend(["-msse3", "-std=c++23"])
        cronet.is_finalized = False

        derived_cpp_std = gen_android_bp._derive_default_cpp_std(gn)
        self.assertEqual(derived_cpp_std, "c++23")

        ctx = gen_android_bp.translation_context.TranslationContext(
            "tot", default_cpp_std=derived_cpp_std
        )
        defaults = gen_android_bp.create_cc_defaults_module(ctx)
        self.assertEqual(defaults.cpp_std, "c++23")

    def test_create_bindgen_module_derives_cpp_std_from_gn(self):
        tc = "//build/toolchain/android:android_clang_arm64"
        gn_desc = {
            "//foo:cpp_bindgen": {
                "type": "action",
                "script": "//build/rust/gni_impl/run_bindgen.py",
                "toolchain": tc,
                "inputs": ["//foo/header.h"],
                "outputs": ["//out/Release/gen/foo/bindings.rs"],
                "args": ["--", "-x", "c++", "{{cflags_cc}}"],
                "deps": ["//foo:header_group"],
            },
            "//foo:header_group": {
                "type": "group",
                "toolchain": tc,
                "deps": ["//foo:header_lib"],
            },
            "//foo:header_lib": {
                "type": "source_set",
                "toolchain": tc,
                "cflags_cc": ["-std=c++23"],
                "deps": ["//buildtools/third_party/libc++:libc++"],
            },
            "//buildtools/third_party/libc++:libc++": {
                "type": "static_library",
                "toolchain": tc,
                "cflags_cc": ["-std=c++26"],
                "deps": [],
            },
            "//foo:fallback_cpp_bindgen": {
                "type": "action",
                "script": "//build/rust/gni_impl/run_bindgen.py",
                "toolchain": tc,
                "inputs": ["//foo/standalone.h"],
                "outputs": ["//out/Release/gen/foo/standalone_bindings.rs"],
                "args": ["--", "-x", "c++", "{{cflags_cc}}"],
                "deps": [],
            },
            "//foo:c_bindgen": {
                "type": "action",
                "script": "//build/rust/gni_impl/run_bindgen.py",
                "toolchain": tc,
                "inputs": ["//foo/c_header.h"],
                "outputs": ["//out/Release/gen/foo/c_bindings.rs"],
                "args": ["--", "{{cflags}}"],
                "deps": ["//foo:header_lib"],
            },
            "//foo:conflicting_cpp_bindgen": {
                "type": "action",
                "script": "//build/rust/gni_impl/run_bindgen.py",
                "toolchain": tc,
                "inputs": ["//foo/conflict.h"],
                "outputs": ["//out/Release/gen/foo/conflict_bindings.rs"],
                "args": ["--", "-x", "c++", "{{cflags_cc}}"],
                "deps": ["//foo:header_lib", "//foo:cpp20_lib"],
            },
            "//foo:cpp20_lib": {
                "type": "source_set",
                "toolchain": tc,
                "cflags_cc": ["-std=c++20"],
                "deps": [],
            },
        }
        gn = gn_utils.GnParser({}, {})
        for name in (
            "//foo:cpp_bindgen",
            "//foo:fallback_cpp_bindgen",
            "//foo:c_bindgen",
            "//foo:conflicting_cpp_bindgen",
        ):
            gn.parse_gn_desc(gn_desc, name)
        gn.propagate_properties()

        # Deliberately set default_cpp_std to "c++20" to prove direct C++ deps
        # take precedence over the fallback, while transitive libc++ (c++26)
        # does not interfere.
        ctx = gen_android_bp.translation_context.TranslationContext(
            "tot", default_cpp_std="c++20"
        )
        bp = gen_android_bp.soong_ast.Blueprint()

        cpp_mod = gen_android_bp.translators.create_bindgen_module(
            bp,
            gn,
            gn.get_target("//foo:cpp_bindgen"),
            "tot_cronet_foo_cpp_bindgen",
            is_test_target=False,
            context=ctx,
        )
        self.assertEqual(cpp_mod.cpp_std, "c++23")

        fallback_mod = gen_android_bp.translators.create_bindgen_module(
            bp,
            gn,
            gn.get_target("//foo:fallback_cpp_bindgen"),
            "tot_cronet_foo_fallback_cpp_bindgen",
            is_test_target=False,
            context=ctx,
        )
        self.assertEqual(fallback_mod.cpp_std, "c++20")

        c_mod = gen_android_bp.translators.create_bindgen_module(
            bp,
            gn,
            gn.get_target("//foo:c_bindgen"),
            "tot_cronet_foo_c_bindgen",
            is_test_target=False,
            context=ctx,
        )
        self.assertIsNone(c_mod.cpp_std)

        self.assertRaises(
            AssertionError,
            gen_android_bp.translators.create_bindgen_module,
            bp,
            gn,
            gn.get_target("//foo:conflicting_cpp_bindgen"),
            "tot_cronet_foo_conflicting_cpp_bindgen",
            False,
            ctx,
        )

    def test_jni_generator_sanitizer_strips_jdk_tools(self):
        target = gn_utils.GnParser.Target(
            "//base:android_runtime_jni_headers", "action"
        )
        target.script = "//third_party/jni_zero/jni_zero.py"
        android_jar = (
            "//third_party/android_sdk/public/platforms/android-36/android.jar"
        )
        target.common.inputs.update(
            {
                android_jar,
                "//third_party/jdk/javap.sh",
                "//third_party/jdk/current/bin/jdk-tools-graalvm",
                "//third_party/jdk/current/lib/modules",
            }
        )
        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        sanitizer = (
            gen_android_bp.translators.action_sanitizers.JniGeneratorSanitizer(
                target, None, False, ctx
            )
        )
        tool_files = sanitizer.get_tool_files()
        self.assertIn(':current_android_jar', tool_files)
        self.assertFalse(
            any(f.startswith('third_party/jdk/') for f in tool_files),
            tool_files,
        )

    def test_get_cflags_strips_fno_module_local_hints(self):
        cflags = gen_android_bp.translators._get_cflags(
            [
                "-O2",
                "-fno-module-local-hints",
                "-fno-exceptions",
                "-Wno-unsequenced-volatile",
            ],
            [],
        )
        self.assertEqual(
            cflags,
            ["-O2", "-fno-exceptions", "-Wno-unsequenced-volatile"],
        )

    def test_gn_run_binary_sanitizer_resolves_tool_and_copy_inputs(self):
        android_tc = "//build/toolchain/android:android_clang_arm64"
        host_tc = "//build/toolchain/linux:clang_x64"
        tld_label = f"//net/tools/tld_cleanup:tld_cleanup({host_tc})"
        copy_icudata_label = f"//third_party/icu:copy_icudata({host_tc})"
        gn_desc = {
            "//net/base/registry_controlled_domains:generate_effective_tld_names_gperf": {
                "type": "action",
                "script": "//build/gn_run_binary.py",
                "toolchain": android_tc,
                "inputs": [
                    "//net/base/registry_controlled_domains/effective_tld_names.dat",
                    "//out/Release/clang_x64/icudtl.dat",
                    "//out/Release/clang_x64/tld_cleanup",
                ],
                "outputs": [
                    "//out/Release/gen/net/base/registry_controlled_domains/effective_tld_names.gperf",
                ],
                "args": [
                    "clang_x64/tld_cleanup",
                    "--icu-data-file=clang_x64/icudtl.dat",
                    "../../net/base/registry_controlled_domains/effective_tld_names.dat",
                    "gen/net/base/registry_controlled_domains/effective_tld_names.gperf",
                ],
                "deps": [tld_label],
            },
            tld_label: {
                "type": "executable",
                "toolchain": host_tc,
                "sources": ["//net/tools/tld_cleanup/tld_cleanup.cc"],
                "deps": [copy_icudata_label],
            },
            copy_icudata_label: {
                "type": "copy",
                "toolchain": host_tc,
                "sources": ["//third_party/icu/common/icudtl.dat"],
                "outputs": ["//out/Release/clang_x64/icudtl.dat"],
                "deps": [],
            },
        }
        gn = gn_utils.GnParser({}, {})
        target_label = "//net/base/registry_controlled_domains:generate_effective_tld_names_gperf"
        gn.parse_gn_desc(gn_desc, target_label, is_test_target=False)
        gn.parse_gn_desc(gn_desc, target_label, is_test_target=True)
        gn.propagate_properties()

        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        bp = gen_android_bp.soong_ast.Blueprint()

        for is_test, suffix in ((False, ""), (True, "__testing")):
            (mod,) = gen_android_bp.translators.create_modules_from_target(
                bp,
                gn,
                target_label + suffix,
                parent_gn_type=None,
                is_test_target=is_test,
                context=ctx,
            )
            expected_tool = (
                "tot_cronet_net_tools_tld_cleanup_tld_cleanup"
                f"__toolchain_clang{suffix}"
            )
            self.assertEqual(mod.tools, {expected_tool})
            self.assertEqual(
                mod.tool_files,
                {
                    "build/gn_run_binary.py",
                    "net/base/registry_controlled_domains/effective_tld_names.dat",
                    "third_party/icu/common/icudtl.dat",
                },
            )
            self.assertEqual(mod.genrule_headers, set())
            self.assertEqual(
                mod.cmd,
                [
                    "mkdir -p $(genDir)/net/base/registry_controlled_domains && ",
                    f"'$(location {expected_tool})'",
                    "'--icu-data-file=$(location third_party/icu/common/icudtl.dat)'",
                    "'$(location net/base/registry_controlled_domains/effective_tld_names.dat)'",
                    "'$(location net/base/registry_controlled_domains/effective_tld_names.gperf)'",
                ],
            )

    def test_make_dafsa_sanitizer_consumes_generated_gperf_dep(self):
        android_tc = "//build/toolchain/android:android_clang_arm64"
        host_tc = "//build/toolchain/linux:clang_x64"
        tld_label = f"//net/tools/tld_cleanup:tld_cleanup({host_tc})"
        gperf_label = "//net/base/registry_controlled_domains:generate_effective_tld_names_gperf"
        dafsa_gen_label = "//net/base/registry_controlled_domains:generate_effective_tld_names_reversed_dafsa"
        dafsa_src_label = "//net/base/registry_controlled_domains:generate_effective_tld_names_unittest1_reversed_dafsa"
        gn_desc = {
            "//net:net": {
                "type": "static_library",
                "toolchain": android_tc,
                "sources": [
                    "//net/base/registry_controlled_domains/registry_controlled_domain.cc"
                ],
                "deps": [dafsa_gen_label, dafsa_src_label],
            },
            dafsa_gen_label: {
                "type": "action",
                "script": "//net/tools/dafsa/make_dafsa.py",
                "toolchain": android_tc,
                "sources": [
                    "//out/Release/gen/net/base/registry_controlled_domains/effective_tld_names.gperf",
                ],
                "outputs": [
                    "//out/Release/gen/net/base/registry_controlled_domains/effective_tld_names-reversed-inc.cc",
                ],
                "args": [
                    "--reverse",
                    "--namespace=net::registry_controlled_domains",
                    "gen/net/base/registry_controlled_domains/effective_tld_names.gperf",
                    "gen/net/base/registry_controlled_domains/effective_tld_names-reversed-inc.cc",
                ],
                "deps": [gperf_label],
            },
            dafsa_src_label: {
                "type": "action",
                "script": "//net/tools/dafsa/make_dafsa.py",
                "toolchain": android_tc,
                "sources": [
                    "//net/base/registry_controlled_domains/effective_tld_names_unittest1.gperf",
                ],
                "outputs": [
                    "//out/Release/gen/net/base/registry_controlled_domains/effective_tld_names_unittest1-reversed-inc.cc",
                ],
                "args": [
                    "--reverse",
                    "--namespace=net::test1",
                    "../../net/base/registry_controlled_domains/effective_tld_names_unittest1.gperf",
                    "gen/net/base/registry_controlled_domains/effective_tld_names_unittest1-reversed-inc.cc",
                ],
                "deps": [],
            },
            gperf_label: {
                "type": "action",
                "script": "//build/gn_run_binary.py",
                "toolchain": android_tc,
                "inputs": [
                    "//net/base/registry_controlled_domains/effective_tld_names.dat",
                    "//out/Release/clang_x64/tld_cleanup",
                ],
                "outputs": [
                    "//out/Release/gen/net/base/registry_controlled_domains/effective_tld_names.gperf",
                ],
                "args": [
                    "clang_x64/tld_cleanup",
                    "../../net/base/registry_controlled_domains/effective_tld_names.dat",
                    "gen/net/base/registry_controlled_domains/effective_tld_names.gperf",
                ],
                "deps": [tld_label],
            },
            tld_label: {
                "type": "executable",
                "toolchain": host_tc,
                "sources": ["//net/tools/tld_cleanup/tld_cleanup.cc"],
                "deps": [],
            },
        }
        gn = gn_utils.GnParser({}, {})
        gn.parse_gn_desc(gn_desc, "//net:net")
        gn.propagate_properties()

        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        bp = gen_android_bp.soong_ast.Blueprint()
        (net_mod,) = gen_android_bp.translators.create_modules_from_target(
            bp,
            gn,
            "//net:net",
            parent_gn_type=None,
            is_test_target=False,
            context=ctx,
        )

        gperf_mod_name = "tot_cronet_net_base_registry_controlled_domains_generate_effective_tld_names_gperf"
        dafsa_gen_mod_name = "tot_cronet_net_base_registry_controlled_domains_generate_effective_tld_names_reversed_dafsa"
        dafsa_src_mod_name = "tot_cronet_net_base_registry_controlled_domains_generate_effective_tld_names_unittest1_reversed_dafsa"

        dafsa_gen_mod = bp.modules[dafsa_gen_mod_name]
        self.assertEqual(dafsa_gen_mod.srcs, {f":{gperf_mod_name}"})
        self.assertEqual(
            dafsa_gen_mod.tool_files, {"net/tools/dafsa/make_dafsa.py"}
        )
        self.assertIn(f"'$(location :{gperf_mod_name})'", dafsa_gen_mod.cmd)
        self.assertIn(
            "'$(genDir)/net/base/registry_controlled_domains/effective_tld_names-reversed-inc.cc'",
            dafsa_gen_mod.cmd,
        )
        self.assertEqual(dafsa_gen_mod.genrule_headers, {dafsa_gen_mod_name})
        self.assertEqual(
            net_mod.generated_headers, {dafsa_gen_mod_name, dafsa_src_mod_name}
        )

        dafsa_src_mod = bp.modules[dafsa_src_mod_name]
        self.assertEqual(dafsa_src_mod.srcs, set())
        self.assertEqual(
            dafsa_src_mod.tool_files,
            {
                "net/base/registry_controlled_domains/effective_tld_names_unittest1.gperf",
                "net/tools/dafsa/make_dafsa.py",
            },
        )
        self.assertIn(
            "'$(location net/base/registry_controlled_domains/effective_tld_names_unittest1.gperf)'",
            dafsa_src_mod.cmd,
        )

    def test_crubit_module_ignores_non_crubit_cpp_and_replace_deps(self):
        # Graph under test:
        #   //base:base -> cpp_api -> rust_logger -> rust_logger_cxx_generated
        #     -> base_headers -> {boringssl, some_cc_lib, zlib (arm64 only)}
        #   cpp_api also depends on crubit_cpp_deps, dep_cpp_api, and
        #   some_shared_lib; rust_logger also depends on dep_rs.
        tc_arm64 = "//build/toolchain/android:android_clang_arm64"
        tc_x64 = "//build/toolchain/android:android_clang_x64"
        crubit_cpp_deps = (
            "//build/rust/crubit:cpp_api_from_rust_bindings_cpp_deps"
        )

        def make_desc(tc, extra_base_header_deps):
            def cc_target(target_type, source, deps=()):
                return {
                    "type": target_type,
                    "toolchain": tc,
                    "sources": [source],
                    "deps": list(deps),
                }

            def rust_target(crate_name, root, deps=()):
                return {
                    "type": "rust_library",
                    "toolchain": tc,
                    "crate_name": crate_name,
                    "crate_root": root,
                    "sources": [root],
                    "rustenv": ["CARGO_PKG_VERSION=0.1.0"],
                    "deps": list(deps),
                }

            return {
                "//base:base": cc_target(
                    "static_library",
                    "//base/logging.cc",
                    ["//base/logging/rust_logger:cpp_api"],
                ),
                "//base/logging/rust_logger:cpp_api": {
                    "type": "source_set",
                    "toolchain": tc,
                    "metadata": {
                        "crate_header": [
                            "base/logging/rust_logger/rust_logger.h"
                        ],
                        "crate_namespace": ["logging::internal"],
                        "rust_target": [
                            "//base/logging/rust_logger:rust_logger"
                        ],
                    },
                    "deps": [
                        "//base/logging/rust_logger:cpp_api_crubit_action",
                        "//base/logging/rust_logger:cpp_api_crubit_impl",
                        crubit_cpp_deps,
                        "//foo:dep_cpp_api",
                        "//zz:some_shared_lib",
                    ],
                },
                "//base/logging/rust_logger:rust_logger": rust_target(
                    "rust_logger",
                    "//base/logging/rust_logger/lib.rs",
                    [
                        "//base/logging/rust_logger:rust_logger_cxx_generated",
                        "//foo:dep_rs",
                    ],
                ),
                "//base/logging/rust_logger:rust_logger_cxx_generated": (
                    cc_target(
                        "static_library",
                        "//base/logging/rust_logger/print.cc",
                        ["//base:base_headers"],
                    )
                ),
                "//base:base_headers": cc_target(
                    "source_set",
                    "//base/logging.h",
                    [
                        "//foo:some_cc_lib",
                        "//third_party/boringssl:boringssl",
                        *extra_base_header_deps,
                    ],
                ),
                "//third_party/boringssl:boringssl": cc_target(
                    "static_library",
                    "//third_party/boringssl/src/crypto/crypto.c",
                ),
                "//third_party/zlib:zlib": cc_target(
                    "static_library", "//third_party/zlib/adler32.c"
                ),
                "//foo:some_cc_lib": cc_target(
                    "static_library", "//foo/some.cc"
                ),
                "//zz:some_shared_lib": cc_target(
                    "shared_library", "//zz/shared.cc"
                ),
                "//foo:dep_rs": rust_target("dep_rs", "//foo/dep.rs"),
                "//foo:dep_cpp_api": {
                    "type": "source_set",
                    "toolchain": tc,
                    "metadata": {
                        "crate_header": ["foo/dep_rs.h"],
                        "rust_target": ["//foo:dep_rs"],
                    },
                    "deps": [],
                },
                crubit_cpp_deps: {
                    "type": "group",
                    "toolchain": tc,
                    "deps": [],
                },
                gn_utils.CRUBIT_REPRESENTATIVE_SOURCE_SET: {
                    "type": "source_set",
                    "toolchain": tc,
                    "cflags": [],
                    "cflags_cc": [],
                    "defines": [],
                    "include_dirs": [],
                    "deps": [],
                },
            }

        gn = gn_utils.GnParser(
            gen_android_bp.translation_config.builtin_deps, {}
        )
        # Put //third_party/zlib:zlib only on arm64 so we cover both `common`
        # (boringssl) and arch-specific (`android_arm64`, zlib) paths.
        gn.parse_gn_desc(
            make_desc(tc_arm64, ["//third_party/zlib:zlib"]), "//base:base"
        )
        gn.parse_gn_desc(make_desc(tc_x64, []), "//base:base")
        gn.propagate_properties()

        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        bp = gen_android_bp.soong_ast.Blueprint()
        (base_mod,) = gen_android_bp.translators.create_modules_from_target(
            bp, gn, "//base:base", None, False, ctx
        )

        def module_for(gn_target):
            matches = [
                m for m in bp.modules.values() if m.gn_target == gn_target
            ]
            self.assertEqual(len(matches), 1, gn_target)
            return matches[0]

        crubit_mod = module_for("//base/logging/rust_logger:cpp_api")
        self.assertEqual(crubit_mod.type, "crubit_cpp_from_rust")
        self.assertEqual(
            crubit_mod.rust_library,
            module_for("//base/logging/rust_logger:rust_logger").name,
        )
        self.assertEqual(
            crubit_mod.rustlibs,
            {
                module_for("//foo:dep_rs").name,
                module_for("//foo:dep_cpp_api").name,
            },
        )
        self.assertEqual(
            crubit_mod.static_libs,
            {module_for(gn_utils.CRUBIT_CPP_SUPPORT_TARGET).name},
        )
        for arch_target in crubit_mod.target.values():
            self.assertEqual(arch_target.rustlibs, set())
            self.assertEqual(arch_target.static_libs, set())
            self.assertFalse(hasattr(arch_target, "shared_libs"))

        # Downstream C++ targets must still receive the bubbled C++ deps.
        self.assertIn(crubit_mod.name, base_mod.static_libs)
        self.assertIn(f"{ctx.module_prefix}ssl_and_pki", base_mod.static_libs)
        self.assertIn(
            f"{ctx.module_prefix}libcrypto_unstripped", base_mod.shared_libs
        )
        self.assertIn("libz", base_mod.target["android_arm64"].shared_libs)

    def test_jni_undefined_glob_ldflag_ignored(self):
        self.assertFalse(
            gen_android_bp.translators._is_allowed_ldflag(
                "-Wl,--undefined-glob=Java_*"
            )
        )

    def test_generate_expired_histograms_array_sanitizer(self):
        android_tc = "//build/toolchain/android:android_clang_arm64"
        label = "//components/cronet/android:cronet_expired_histograms_array"
        gn_desc = {
            label: {
                "type": "action",
                "script": "//tools/metrics/histograms/generate_expired_histograms_array.py",
                "toolchain": android_tc,
                "inputs": [
                    "//chrome/MAJOR_BRANCH_DATE",
                    "//chrome/VERSION",
                    "//tools/metrics/histograms/metadata/net/histograms.xml",
                    "//tools/metrics/histograms/setup_modules.py",
                    "//tools/metrics/histograms/variants.xml",
                ],
                "outputs": [
                    "//out/Release/gen/components/cronet/android/cronet_expired_histograms_array.h",
                ],
                "args": [
                    "-ncronet",
                    "--subset",
                    "-ogen",
                    "-Hcomponents/cronet/android/cronet_expired_histograms_array.h",
                    "-d../../chrome/MAJOR_BRANCH_DATE",
                    "-m../../chrome/VERSION",
                    "../../tools/metrics/histograms/metadata/net/histograms.xml",
                    "../../tools/metrics/histograms/variants.xml",
                ],
                "deps": [],
            },
        }
        gn = gn_utils.GnParser({}, {})
        gn.parse_gn_desc(gn_desc, label)
        gn.propagate_properties()

        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        bp = gen_android_bp.soong_ast.Blueprint()
        (mod,) = gen_android_bp.translators.create_modules_from_target(
            bp,
            gn,
            label,
            parent_gn_type=None,
            is_test_target=False,
            context=ctx,
        )
        self.assertEqual(mod.type, "cc_genrule")
        self.assertEqual(
            mod.out,
            {"components/cronet/android/cronet_expired_histograms_array.h"},
        )
        self.assertEqual(mod.genrule_headers, {mod.name})
        self.assertEqual(mod.genrule_srcs, set())
        self.assertEqual(mod.srcs, set())
        self.assertEqual(
            mod.tool_files,
            {
                "chrome/MAJOR_BRANCH_DATE",
                "chrome/VERSION",
                "tools/metrics/histograms/generate_expired_histograms_array.py",
                "tools/metrics/histograms/metadata/net/histograms.xml",
                "tools/metrics/histograms/setup_modules.py",
                "tools/metrics/histograms/variants.xml",
            },
        )
        self.assertEqual(
            mod.cmd,
            [
                "mkdir -p $(genDir)/components/cronet/android && ",
                "$(location tools/metrics/histograms/generate_expired_histograms_array.py)",
                "-ncronet",
                "--subset",
                "'-o$(genDir)'",
                "-Hcomponents/cronet/android/cronet_expired_histograms_array.h",
                "'-d$(location chrome/MAJOR_BRANCH_DATE)'",
                "'-m$(location chrome/VERSION)'",
                "'$(location tools/metrics/histograms/metadata/net/histograms.xml)'",
                "'$(location tools/metrics/histograms/variants.xml)'",
            ],
        )

        # Also verify separated -o and --output_dir / -d / -m flag forms.
        for out_args in (["-o", "gen"], ["--output_dir", "gen"]):
            sep_target = gn_utils.GnParser.Target(label, "action")
            sep_target.script = "//tools/metrics/histograms/generate_expired_histograms_array.py"
            sep_target.common.outputs.add(
                "components/cronet/android/cronet_expired_histograms_array.h"
            )
            sep_target.common.args = [
                *out_args,
                "-d",
                "../../chrome/MAJOR_BRANCH_DATE",
                "-m",
                "../../chrome/VERSION",
                "../../tools/metrics/histograms/variants.xml",
            ]
            sanitizer = gen_android_bp.translators.action_sanitizers.GenerateExpiredHistogramsArraySanitizer(
                sep_target, None, ctx
            )
            sanitizer.sanitize()
            self.assertEqual(
                sanitizer.args.get_args(),
                [
                    out_args[0],
                    "$(genDir)",
                    "-d",
                    "$(location chrome/MAJOR_BRANCH_DATE)",
                    "-m",
                    "$(location chrome/VERSION)",
                    "$(location tools/metrics/histograms/variants.xml)",
                ],
            )

    def test_aosp_address_sorter_translation(self):
        self.assertTrue(
            gn_utils.is_aosp_address_sorter_target("//net:aosp_address_sorter")
        )
        self.assertTrue(
            gn_utils.is_aosp_address_sorter_target(
                "//net:aosp_address_sorter__testing"
            )
        )
        self.assertFalse(
            gn_utils.is_aosp_address_sorter_target(
                "//net:aosp_address_sorter_extra"
            )
        )

        def _make_gn_desc(toolchain, arch_cflags):
            common_cflags = [
                "-nostdinc++",
                "-isystem../../third_party/libc++/src/include",
            ]
            common_cflags_cc = ["-std=c++23"]
            common_defines = [
                "_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE",
            ]
            common_include_dirs = ["//buildtools/third_party/libc++/"]
            return {
                "//components/cronet/android:cronet": {
                    "type": "shared_library",
                    "toolchain": toolchain,
                    "sources": ["//components/cronet/android/cronet.cc"],
                    "cflags": common_cflags + arch_cflags,
                    "cflags_cc": common_cflags_cc,
                    "defines": common_defines,
                    "include_dirs": common_include_dirs,
                    "deps": ["//net:net"],
                },
                "//net:net": {
                    "type": "static_library",
                    "toolchain": toolchain,
                    "sources": ["//net/android/network_library.cc"],
                    "cflags": common_cflags + arch_cflags,
                    "cflags_cc": common_cflags_cc,
                    "defines": common_defines,
                    "include_dirs": common_include_dirs,
                    "deps": ["//net:aosp_address_sorter"],
                },
                "//net:aosp_address_sorter": {
                    "type": "source_set",
                    "toolchain": toolchain,
                    "sources": [],
                    "cflags": common_cflags + arch_cflags,
                    "cflags_cc": common_cflags_cc,
                    "defines": common_defines,
                    "include_dirs": common_include_dirs,
                    "deps": [],
                },
            }

        gn_desc_arm64 = _make_gn_desc(
            "//build/toolchain/android:android_clang_arm64",
            ["-fexperimental-relative-c++-abi-vtables"],
        )
        gn_desc_x64 = _make_gn_desc(
            "//build/toolchain/android:android_clang_x64",
            [],
        )

        gn = gn_utils.GnParser({}, {})
        for gn_desc in (gn_desc_arm64, gn_desc_x64):
            gn.parse_gn_desc(
                gn_desc,
                "//components/cronet/android:cronet",
                is_test_target=False,
            )
            gn.parse_gn_desc(
                gn_desc,
                "//components/cronet/android:cronet",
                is_test_target=True,
            )
        gn.propagate_properties()
        for target in gn.all_targets.values():
            target.finalize()

        ctx = gen_android_bp.translation_context.TranslationContext("tot")
        bp = gen_android_bp.soong_ast.Blueprint()
        gen_android_bp.translators.create_modules_from_target(
            bp,
            gn,
            "//components/cronet/android:cronet",
            parent_gn_type=None,
            is_test_target=False,
            context=ctx,
        )
        gen_android_bp.translators.create_modules_from_target(
            bp,
            gn,
            "//components/cronet/android:cronet__testing",
            parent_gn_type=None,
            is_test_target=True,
            context=ctx,
        )

        final_bps = gen_android_bp._break_down_blueprint(bp)
        self.assertIn("net", final_bps)

        for suffix in ("", "__testing"):
            sorter_name = f"tot_cronet_net_aosp_address_sorter{suffix}"
            net_name = f"tot_cronet_net_net{suffix}"
            cronet_name = f"tot_cronet_components_cronet_android_cronet{suffix}"

            self.assertIn(sorter_name, final_bps["net"].modules)
            sorter_mod = final_bps["net"].modules[sorter_name]
            self.assertEqual(sorter_mod.type, "cc_library_static")
            self.assertTrue(sorter_mod.has_input_files())
            self.assertEqual(
                sorter_mod.srcs, {":libresolv_address_sorter_srcs"}
            )
            self.assertEqual(
                sorter_mod.header_libs, {"libresolv_address_sorter_headers"}
            )
            self.assertEqual(sorter_mod.cpp_std, "c++23")
            self.assertEqual(sorter_mod.defaults, {"tot_cronet_cc_defaults"})
            self.assertFalse(sorter_mod.host_supported)
            self.assertTrue(sorter_mod.device_supported)
            self.assertIn("-U_LIBCPP_HARDENING_MODE", sorter_mod.cflags)
            self.assertIn(
                "-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE",
                sorter_mod.cflags,
            )
            self.assertIn(
                "-fexperimental-relative-c++-abi-vtables",
                sorter_mod.target["android_arm64"].cflags,
            )
            self.assertNotIn(
                "-fexperimental-relative-c++-abi-vtables",
                sorter_mod.target["android_x86_64"].cflags,
            )
            self.assertIn(
                "external/cronet/tot/third_party/libc++/src/include",
                sorter_mod.target["android_arm64"].include_dirs,
            )
            self.assertIn(
                "external/cronet/tot/third_party/libc++/src/include",
                sorter_mod.target["android_x86_64"].include_dirs,
            )
            self.assertIn(
                "external/cronet/tot/buildtools/third_party/libc++/",
                sorter_mod.include_dirs,
            )

            net_mod = final_bps["net"].modules[net_name]
            self.assertIn(
                "libresolv_address_sorter_headers", net_mod.header_libs
            )

            cronet_mod = final_bps["components/cronet/android"].modules[
                cronet_name
            ]
            self.assertIn(sorter_name, cronet_mod.whole_static_libs)

        rendered_net_bp = "\n".join(final_bps["net"].to_string())
        self.assertIn(
            'name: "tot_cronet_net_aosp_address_sorter"', rendered_net_bp
        )
        self.assertIn('":libresolv_address_sorter_srcs"', rendered_net_bp)
        self.assertIn('"libresolv_address_sorter_headers"', rendered_net_bp)

        with tempfile.TemporaryDirectory() as tmp_dir:
            with unittest.mock.patch.object(
                gen_android_bp, "REPOSITORY_ROOT", tmp_dir
            ):
                generated_paths = set(
                    gen_android_bp.extract_copybara_paths(
                        gn, bp, final_bps, ctx
                    )
                )
        self.assertNotIn(":libresolv_address_sorter_srcs", generated_paths)
        self.assertIn("net/Android.bp", generated_paths)


if __name__ == '__main__':
    # This allows you to run the file directly
    unittest.main()
