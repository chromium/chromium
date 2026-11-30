#!/usr/bin/env python3
# Copyright 2018 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import sys
import unittest
import zipfile

sys.path.insert(
    0, os.path.abspath(os.path.join(os.path.dirname(__file__), os.pardir))
)
import compile_resources  # noqa: E402
import dist_aar  # noqa: E402
import prepare_resources  # noqa: E402
from util import build_utils  # noqa: E402
from util import resource_utils  # noqa: E402
from util import resources_parser  # noqa: E402


# Extracted from one generated Chromium R.txt file, with string resource
# names shuffled randomly.
_TEST_R_TXT = r'''int anim abc_fade_in 0x7f050000
int anim abc_fade_out 0x7f050001
int anim abc_grow_fade_in_from_bottom 0x7f050002
int array DefaultCookiesSettingEntries 0x7f120002
int array DefaultCookiesSettingValues 0x7f120003
int array DefaultGeolocationSettingEntries 0x7f120004
int attr actionBarDivider 0x7f0100e7
int attr actionBarStyle 0x7f0100e2
int string AllowedDomainsForAppsDesc 0x7f0c0105
int string AlternateErrorPagesEnabledDesc 0x7f0c0107
int string AuthAndroidNegotiateAccountTypeDesc 0x7f0c0109
int string AllowedDomainsForAppsTitle 0x7f0c0104
int string AlternateErrorPagesEnabledTitle 0x7f0c0106
int[] styleable SnackbarLayout { 0x0101011f, 0x7f010076, 0x7f0100ba }
int styleable SnackbarLayout_android_maxWidth 0
int styleable SnackbarLayout_elevation 2
'''

def _CreateTestFile(tmp_dir, file_name, file_data):
    file_path = os.path.join(tmp_dir, file_name)
    with open(file_path, 'wt', encoding='utf-8') as f:
        f.write(file_data)
    return file_path


