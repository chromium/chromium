#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

'''Unit tests for grit_info.'''

import os
import sys
import tempfile
import unittest

if __name__ == '__main__':
  sys.path.append(os.path.dirname(__file__))

import grit_info

_GRD_WITH_INACTIVE_OUTPUT = '''<?xml version="1.0" encoding="UTF-8"?>
<grit base_dir="%s" latest_public_release="0" current_release="1">
  <outputs>
    <output filename="default.pak" lang="en" type="data_package"
        context="default_100_percent" />
    <if expr="False">
      <output filename="special.pak" lang="en" type="data_package"
          context="special_100_percent" />
    </if>
  </outputs>
  <release seq="1">
    <structures>
      <structure type="chrome_scaled_image" name="IDR_A" file="a.png" />
    </structures>
  </release>
</grit>
'''


class GritInfoAllInputsUnittest(unittest.TestCase):
  def setUp(self):
    self._testdata = os.path.join(os.path.dirname(__file__), 'grit', 'testdata')

  def testAllInputsResolvesScaledImagesAcrossConfigurations(self):
    grd = os.path.join(self._testdata, 'depfile.grd')
    inputs = grit_info.AllInputs(grd, {}, '', self._testdata)
    names = {os.path.basename(i) for i in inputs}
    context_dirs = {os.path.basename(os.path.dirname(i)) for i in inputs}
    self.assertIn('a.png', names)
    self.assertIn('default_100_percent', context_dirs)
    self.assertIn('special_100_percent', context_dirs)

  def testAllInputsSkipsStructuresMissingInEveryConfiguration(self):
    grd = os.path.join(self._testdata, 'depfile.grd')
    inputs = grit_info.AllInputs(grd, {}, '', self._testdata)
    names = {os.path.basename(i) for i in inputs}
    self.assertNotIn('does-not-exist.png', names)

  def testAllInputsUsesOutputsBelowFalseConditions(self):
    with tempfile.TemporaryDirectory() as tmp:
      grd = os.path.join(tmp, 'test.grd')
      with open(grd, 'w') as f:
        f.write(_GRD_WITH_INACTIVE_OUTPUT % self._testdata)
      inputs = grit_info.AllInputs(grd, {}, '', self._testdata)
    self.assertIn('special_100_percent/a.png', inputs)


if __name__ == '__main__':
  unittest.main()
