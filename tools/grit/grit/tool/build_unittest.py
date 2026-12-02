#!/usr/bin/env python3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

'''Unit tests for the 'grit build' tool.'''

import codecs
import io
import os
import re
import sys
import tempfile
import zipfile

if __name__ == '__main__':
  sys.path.append(os.path.join(os.path.dirname(__file__), '../..'))

import unittest

from grit import grd_reader
from grit import util
from grit.tool import build
import grit_info


ZIP_ENTRY_PATH_TRIMMED_RE = re.compile(r'^values-\w{2}/components_strings.xml$')


class BuildUnittest(unittest.TestCase):
  # IDs should not change based on allowlisting.
  # Android WebView currently relies on this.
  EXPECTED_ID_MAP = {
    'IDR_INCLUDE_ALLOWLISTED': 9369,
    'IDR_STRUCTURE_ALLOWLISTED': 8062,
    'IDR_STRUCTURE_IN_TRUE_IF_ALLOWLISTED': 8064,
    'IDS_MESSAGE_ALLOWLISTED': 20376,
  }

  def testFindTranslationsWithSubstitutions(self):
    # This is a regression test; we had a bug where GRIT would fail to find
    # messages with substitutions e.g. "Hello [IDS_USER]" where IDS_USER is
    # another <message>.
    output_dir = util.TempDir({})
    builder = build.RcBuilder()

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/substitute.grd')
        self.verbose = False
        self.extra_verbose = False

    builder.Run(DummyOpts(), ['-o', output_dir.GetPath()])
    output_dir.CleanUp()

  def testGenerateDepFileWithoutGenderSupport(self):
    self._testGenerateDepFileInternal(False)

  def testGenerateDepFileWithGenderSupport(self):
    self._testGenerateDepFileInternal(True)

  def _testGenerateDepFileInternal(self, translate_genders):
    output_dir = util.TempDir({})
    builder = build.RcBuilder()

    class DummyOpts:
      def __init__(self):
        self.input = os.path.relpath(
          util.PathFromRoot('grit/testdata/depfile.grd')
        )
        self.verbose = False
        self.extra_verbose = False

    expected_dep_file = output_dir.GetPath('substitute.grd.d')

    args = [
      '-o',
      output_dir.GetPath(),
      '--depdir',
      output_dir.GetPath(),
      '--depfile',
      expected_dep_file,
    ]
    if translate_genders:
      args.append('--translate-genders')

    builder.Run(DummyOpts(), args)

    self.assertTrue(os.path.isfile(expected_dep_file))
    with open(expected_dep_file) as f:
      line = f.readline()
      (dep_output_file, deps_string) = line.split(': ')
      deps = deps_string.split(' ')

      self.assertEqual("default_100_percent.pak", dep_output_file)
      self.assertEqual(
        deps,
        [
          os.path.relpath(
            util.PathFromRoot('grit/testdata/default_100_percent/a.png'),
            output_dir.GetPath(),
          ),
          os.path.relpath(
            util.PathFromRoot('grit/testdata/grit_part.grdp'),
            output_dir.GetPath(),
          ),
          os.path.relpath(
            util.PathFromRoot('grit/testdata/special_100_percent/a.png'),
            output_dir.GetPath(),
          ),
        ],
      )
    output_dir.CleanUp()

  def testGenerateDepFileWithResourceIds(self):
    output_dir = util.TempDir({})
    builder = build.RcBuilder()

    class DummyOpts:
      def __init__(self):
        self.input = os.path.relpath(
          util.PathFromRoot('grit/testdata/substitute_no_ids.grd')
        )
        self.verbose = False
        self.extra_verbose = False

    expected_dep_file = output_dir.GetPath('substitute_no_ids.grd.d')
    builder.Run(
      DummyOpts(),
      [
        '-f',
        util.PathFromRoot('grit/testdata/resource_ids'),
        '-o',
        output_dir.GetPath(),
        '--depdir',
        output_dir.GetPath(),
        '--depfile',
        expected_dep_file,
      ],
    )

    self.assertTrue(os.path.isfile(expected_dep_file))
    with open(expected_dep_file) as f:
      line = f.readline()
      (dep_output_file, deps_string) = line.split(': ')
      deps = deps_string.split(' ')

      self.assertEqual("resource.h", dep_output_file)
      self.assertEqual(2, len(deps))
      self.assertEqual(
        deps[0],
        os.path.relpath(
          util.PathFromRoot('grit/testdata/substitute.xmb'),
          output_dir.GetPath(),
        ),
      )
      self.assertEqual(
        deps[1],
        os.path.relpath(
          util.PathFromRoot('grit/testdata/resource_ids'), output_dir.GetPath()
        ),
      )
    output_dir.CleanUp()

  def testAssertOutputs(self):
    output_dir = util.TempDir({})

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/substitute.grd')
        self.verbose = False
        self.extra_verbose = False

    # Incomplete output file list should fail.
    builder_fail = build.RcBuilder()
    self.assertEqual(
      2,
      builder_fail.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-a',
          os.path.abspath(output_dir.GetPath('en_generated_resources.rc')),
        ],
      ),
    )

    # Complete output file list should succeed.
    builder_ok = build.RcBuilder()
    self.assertEqual(
      0,
      builder_ok.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-a',
          os.path.abspath(output_dir.GetPath('en_generated_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('sv_generated_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('resource.h')),
        ],
      ),
    )
    output_dir.CleanUp()

  def testAssertTemplateOutputs(self):
    output_dir = util.TempDir({})

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/substitute_tmpl.grd')
        self.verbose = False
        self.extra_verbose = False

    # Incomplete output file list should fail.
    builder_fail = build.RcBuilder()
    self.assertEqual(
      2,
      builder_fail.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-E',
          'name=foo',
          '-a',
          os.path.abspath(output_dir.GetPath('en_foo_resources.rc')),
        ],
      ),
    )

    # Complete output file list should succeed.
    builder_ok = build.RcBuilder()
    self.assertEqual(
      0,
      builder_ok.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-E',
          'name=foo',
          '-a',
          os.path.abspath(output_dir.GetPath('en_foo_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('sv_foo_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('resource.h')),
        ],
      ),
    )
    output_dir.CleanUp()

  def testAssertZippedAndroidOutputs(self):
    output_dir = util.TempDir({})

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/substitute_android.grd')
        self.verbose = False
        self.extra_verbose = False

    # Incomplete output file list (without zipping XMLs) should fail.
    builder_fail = build.RcBuilder()
    self.assertEqual(
      2,
      builder_fail.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-a',
          os.path.abspath(output_dir.GetPath('en_generated_resources.rc')),
        ],
      ),
    )

    # Complete output file list  (without zipping XMLs) should succeed.
    builder_ok = build.RcBuilder()
    self.assertEqual(
      0,
      builder_ok.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-a',
          os.path.abspath(output_dir.GetPath('en_generated_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('sv_generated_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('resource.h')),
          '-a',
          os.path.abspath(
            output_dir.GetPath('java/res/values-af/components_strings.xml')
          ),
          '-a',
          os.path.abspath(
            output_dir.GetPath('java/res/values-am/components_strings.xml')
          ),
          '-a',
          os.path.abspath(
            output_dir.GetPath('values-ar/components_strings.xml')
          ),
        ],
      ),
    )

    # Incomplete output file list (while zipping XMLs) should fail.
    builder_fail = build.RcBuilder()
    self.assertEqual(
      2,
      builder_fail.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-a',
          os.path.abspath(output_dir.GetPath('en_generated_resources.rc')),
          '--android-output-zip',
          os.path.abspath(output_dir.GetPath('android_resources.zip')),
        ],
      ),
    )

    # Complete output file list (while zipping XMLs) should succeed.
    builder_ok = build.RcBuilder()
    self.assertEqual(
      0,
      builder_ok.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-a',
          os.path.abspath(output_dir.GetPath('en_generated_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('sv_generated_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('resource.h')),
          '-a',
          os.path.abspath(output_dir.GetPath('android_resources.zip')),
          '--android-output-zip',
          os.path.abspath(output_dir.GetPath('android_resources.zip')),
        ],
      ),
    )

    # Complete output file list (while zipping XMLs) should succeed, even when
    # --android-output-zip is a relative path.
    builder_ok = build.RcBuilder()
    self.assertEqual(
      0,
      builder_ok.Run(
        DummyOpts(),
        [
          '-o',
          output_dir.GetPath(),
          '-a',
          os.path.abspath(output_dir.GetPath('en_generated_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('sv_generated_resources.rc')),
          '-a',
          os.path.abspath(output_dir.GetPath('resource.h')),
          '-a',
          os.path.abspath(output_dir.GetPath('android_resources.zip')),
          '--android-output-zip',
          os.path.relpath(output_dir.GetPath('android_resources.zip')),
        ],
      ),
    )

    output_dir.CleanUp()

  def testZippedAndroidOutputs(self):

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/substitute_android.grd')
        self.verbose = False
        self.extra_verbose = False

    # Don't supply a '--android-output-zip' path: each of the 3 xml outputs gets
    # its own file.
    output_dir = util.TempDir({})

    builder_ok = build.RcBuilder()
    builder_ok.Run(
      DummyOpts(),
      [
        '-o',
        output_dir.GetPath(),
      ],
    )

    self.assertTrue(
      os.path.exists(
        os.path.abspath(
          output_dir.GetPath('java/res/values-af/components_strings.xml')
        )
      )
    )
    self.assertTrue(
      os.path.exists(
        os.path.abspath(
          output_dir.GetPath('java/res/values-am/components_strings.xml')
        )
      )
    )
    self.assertTrue(
      os.path.exists(
        os.path.abspath(output_dir.GetPath('values-ar/components_strings.xml'))
      )
    )

    output_dir.CleanUp()

    def getZipPath():
      return os.path.abspath(output_dir.GetPath('android_resources.zip'))

    # Supply a '--android-output-zip' xml files don't exist, but zip file does.
    # Zip file has trimmed paths.
    output_dir = util.TempDir({})
    zip_path = getZipPath()

    builder_ok = build.RcBuilder()
    builder_ok.Run(
      DummyOpts(),
      ['-o', output_dir.GetPath(), '--android-output-zip', zip_path],
    )

    self.assertTrue(os.path.exists(zip_path))
    self.assertFalse(
      os.path.exists(
        os.path.abspath(
          output_dir.GetPath('java/res/values-af/components_strings.xml')
        )
      )
    )
    self.assertFalse(
      os.path.exists(
        os.path.abspath(
          output_dir.GetPath('java/res/values-am/components_strings.xml')
        )
      )
    )
    self.assertFalse(
      os.path.exists(
        os.path.abspath(output_dir.GetPath('values-ar/components_strings.xml'))
      )
    )

    with zipfile.ZipFile(zip_path, 'r') as zip_file:
      for info in zip_file.infolist():
        self.assertIsNotNone(ZIP_ENTRY_PATH_TRIMMED_RE.match(info.filename))
        self.assertEqual(info.date_time, (2001, 1, 1, 0, 0, 0))
        self.assertGreater(info.file_size, 0)

    output_dir.CleanUp()

  def testGetTempAndroidOutputPath(self):
    builder_ok = build.RcBuilder()
    builder_ok.android_output_tmp_dir = tempfile.TemporaryDirectory(
      ignore_cleanup_errors=True
    )

    # easy case: an absolute path will just get the root removed and be joined
    # to the tmp dir.
    self.assertEqual(
      builder_ok.GetTempAndroidOutputPath('/absolute/path.zip'),
      os.path.join(
        builder_ok.android_output_tmp_dir.name,
        os.path.join('absolute', 'path.zip'),
      ),
    )

    # relative paths are more complicated to test, because they depend on the
    # cwd. os.path.splitdrive() removes the drive from the path in a different
    # way from the GetTempAndroidOutputPath() implementation, so it should
    # verify the behaviour we want.
    #
    # Note: it would be better to use os.path.splitroot() here, but our vpython3
    # environment is currently too old for that function (it was added in 3.12).
    #
    # For example, assuming the cwd is 'C:/chromium/src/out/Debug',
    # |expected_abspath| should evaluate to
    # (f'{builder_ok.android_output_tmp_dir}/chromium/src/out/Debug/relative/'
    #   'path.zip').
    original_abspath = os.path.abspath(
      'relative/path.zip'
    )  # eg, 'C:/chromium/src/out/Debug/relative/path.zip'
    (_, tail) = os.path.splitdrive(
      original_abspath
    )  # eg, '/chromium/src/out/Debug/relative/path.zip'
    expected_abspath = os.path.join(
      builder_ok.android_output_tmp_dir.name, tail[1:]
    )
    self.assertEqual(
      builder_ok.GetTempAndroidOutputPath('relative/path.zip'), expected_abspath
    )

    # similar, but ensures that '..' elements work in relative paths.
    #
    # again assuming the cwd is '/chromium/src/out/Debug',
    # |expected_abspath| should evaluate to
    # f'{builder_ok.android_output_tmp_dir}/chromium/src/relative/path.zip'.
    #
    # eg, '/chromium/src/relative/path.zip' (derived from
    # 'chromium/src/out/Debug/../../relative/path.zip')
    original_abspath = os.path.abspath('../../relative/path.zip')
    (_, tail) = os.path.splitdrive(
      original_abspath
    )  # eg, '/chromium/src/relative/path.zip'
    expected_abspath = os.path.join(
      builder_ok.android_output_tmp_dir.name, tail[1:]
    )
    self.assertEqual(
      builder_ok.GetTempAndroidOutputPath('../../relative/path.zip'),
      expected_abspath,
    )

  def _verifyAllowlistedOutput(
    self, filename, allowlisted_ids, non_allowlisted_ids, encoding='utf8'
  ):
    self.assertTrue(os.path.exists(filename))
    allowlisted_ids_found = []
    non_allowlisted_ids_found = []
    with codecs.open(filename, encoding=encoding) as f:
      for line in f.readlines():
        for allowlisted_id in allowlisted_ids:
          if allowlisted_id in line:
            allowlisted_ids_found.append(allowlisted_id)
            if filename.endswith('.h'):
              numeric_id = int(line.split()[2])
              expected_numeric_id = self.EXPECTED_ID_MAP.get(allowlisted_id)
              self.assertEqual(
                expected_numeric_id,
                numeric_id,
                'Numeric ID for {} was {} should be {}'.format(
                  allowlisted_id, numeric_id, expected_numeric_id
                ),
              )
        for non_allowlisted_id in non_allowlisted_ids:
          if non_allowlisted_id in line:
            non_allowlisted_ids_found.append(non_allowlisted_id)
    self.longMessage = True
    self.assertEqual(
      allowlisted_ids,
      allowlisted_ids_found,
      '\nin file {}'.format(os.path.basename(filename)),
    )
    non_allowlisted_msg = 'Non-Allowlisted IDs {} found in {}'.format(
      non_allowlisted_ids_found, os.path.basename(filename)
    )
    self.assertFalse(non_allowlisted_ids_found, non_allowlisted_msg)

  def testAllowlistStrings(self):
    output_dir = util.TempDir({})
    builder = build.RcBuilder()

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/allowlist_strings.grd')
        self.verbose = False
        self.extra_verbose = False

    allowlist_file = util.PathFromRoot('grit/testdata/allowlist.txt')
    builder.Run(DummyOpts(), ['-o', output_dir.GetPath(), '-w', allowlist_file])
    header = output_dir.GetPath('allowlist_test_resources.h')
    rc = output_dir.GetPath('en_allowlist_test_strings.rc')

    allowlisted_ids = ['IDS_MESSAGE_ALLOWLISTED']
    non_allowlisted_ids = ['IDS_MESSAGE_NOT_ALLOWLISTED']
    self._verifyAllowlistedOutput(
      header,
      allowlisted_ids,
      non_allowlisted_ids,
    )
    self._verifyAllowlistedOutput(
      rc, allowlisted_ids, non_allowlisted_ids, encoding='utf16'
    )
    output_dir.CleanUp()

  def testAllowlistResourcesWithoutGenderSupport(self):
    self._testAllowlistResourcesInternal(False)

  def testAllowlistResourcesWithGenderSupport(self):
    self._testAllowlistResourcesInternal(True)

  def _testAllowlistResourcesInternal(self, translate_genders):
    output_dir = util.TempDir({})
    builder = build.RcBuilder()

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/allowlist_resources.grd')
        self.verbose = False
        self.extra_verbose = False

    allowlist_file = util.PathFromRoot('grit/testdata/allowlist.txt')

    args = ['-o', output_dir.GetPath(), '-w', allowlist_file]
    if translate_genders:
      args.append('--translate-genders')
    builder.Run(DummyOpts(), args)

    header = output_dir.GetPath('allowlist_test_resources.h')
    map_cc = output_dir.GetPath('allowlist_test_resources_map.cc')
    map_h = output_dir.GetPath('allowlist_test_resources_map.h')
    pak = output_dir.GetPath('allowlist_test_resources.pak')

    # Ensure the resource map header and .pak files exist, but don't verify
    # their content.
    self.assertTrue(os.path.exists(map_h))
    self.assertTrue(os.path.exists(pak))

    allowlisted_ids = [
      'IDR_STRUCTURE_ALLOWLISTED',
      'IDR_STRUCTURE_IN_TRUE_IF_ALLOWLISTED',
      'IDR_INCLUDE_ALLOWLISTED',
    ]
    non_allowlisted_ids = [
      'IDR_STRUCTURE_NOT_ALLOWLISTED',
      'IDR_STRUCTURE_IN_TRUE_IF_NOT_ALLOWLISTED',
      'IDR_STRUCTURE_IN_FALSE_IF_ALLOWLISTED',
      'IDR_STRUCTURE_IN_FALSE_IF_NOT_ALLOWLISTED',
      'IDR_INCLUDE_NOT_ALLOWLISTED',
    ]
    for output_file in (header, map_cc):
      self._verifyAllowlistedOutput(
        output_file,
        allowlisted_ids,
        non_allowlisted_ids,
      )
    output_dir.CleanUp()

  def testWriteOnlyNew(self):
    output_dir = util.TempDir({})
    builder = build.RcBuilder()

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/substitute.grd')
        self.verbose = False
        self.extra_verbose = False

    UNCHANGED = 10
    header = output_dir.GetPath('resource.h')

    builder.Run(DummyOpts(), ['-o', output_dir.GetPath()])
    self.assertTrue(os.path.exists(header))
    first_mtime = os.stat(header).st_mtime

    os.utime(header, (UNCHANGED, UNCHANGED))
    builder.Run(
      DummyOpts(), ['-o', output_dir.GetPath(), '--write-only-new', '0']
    )
    self.assertTrue(os.path.exists(header))
    second_mtime = os.stat(header).st_mtime

    os.utime(header, (UNCHANGED, UNCHANGED))
    builder.Run(
      DummyOpts(), ['-o', output_dir.GetPath(), '--write-only-new', '1']
    )
    self.assertTrue(os.path.exists(header))
    third_mtime = os.stat(header).st_mtime

    self.assertTrue(abs(second_mtime - UNCHANGED) > 5)
    self.assertTrue(abs(third_mtime - UNCHANGED) < 5)
    output_dir.CleanUp()

  def testGenerateDepFileWithDependOnStamp(self):
    output_dir = util.TempDir({})
    builder = build.RcBuilder()

    class DummyOpts:
      def __init__(self):
        self.input = os.path.relpath(
          util.PathFromRoot('grit/testdata/substitute.grd')
        )
        self.verbose = False
        self.extra_verbose = False

    expected_dep_file_name = 'substitute.grd.d'
    expected_stamp_file_name = expected_dep_file_name + '.stamp'
    expected_dep_file = output_dir.GetPath(expected_dep_file_name)
    expected_stamp_file = output_dir.GetPath(expected_stamp_file_name)
    if os.path.isfile(expected_stamp_file):
      os.remove(expected_stamp_file)
    builder.Run(
      DummyOpts(),
      [
        '-o',
        output_dir.GetPath(),
        '--depdir',
        output_dir.GetPath(),
        '--depfile',
        expected_dep_file,
        '--depend-on-stamp',
      ],
    )
    self.assertTrue(os.path.isfile(expected_stamp_file))
    first_mtime = os.stat(expected_stamp_file).st_mtime

    # Reset mtime to very old.
    OLDTIME = 10
    os.utime(expected_stamp_file, (OLDTIME, OLDTIME))

    builder.Run(
      DummyOpts(),
      [
        '-o',
        output_dir.GetPath(),
        '--depdir',
        output_dir.GetPath(),
        '--depfile',
        expected_dep_file,
        '--depend-on-stamp',
      ],
    )
    self.assertTrue(os.path.isfile(expected_stamp_file))
    second_mtime = os.stat(expected_stamp_file).st_mtime

    # Some OS have a 2s stat resolution window, so can't do a direct comparison.
    self.assertTrue((second_mtime - OLDTIME) > 5)
    self.assertTrue(abs(second_mtime - first_mtime) < 5)

    self.assertTrue(os.path.isfile(expected_dep_file))
    with open(expected_dep_file) as f:
      line = f.readline()
      (dep_output_file, deps_string) = line.split(': ')
      deps = deps_string.split(' ')

      self.assertEqual(expected_stamp_file_name, dep_output_file)
      self.assertEqual(
        deps,
        [
          os.path.relpath(
            util.PathFromRoot('grit/testdata/substitute.xmb'),
            output_dir.GetPath(),
          ),
        ],
      )
    output_dir.CleanUp()

  def testAssertInputFileList(self):
    output_dir = util.TempDir({})
    builder = build.RcBuilder()

    class DummyOpts:
      def __init__(self):
        self.input = util.PathFromRoot('grit/testdata/depfile.grd')
        self.verbose = False
        self.extra_verbose = False

    expected_inputs = [
      util.PathFromRoot('grit/testdata/depfile.grd'),
      util.PathFromRoot('grit/testdata/default_100_percent/a.png'),
      util.PathFromRoot('grit/testdata/grit_part.grdp'),
      util.PathFromRoot('grit/testdata/special_100_percent/a.png'),
    ]
    inputs_file = output_dir.GetPath('expected_inputs.txt')
    with open(inputs_file, 'w') as f:
      f.write('\n'.join(expected_inputs) + '\n')

    res = builder.Run(
      DummyOpts(),
      ['-o', output_dir.GetPath(), '--assert-input-file-list', inputs_file],
    )
    self.assertEqual(0, res)

    output_dir.CleanUp()

  def testCheckAssertedInputFilesFormatting(self):
    builder = build.RcBuilder()

    class DummyRes:
      def GetInputFiles(self):
        return ['file_a.png', 'file_b.png']

    builder.res = DummyRes()

    # Case 1: missing only
    out = io.StringIO()
    old_stdout = sys.stdout
    try:
      sys.stdout = out
      res = builder.CheckAssertedInputFiles(['file_a.png'])
    finally:
      sys.stdout = old_stdout
    self.assertFalse(res)
    output_str = out.getvalue()
    self.assertIn('Missing input files', output_str)
    self.assertNotIn('Extra input files', output_str)

    # Case 2: extra only
    out = io.StringIO()
    try:
      sys.stdout = out
      res = builder.CheckAssertedInputFiles(
        ['file_a.png', 'file_b.png', 'file_c.png']
      )
    finally:
      sys.stdout = old_stdout
    self.assertFalse(res)
    output_str = out.getvalue()
    self.assertNotIn('Missing input files', output_str)
    self.assertIn('Extra input files', output_str)

    # Case 3: both missing and extra
    out = io.StringIO()
    try:
      sys.stdout = out
      res = builder.CheckAssertedInputFiles(['file_a.png', 'file_c.png'])
    finally:
      sys.stdout = old_stdout
    self.assertFalse(res)
    output_str = out.getvalue()
    self.assertIn('Missing input files', output_str)
    self.assertIn('Extra input files', output_str)

  def testOutputMode(self):
    with tempfile.TemporaryDirectory() as tmpdir:
      missing_a = os.path.join(tmpdir, 'missing_a.bin')
      missing_b = os.path.join(tmpdir, 'missing_b.bin')
      part_xml = f'''\
<?xml version="1.0" encoding="UTF-8"?>
<grit-part>
  <include name="IDR_TEST_B" file="{missing_b}" resource_path="b.bin"
           use_base_dir="false" type="BINDATA" />
</grit-part>
'''
      grd_xml = f'''\
<?xml version="1.0" encoding="UTF-8"?>
<grit latest_public_release="0" current_release="1">
  <outputs>
    <output filename="grit/test_resources.h" type="rc_header">
      <emit emit_type='prepend'></emit>
    </output>
    <output filename="grit/test_resources_map.cc"
            type="resource_file_map_source" />
    <output filename="grit/test_resources_map.h"
            type="resource_map_header" />
    <output filename="test_resources.pak" type="data_package" />
  </outputs>
  <release seq="1">
    <includes>
      <include name="IDR_TEST_A" file="{missing_a}" resource_path="a.bin"
               use_base_dir="false" type="BINDATA" />
      <part file="part.grdp" />
    </includes>
  </release>
</grit>
'''
      grd_path = os.path.join(tmpdir, 'test.grd')
      part_path = os.path.join(tmpdir, 'part.grdp')
      with open(grd_path, 'w', encoding='utf-8') as f:
        f.write(grd_xml)
      with open(part_path, 'w', encoding='utf-8') as f:
        f.write(part_xml)

      def run_grit(input_grd, extra_args):
        class DummyOpts:
          def __init__(self):
            self.input = input_grd
            self.verbose = False
            self.extra_verbose = False

        builder = build.RcBuilder()
        res = builder.Run(DummyOpts(), extra_args)
        return res, builder

      def write_list(name, items):
        path = os.path.join(tmpdir, name)
        with open(path, 'w', encoding='utf-8') as f:
          f.write('\n'.join(items) + '\n')
        return path

      # --output-mode=metadata must succeed even when <include> files do not
      # exist yet, omit them from depfile / --assert-input-file-list, and ignore
      # --android-output-zip.
      out_headers = os.path.join(tmpdir, 'out_headers')
      depfile_headers = os.path.join(tmpdir, 'headers.d')
      unused_zip = os.path.join(tmpdir, 'unused_android.zip')
      expected_header_outputs = write_list(
        'expected_header_outputs.txt',
        [
          os.path.join(out_headers, 'grit/test_resources.h'),
          os.path.join(out_headers, 'grit/test_resources_map.cc'),
          os.path.join(out_headers, 'grit/test_resources_map.h'),
        ],
      )
      expected_header_inputs = write_list(
        'expected_header_inputs.txt', [grd_path, part_path]
      )
      res, builder = run_grit(
        grd_path,
        [
          '-o',
          out_headers,
          '--depdir',
          tmpdir,
          '--depfile',
          depfile_headers,
          '--android-output-zip',
          unused_zip,
          '--assert-output-file-list',
          expected_header_outputs,
          '--assert-input-file-list',
          expected_header_inputs,
          '--output-mode=metadata',
        ],
      )
      self.assertEqual(0, res)
      # GritNode.GetOutputFiles() itself must remain unfiltered.
      self.assertEqual(4, len(builder.res.GetOutputFiles()))
      self.assertTrue(
        os.path.isfile(os.path.join(out_headers, 'grit/test_resources.h'))
      )
      self.assertTrue(
        os.path.isfile(os.path.join(out_headers, 'grit/test_resources_map.cc'))
      )
      self.assertTrue(
        os.path.isfile(os.path.join(out_headers, 'grit/test_resources_map.h'))
      )
      self.assertFalse(
        os.path.exists(os.path.join(out_headers, 'test_resources.pak'))
      )
      self.assertFalse(os.path.exists(unused_zip))
      with open(depfile_headers, encoding='utf-8') as f:
        dep_contents = f.read()
      self.assertIn('part.grdp', dep_contents)
      self.assertNotIn('missing_a.bin', dep_contents)
      self.assertNotIn('missing_b.bin', dep_contents)

      # grit_info.py --inputs and --outputs must respect --output-mode.
      info_meta_inputs = grit_info.DoMain(
        ['--inputs', '--output-mode=metadata', grd_path]
      )
      self.assertIn('part.grdp', info_meta_inputs)
      self.assertNotIn('missing_a.bin', info_meta_inputs)
      self.assertNotIn('missing_b.bin', info_meta_inputs)
      info_meta_outputs = grit_info.DoMain(
        [
          '--outputs',
          '--output-mode=metadata',
          '--android-output-zip-path',
          unused_zip,
          'out',
          grd_path,
        ]
      ).splitlines()
      self.assertEqual(
        [
          'out/grit/test_resources.h',
          'out/grit/test_resources_map.cc',
          'out/grit/test_resources_map.h',
        ],
        info_meta_outputs,
      )

      # Now create the <include> files and emit only data_package; IDs must
      # match the header generated above.
      with open(missing_a, 'wb') as f:
        f.write(b'payload-a')
      with open(missing_b, 'wb') as f:
        f.write(b'payload-b')

      out_pak = os.path.join(tmpdir, 'out_pak')
      depfile_pak = os.path.join(tmpdir, 'pak.d')
      expected_pak_outputs = write_list(
        'expected_pak_outputs.txt',
        [os.path.join(out_pak, 'test_resources.pak')],
      )
      expected_pak_inputs = write_list(
        'expected_pak_inputs.txt',
        [grd_path, part_path, missing_a, missing_b],
      )
      res, pak_builder = run_grit(
        grd_path,
        [
          '-o',
          out_pak,
          '--depdir',
          tmpdir,
          '--depfile',
          depfile_pak,
          '--assert-output-file-list',
          expected_pak_outputs,
          '--assert-input-file-list',
          expected_pak_inputs,
          '--output-mode=data_package',
        ],
      )
      self.assertEqual(0, res)
      self.assertTrue(
        os.path.isfile(os.path.join(out_pak, 'test_resources.pak'))
      )
      self.assertFalse(
        os.path.exists(os.path.join(out_pak, 'grit/test_resources.h'))
      )
      self.assertEqual(builder.res.GetIdMap(), pak_builder.res.GetIdMap())
      with open(depfile_pak, encoding='utf-8') as f:
        pak_deps = f.read()
      self.assertIn('missing_a.bin', pak_deps)
      self.assertIn('missing_b.bin', pak_deps)

      info_pak_inputs = grit_info.DoMain(
        ['--inputs', '--output-mode=data_package', grd_path]
      )
      self.assertIn('missing_a.bin', info_pak_inputs)
      self.assertIn('missing_b.bin', info_pak_inputs)
      info_pak_outputs = grit_info.DoMain(
        ['--outputs', '--output-mode=data_package', 'out', grd_path]
      ).splitlines()
      self.assertEqual(['out/test_resources.pak'], info_pak_outputs)

      # Header-only .grd: unfiltered GetInputFiles() preserves existing behavior
      # (still lists <include> files), while --output-mode=data_package fails
      # cleanly when zero outputs match.
      header_only_grd = os.path.join(tmpdir, 'header_only.grd')
      with open(header_only_grd, 'w', encoding='utf-8') as f:
        f.write(
          f'''\
<?xml version="1.0" encoding="UTF-8"?>
<grit latest_public_release="0" current_release="1">
  <outputs>
    <output filename="grit/header_only.h" type="rc_header" />
  </outputs>
  <release seq="1">
    <includes>
      <include name="IDR_HEADER_ONLY_A" file="{missing_a}"
               use_base_dir="false" type="BINDATA" />
    </includes>
  </release>
</grit>
'''
        )
      parsed = grd_reader.Parse(header_only_grd)
      self.assertIn(os.path.normpath(missing_a), parsed.GetInputFiles())
      res, _ = run_grit(
        header_only_grd, ['-o', out_pak, '--output-mode=data_package']
      )
      self.assertEqual(2, res)

      # Invalid --output-mode values must fail cleanly.
      res, _ = run_grit(
        grd_path, ['-o', out_pak, '--output-mode=not_a_real_mode']
      )
      self.assertEqual(2, res)
      with self.assertRaises(grit_info.WrongNumberOfArguments):
        grit_info.DoMain(
          ['--inputs', '--output-mode=not_a_real_mode', grd_path]
        )


if __name__ == '__main__':
  unittest.main()