class ResourceUtilsTest(unittest.TestCase):
    def test_IsAndroidLocaleQualifier(self):
        good_locales = [
            'en',
            'en-rUS',
            'fil',
            'fil-rPH',
            'iw',
            'iw-rIL',
            'b+en',
            'b+en+US',
            'b+ja+Latn',
            'b+ja+JP+Latn',
            'b+cmn+Hant-TW',
        ]
        bad_locales = [
            'e',
            'english',
            'en-US',
            'en_US',
            'en-rus',
            'b+e',
            'b+english',
            'b+ja+',
        ]
        for locale in good_locales:
            self.assertTrue(
                resource_utils.IsAndroidLocaleQualifier(locale),
                msg="'%s' should be a good locale!" % locale,
            )

        for locale in bad_locales:
            self.assertFalse(
                resource_utils.IsAndroidLocaleQualifier(locale),
                msg="'%s' should be a bad locale!" % locale,
            )

    def test_ToAndroidLocaleName(self):
        _TEST_CHROMIUM_TO_ANDROID_LOCALE_MAP = {
            'en': 'en',
            'en-US': 'en-rUS',
            'en-FOO': 'en-rFOO',
            'fil': 'tl',
            'tl': 'tl',
            'he': 'iw',
            'he-IL': 'iw-rIL',
            'id': 'in',
            'id-BAR': 'in-rBAR',
            'nb': 'nb',
            'yi': 'ji',
        }
        for (
            chromium_locale,
            android_locale,
        ) in _TEST_CHROMIUM_TO_ANDROID_LOCALE_MAP.items():
            result = resource_utils.ToAndroidLocaleName(chromium_locale)
            self.assertEqual(result, android_locale)

    def test_ToChromiumLocaleName(self):
        _TEST_ANDROID_TO_CHROMIUM_LOCALE_MAP = {
            'foo': 'foo',
            'foo-rBAR': 'foo-BAR',
            'b+lll': 'lll',
            'b+ll+Extra': 'll',
            'b+ll+RR': 'll-RR',
            'b+lll+RR+Extra': 'lll-RR',
            'b+ll+RRR+Extra': 'll-RRR',
            'b+ll+Ssss': 'll-Ssss',
            'b+ll+Ssss+Extra': 'll-Ssss',
            'b+ll+Ssss+RR': 'll-Ssss-RR',
            'b+ll+Ssss+RRR': 'll-Ssss-RRR',
            'b+ll+Ssss+RRR+Extra': 'll-Ssss-RRR',
            'b+ll+Whatever': 'll',
            'en': 'en',
            'en-rUS': 'en-US',
            'en-US': None,
            'en-FOO': None,
            'en-rFOO': 'en-FOO',
            'es-rES': 'es-ES',
            'es-rUS': 'es-419',
            'tl': 'fil',
            'fil': 'fil',
            'iw': 'he',
            'iw-rIL': 'he-IL',
            'b+iw+IL': 'he-IL',
            'in': 'id',
            'in-rBAR': 'id-BAR',
            'id-rBAR': 'id-BAR',
            'nb': 'nb',
            'no': 'nb',  # http://crbug.com/920960
        }
        for (
            android_locale,
            chromium_locale,
        ) in _TEST_ANDROID_TO_CHROMIUM_LOCALE_MAP.items():
            result = resource_utils.ToChromiumLocaleName(android_locale)
            self.assertEqual(result, chromium_locale)

    def test_FindLocaleInStringResourceFilePath(self):
        self.assertEqual(
            None,
            resource_utils.FindLocaleInStringResourceFilePath(
                'res/values/whatever.xml'
            ),
        )
        self.assertEqual(
            'foo',
            resource_utils.FindLocaleInStringResourceFilePath(
                'res/values-foo/whatever.xml'
            ),
        )
        self.assertEqual(
            'foo-rBAR',
            resource_utils.FindLocaleInStringResourceFilePath(
                'res/values-foo-rBAR/whatever.xml'
            ),
        )
        self.assertEqual(
            None,
            resource_utils.FindLocaleInStringResourceFilePath(
                'res/values-foo/ignore-subdirs/whatever.xml'
            ),
        )

    def test_FindLocaleInStringResourceFilePath_GrammaticalGender(self):
        _TEST_PATH_TO_LOCALE_MAP = {
            'res/values-fr-MASCULINE/whatever.xml': 'fr',
            'res/values-fr-feminine/whatever.xml': 'fr',
            'res/values-pt-rBR-NEUTER/whatever.xml': 'pt-rBR',
            'res/values-b+sr+Latn-FEMININE/whatever.xml': 'b+sr+Latn',
            # A gender qualifier without a locale is not localized.
            'res/values-masculine/whatever.xml': None,
            'res/values-MASCULINE/whatever.xml': None,
            # Unknown trailing qualifiers are still not treated as locales.
            'res/values-fr-OTHER/whatever.xml': None,
        }
        for path, locale in _TEST_PATH_TO_LOCALE_MAP.items():
            self.assertEqual(
                locale,
                resource_utils.FindLocaleInStringResourceFilePath(path),
                msg=path,
            )

    def test_FindLocaleAndGenderInStringResourceFilePath(self):
        _TEST_PATH_TO_LOCALE_AND_GENDER_MAP = {
            'res/values/whatever.xml': (None, None),
            'res/values-fr/whatever.xml': ('fr', None),
            'res/values-fr-MASCULINE/whatever.xml': ('fr', 'MASCULINE'),
            'res/values-fr-feminine/whatever.xml': ('fr', 'feminine'),
            'res/values-b+sr+Latn-NEUTER/whatever.xml': ('b+sr+Latn', 'NEUTER'),
            'res/values-masculine/whatever.xml': (None, None),
        }
        for path, expected in _TEST_PATH_TO_LOCALE_AND_GENDER_MAP.items():
            self.assertEqual(
                expected,
                resource_utils.FindLocaleAndGenderInStringResourceFilePath(
                    path
                ),
                msg=path,
            )

    def test_RenderRJavaSource(self):
        rjava_build_options = resource_utils.RJavaBuildOptions()
        result = resource_utils._RenderRJavaSource(
            'org.chromium.test',
            'gen.base_module',
            rjava_build_options,
        )
        self.assertIn('package org.chromium.test;', result)
        self.assertIn(
            'public static final class anim extends\n'
            '            gen.base_module.R.anim {}',
            result,
        )
        self.assertNotIn('onResourcesLoaded', result)

        rjava_build_options.GenerateOnResourcesLoaded()
        result_with_loaded = resource_utils._RenderRJavaSource(
            'org.chromium.test',
            'gen.base_module',
            rjava_build_options,
        )
        self.assertIn(
            'public static void onResourcesLoaded(int packageId)',
            result_with_loaded,
        )

    def test_CreateRJavaFiles(self):
        with build_utils.TempDir() as tmp_dir:
            tmp_rtxt_file = _CreateTestFile(tmp_dir, 'test_R.txt', _TEST_R_TXT)
            srcjar_path = os.path.join(tmp_dir, 'test_R.srcjar')
            rjava_build_options = resource_utils.RJavaBuildOptions()
            resource_utils.CreateRJavaFiles(
                srcjar_path,
                srcjar_path,
                'org.chromium.test',
                tmp_rtxt_file,
                ['org.chromium.extra'],
                rjava_build_options,
                custom_root_package_name='test',
            )
            self.assertTrue(os.path.exists(srcjar_path))
            with zipfile.ZipFile(srcjar_path) as z:
                names = set(z.namelist())
                self.assertIn('gen/test_module/R.java', names)
                self.assertIn('org/chromium/test/R.java', names)
                self.assertIn('org/chromium/extra/R.java', names)

    def test_CreateRJavaFiles_DefaultPackageName(self):
        with build_utils.TempDir() as tmp_dir:
            tmp_rtxt_file = _CreateTestFile(tmp_dir, 'test_R.txt', _TEST_R_TXT)
            srcjar_path = os.path.join(tmp_dir, 'test_R.srcjar')
            rjava_build_options = resource_utils.RJavaBuildOptions()
            canonical_path = 'gen/base/module.srcjar'
            resource_utils.CreateRJavaFiles(
                srcjar_path,
                canonical_path,
                'org.chromium.test',
                tmp_rtxt_file,
                ['org.chromium.extra'],
                rjava_build_options,
            )
            self.assertTrue(os.path.exists(srcjar_path))
            with zipfile.ZipFile(srcjar_path) as z:
                names = set(z.namelist())
                self.assertIn('gen/_base/_module/srcjar/R.java', names)
                self.assertIn('org/chromium/test/R.java', names)
                self.assertIn('org/chromium/extra/R.java', names)

    def test_BuildContext_NoSrcjarDir(self):
        with resource_utils.BuildContext() as build:
            self.assertFalse(hasattr(build, 'srcjar_dir'))

    def test_RTxtGenerator_FromZip(self):
        with build_utils.TempDir() as tmp_dir:
            zip_path = os.path.join(tmp_dir, 'res.zip')
            rtxt_path = os.path.join(tmp_dir, 'R.txt')
            with zipfile.ZipFile(zip_path, 'w') as z:
                z.writestr(
                    'values/strings.xml',
                    '<resources><string name="hello">world</string>'
                    '</resources>',
                )
                z.writestr(
                    'values-mdpi/bools.xml',
                    '<resources><bool name="mdpi_bool">true</bool></resources>',
                )
                z.writestr(
                    'values-fr/strings.xml',
                    '<resources><string name="ignored_locale">bonjour</string>'
                    '</resources>',
                )
                z.writestr(
                    'layout/main.xml',
                    '<LinearLayout android:id="@+id/main_box" '
                    'xmlns:android='
                    '"http://schemas.android.com/apk/res/android"/>',
                )
                z.writestr('drawable-hdpi/icon.png', b'png')
            resources_parser.RTxtGenerator(res_zips=[zip_path]).WriteRTxtFile(
                rtxt_path
            )
            with open(rtxt_path, encoding='utf-8') as f:
                lines = f.read().splitlines()
            self.assertEqual(
                [
                    'int bool mdpi_bool 0x7f010001',
                    'int drawable icon 0x7f010001',
                    'int id main_box 0x7f010001',
                    'int layout main 0x7f010001',
                    'int string hello 0x7f010001',
                ],
                lines,
            )

    def test_OrigPathFromFlatName(self):
        self.assertEqual(
            'values/strings.xml',
            compile_resources._OrigPathFromFlatName('values_strings.arsc.flat'),
        )
        self.assertEqual(
            'values-en-rUS/0_strings.xml',
            compile_resources._OrigPathFromFlatName(
                'values-en-rUS_0_strings.arsc.flat'
            ),
        )
        self.assertEqual(
            'drawable-hdpi/btn_close',
            compile_resources._OrigPathFromFlatName(
                'drawable-hdpi_btn_close.flat'
            ),
        )
        self.assertEqual(
            'drawable-hdpi/popup_bg.9.png',
            compile_resources._OrigPathFromFlatName(
                'drawable-hdpi_popup_bg.9.png.flat'
            ),
        )
        self.assertEqual(
            'raw/foo.arsc',
            compile_resources._OrigPathFromFlatName('raw_foo.arsc.flat'),
        )

    def test_ShouldKeepResourceEntry_LocaleAllowlist(self):
        wanted_locales = compile_resources._ToAndroidLocales(
            ['fr', 'pt-BR', 'sr-Latn']
        )
        _TEST_ENTRY_TO_KEEP_MAP = {
            'values/strings.xml': True,
            'values-fr/strings.xml': True,
            'values-fr-MASCULINE/strings.xml': True,
            'values-fr-feminine/strings.xml': True,
            'values-pt-rBR-NEUTER/strings.xml': True,
            'values-b+sr+Latn/strings.xml': True,
            'values-b+sr+Latn-FEMININE/strings.xml': True,
            'values-de/strings.xml': False,
            'values-de-MASCULINE/strings.xml': False,
            'values-de-feminine/strings.xml': False,
            'values-pt-rPT-NEUTER/strings.xml': False,
        }
        for entry_name, keep in _TEST_ENTRY_TO_KEEP_MAP.items():
            self.assertEqual(
                keep,
                compile_resources._ShouldKeepResourceEntry(
                    'subdir', entry_name, lambda _: True, wanted_locales
                ),
                msg=entry_name,
            )

    def test_TransformArchivePath_RenamesLocales(self):
        _TEST_PATH_MAP = {
            'values-fil/strings.xml': 'values-tl/strings.xml',
            'values-fil-MASCULINE/strings.xml': (
                'values-tl-MASCULINE/strings.xml'
            ),
            'values-fil-feminine/strings.xml': 'values-tl-feminine/strings.xml',
            'values-he-NEUTER/strings.xml': 'values-iw-NEUTER/strings.xml',
            'values-no-FEMININE/strings.xml': 'values-nb-FEMININE/strings.xml',
            'values-b+en+US-MASCULINE/strings.xml': (
                'values-en-rUS-MASCULINE/strings.xml'
            ),
            # Already-canonical directories are left alone.
            'values-tl-MASCULINE/strings.xml': (
                'values-tl-MASCULINE/strings.xml'
            ),
            'values-fr-FEMININE/strings.xml': 'values-fr-FEMININE/strings.xml',
        }
        for src_path, dst_path in _TEST_PATH_MAP.items():
            existing_dirs = {os.path.dirname(src_path)}
            self.assertEqual(
                dst_path,
                prepare_resources._TransformArchivePath(
                    src_path, existing_dirs, {}
                ),
                msg=src_path,
            )

    def test_TransformArchivePath_GenderedTargetExists(self):
        # Like non-gendered directories, a gendered directory is not renamed
        # if the destination directory already exists.
        existing_dirs = {'values-no-FEMININE', 'values-nb-FEMININE'}
        self.assertEqual(
            'values-no-FEMININE/strings.xml',
            prepare_resources._TransformArchivePath(
                'values-no-FEMININE/strings.xml', existing_dirs, {}
            ),
        )

    def test_DistAarAddResources(self):
        with build_utils.TempDir() as tmp_dir:
            res1_values = os.path.join(tmp_dir, 'res1', 'values')
            res1_drawable = os.path.join(tmp_dir, 'res1', 'drawable-hdpi')
            res2_values = os.path.join(tmp_dir, 'res2', 'values')
            os.makedirs(res1_values)
            os.makedirs(res1_drawable)
            os.makedirs(res2_values)
            s1 = _CreateTestFile(res1_values, 'strings.xml', '<resources/>')
            s2 = _CreateTestFile(res2_values, 'strings.xml', '<resources/>')
            icon = _CreateTestFile(res1_drawable, 'icon.png', 'pngdata')
            sources_file = _CreateTestFile(
                tmp_dir,
                'target.res.sources',
                '\n'.join([s1, s2, icon]),
            )
            aar_path = os.path.join(tmp_dir, 'out.aar')
            with zipfile.ZipFile(aar_path, 'w') as z:
                extra_inputs = dist_aar._AddResources(
                    z, [sources_file], None, None
                )
            self.assertEqual([s1, s2, icon], extra_inputs)
            with zipfile.ZipFile(aar_path) as z:
                self.assertEqual(
                    sorted(
                        [
                            'res/drawable-hdpi/icon.png',
                            'res/values/strings_0.xml',
                            'res/values/strings_0_1.xml',
                        ]
                    ),
                    sorted(z.namelist()),
                )


if __name__ == '__main__':
    unittest.main()
