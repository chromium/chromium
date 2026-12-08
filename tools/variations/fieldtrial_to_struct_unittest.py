# Copyright 2015 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import unittest

import fieldtrial_to_struct


class FieldTrialToStruct(unittest.TestCase):
  def FullRelativePath(self, relative_path):
    base_path = os.path.dirname(__file__)
    if not base_path:
      # Handle test being run from the current directory.
      base_path = '.'
    return base_path + relative_path

  def test_FieldTrialToDescription(self):
    config = {
      'Trial1': [
        {
          'platforms': ['windows'],
          'experiments': [
            {
              'name': 'Group1',
              'params': {'x': '1', 'y': '2'},
              'enable_features': ['A', 'B'],
              'disable_features': ['C'],
            },
            {
              'name': 'Group2',
              'params': {'x': '3', 'y': '4'},
              'enable_features': ['D', 'E'],
              'disable_features': ['F'],
            },
          ],
        }
      ],
      'Trial2': [
        {'platforms': ['windows'], 'experiments': [{'name': 'OtherGroup'}]}
      ],
      'TrialWithForcingFlag': [
        {
          'platforms': ['windows'],
          'experiments': [
            {'name': 'ForcedGroup', 'forcing_flag': 'my-forcing-flag'}
          ],
        }
      ],
    }
    result = fieldtrial_to_struct._FieldTrialConfigToDescription(
      config, ['windows']
    )
    expected = {
      'elements': {
        'kFieldTrialConfig': {
          'studies': [
            {
              'name': 'Trial1',
              'experiments': [
                {
                  'name': 'Group1',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'params': [
                    {'key': 'x', 'value': '1'},
                    {'key': 'y', 'value': '2'},
                  ],
                  'enable_features': ['A', 'B'],
                  'disable_features': ['C'],
                  'form_factors': [],
                },
                {
                  'name': 'Group2',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'params': [
                    {'key': 'x', 'value': '3'},
                    {'key': 'y', 'value': '4'},
                  ],
                  'enable_features': ['D', 'E'],
                  'disable_features': ['F'],
                  'form_factors': [],
                },
              ],
            },
            {
              'name': 'Trial2',
              'experiments': [
                {
                  'name': 'OtherGroup',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'form_factors': [],
                }
              ],
            },
            {
              'name': 'TrialWithForcingFlag',
              'experiments': [
                {
                  'name': 'ForcedGroup',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'forcing_flag': 'my-forcing-flag',
                  'form_factors': [],
                }
              ],
            },
          ]
        }
      }
    }
    self.maxDiff = None
    self.assertEqual(expected, result)

  _MULTIPLE_PLATFORM_CONFIG = {
    'Trial1': [
      {
        'platforms': ['windows', 'ios', 'android_desktop'],
        'is_low_end_device': True,
        'experiments': [
          {
            'name': 'Group1',
            'params': {'x': '1', 'y': '2'},
            'enable_features': ['A', 'B'],
            'disable_features': ['C'],
          },
          {
            'name': 'Group2',
            'params': {'x': '3', 'y': '4'},
            'enable_features': ['D', 'E'],
            'disable_features': ['F'],
          },
        ],
      },
      {'platforms': ['ios'], 'experiments': [{'name': 'IOSOnly'}]},
    ],
    'Trial2': [
      {'platforms': ['windows', 'mac'], 'experiments': [{'name': 'OtherGroup'}]}
    ],
  }

  def test_FieldTrialToDescriptionMultipleSinglePlatformMultipleTrial(self):
    result = fieldtrial_to_struct._FieldTrialConfigToDescription(
      self._MULTIPLE_PLATFORM_CONFIG, ['ios']
    )
    expected = {
      'elements': {
        'kFieldTrialConfig': {
          'studies': [
            {
              'name': 'Trial1',
              'experiments': [
                {
                  'name': 'Group1',
                  'platforms': ['Study::PLATFORM_IOS'],
                  'params': [
                    {'key': 'x', 'value': '1'},
                    {'key': 'y', 'value': '2'},
                  ],
                  'enable_features': ['A', 'B'],
                  'disable_features': ['C'],
                  'is_low_end_device': True,
                  'form_factors': [],
                },
                {
                  'name': 'Group2',
                  'platforms': ['Study::PLATFORM_IOS'],
                  'params': [
                    {'key': 'x', 'value': '3'},
                    {'key': 'y', 'value': '4'},
                  ],
                  'enable_features': ['D', 'E'],
                  'disable_features': ['F'],
                  'is_low_end_device': True,
                  'form_factors': [],
                },
                {
                  'name': 'IOSOnly',
                  'platforms': ['Study::PLATFORM_IOS'],
                  'form_factors': [],
                },
              ],
            },
          ]
        }
      }
    }
    self.maxDiff = None
    self.assertEqual(expected, result)

  def test_FieldTrialToDescriptionMultipleSinglePlatformSingleTrial(self):
    result = fieldtrial_to_struct._FieldTrialConfigToDescription(
      self._MULTIPLE_PLATFORM_CONFIG, ['mac']
    )
    expected = {
      'elements': {
        'kFieldTrialConfig': {
          'studies': [
            {
              'name': 'Trial2',
              'experiments': [
                {
                  'name': 'OtherGroup',
                  'platforms': ['Study::PLATFORM_MAC'],
                  'form_factors': [],
                },
              ],
            },
          ]
        }
      }
    }
    self.maxDiff = None
    self.assertEqual(expected, result)

  def test_FieldTrialToDescriptionMultiplePlatforms(self):
    result = fieldtrial_to_struct._FieldTrialConfigToDescription(
      self._MULTIPLE_PLATFORM_CONFIG, ['ios', 'android_desktop']
    )
    expected = {
      'elements': {
        'kFieldTrialConfig': {
          'studies': [
            {
              'name': 'Trial1',
              'experiments': [
                {
                  'name': 'Group1',
                  'platforms': [
                    'Study::PLATFORM_IOS',
                    'Study::PLATFORM_ANDROID_DESKTOP',
                  ],
                  'params': [
                    {'key': 'x', 'value': '1'},
                    {'key': 'y', 'value': '2'},
                  ],
                  'enable_features': ['A', 'B'],
                  'disable_features': ['C'],
                  'is_low_end_device': True,
                  'form_factors': [],
                },
                {
                  'name': 'Group2',
                  'platforms': [
                    'Study::PLATFORM_IOS',
                    'Study::PLATFORM_ANDROID_DESKTOP',
                  ],
                  'params': [
                    {'key': 'x', 'value': '3'},
                    {'key': 'y', 'value': '4'},
                  ],
                  'enable_features': ['D', 'E'],
                  'disable_features': ['F'],
                  'is_low_end_device': True,
                  'form_factors': [],
                },
                {
                  'name': 'IOSOnly',
                  'platforms': ['Study::PLATFORM_IOS'],
                  'form_factors': [],
                },
              ],
            },
          ]
        }
      }
    }
    self.maxDiff = None
    self.assertEqual(expected, result)

  _MULTIPLE_FORM_FACTORS_CONFIG = {
    'Trial1': [
      {
        'platforms': ['windows'],
        'form_factors': ['desktop', 'phone'],
        'experiments': [{'name': 'Group1'}],
      }
    ],
    'Trial2': [
      {
        'platforms': ['windows'],
        'form_factors': ['tablet'],
        'experiments': [{'name': 'OtherGroup'}],
      }
    ],
  }

  def test_FieldTrialToDescriptionMultipleFormFactorsTrial(self):
    result = fieldtrial_to_struct._FieldTrialConfigToDescription(
      self._MULTIPLE_FORM_FACTORS_CONFIG, ['windows']
    )
    expected = {
      'elements': {
        'kFieldTrialConfig': {
          'studies': [
            {
              'name': 'Trial1',
              'experiments': [
                {
                  'name': 'Group1',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'form_factors': ['Study::DESKTOP', 'Study::PHONE'],
                },
              ],
            },
            {
              'name': 'Trial2',
              'experiments': [
                {
                  'name': 'OtherGroup',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'form_factors': ['Study::TABLET'],
                },
              ],
            },
          ]
        }
      }
    }
    self.maxDiff = None
    self.assertEqual(expected, result)

  _DISABLE_BENCHMARKING_CONFIG = {
    'Trial1': [
      {
        'platforms': ['windows'],
        'experiments': [
          {
            'name': 'Group1',
            'disable_benchmarking': True,
          },
        ],
      }
    ],
    'Trial2': [
      {
        'platforms': ['windows'],
        'experiments': [
          {
            'name': 'Group2',
            'disable_benchmarking': False,
          }
        ],
      }
    ],
    'Trial3': [
      {
        'platforms': ['windows'],
        'experiments': [
          {
            'name': 'Group3',
          }
        ],
      }
    ],
  }

  def test_FieldTrialToDescriptionWithDisableBenchmarkingTrial(self):
    result = fieldtrial_to_struct._FieldTrialConfigToDescription(
      self._DISABLE_BENCHMARKING_CONFIG, ['windows']
    )
    expected = {
      'elements': {
        'kFieldTrialConfig': {
          'studies': [
            {
              'name': 'Trial1',
              'experiments': [
                {
                  'name': 'Group1',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'disable_benchmarking': True,
                  'form_factors': [],
                },
              ],
            },
            {
              'name': 'Trial2',
              'experiments': [
                {
                  'name': 'Group2',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'disable_benchmarking': False,
                  'form_factors': [],
                },
              ],
            },
            {
              'name': 'Trial3',
              'experiments': [
                {
                  'name': 'Group3',
                  'platforms': ['Study::PLATFORM_WINDOWS'],
                  'form_factors': [],
                },
              ],
            },
          ]
        }
      }
    }
    self.maxDiff = None
    self.assertEqual(expected, result)

  def test_FieldTrialToStructMain(self):
    self.maxDiff = None
    schema = self.FullRelativePath(
      '/../../components/variations/field_trial_config/'
      'field_trial_testing_config_schema.json'
    )
    unittest_data_dir = self.FullRelativePath('/unittest_data/')
    test_output_filename = 'test_output'
    fieldtrial_to_struct.main(
      [
        '--schema=' + schema,
        '--output=' + test_output_filename,
        '--platform=windows',
        '--year=2015',
        unittest_data_dir + 'test_config.json',
      ]
    )
    header_filename = test_output_filename + '.h'
    with open(header_filename, 'r') as header:
      test_header = header.read()
      with open(unittest_data_dir + 'expected_output.h', 'r') as expected:
        expected_header = expected.read()
        self.assertEqual(expected_header, test_header)
    os.unlink(header_filename)

    cc_filename = test_output_filename + '.cc'
    with open(cc_filename, 'r') as cc:
      test_cc = cc.read()
      with open(unittest_data_dir + 'expected_output.cc', 'r') as expected:
        expected_cc = expected.read()
        self.assertEqual(expected_cc, test_cc)
    os.unlink(cc_filename)

  def _MakeConfig(self, **study_config):
    entry = {
      'platforms': ['windows'],
      'experiments': [{'name': 'Group1'}],
      **study_config,
    }
    return {'BadTrial': [entry]}

  def test_RejectsNonBoolIsLowEndDevice(self):
    for bad_value in ('true', '/* injected */ true', 1):
      with self.assertRaisesRegex(ValueError, 'is_low_end_device'):
        fieldtrial_to_struct.ConfigToStudies(
          self._MakeConfig(is_low_end_device=bad_value), ['windows']
        )

  def test_RejectsNonBoolDisableBenchmarking(self):
    for bad_value in ('false', '[]() { return false; }()', 0):
      with self.assertRaisesRegex(ValueError, 'disable_benchmarking'):
        fieldtrial_to_struct.ConfigToStudies(
          self._MakeConfig(
            experiments=[{'name': 'Group1', 'disable_benchmarking': bad_value}]
          ),
          ['windows'],
        )

  def test_RejectsInvalidFormFactors(self):
    for bad_ff in (
      ['desktop, /* injected */'],
      ['smartwatch'],
      [123],
      'desktop',
    ):
      with self.assertRaises(ValueError):
        fieldtrial_to_struct.ConfigToStudies(
          self._MakeConfig(form_factors=bad_ff), ['windows']
        )

  def test_RejectsInvalidPlatforms(self):
    for bad_platforms in (['win32'], [123], 'windows', [{}]):
      with self.assertRaises(ValueError):
        fieldtrial_to_struct.ConfigToStudies(
          self._MakeConfig(platforms=bad_platforms), ['windows']
        )
    with self.assertRaisesRegex(ValueError, 'Unsupported platform'):
      fieldtrial_to_struct._PlatformEnumValue('windows, /* injected */')

  def test_RejectsMalformedTrialStructures(self):
    bad_configs = (
      [],
      {123: [{'platforms': ['windows'], 'experiments': [{'name': 'G'}]}]},
      {'BadTrial': {}},
      {'BadTrial': ['not_a_dict']},
      {'BadTrial': [{'platforms': ['windows']}]},
      {'BadTrial': [{'platforms': ['windows'], 'experiments': 'not_a_list'}]},
      self._MakeConfig(experiments=['not_dict']),
      self._MakeConfig(experiments=[{'name': 5}]),
    )
    for config in bad_configs:
      with self.subTest(config=config):
        with self.assertRaises(ValueError):
          fieldtrial_to_struct.ConfigToStudies(config, ['windows'])

  def test_RejectsInvalidOptionalExperimentFields(self):
    bad_experiments = (
      {'name': 'G', 'forcing_flag': False},
      {'name': 'G', 'forcing_flag': None},
      {'name': 'G', 'min_os_version': 0},
      {'name': 'G', 'params': []},
      {'name': 'G', 'params': {'k': 1}},
      {'name': 'G', 'params': {1: 'v'}},
      {'name': 'G', 'enable_features': ''},
      {'name': 'G', 'disable_features': [123]},
      {'name': 'G', 'hardware_classes': {}},
      {'name': 'G', 'disable_benchmarking': None},
    )
    for bad_experiment in bad_experiments:
      with self.subTest(bad_experiment=bad_experiment):
        with self.assertRaises(ValueError):
          fieldtrial_to_struct.ConfigToStudies(
            self._MakeConfig(experiments=[bad_experiment]), ['windows']
          )

  def test_ValidatesNonMatchingPlatformAndEmptyExperiments(self):
    # Invalid fields must be rejected even when the study targets a different
    # platform or has an empty experiments list.
    bad_configs = (
      self._MakeConfig(
        platforms=['linux'], is_low_end_device='true', experiments=[]
      ),
      self._MakeConfig(
        platforms=['linux'],
        experiments=[{'name': 'Group1', 'disable_benchmarking': 'false'}],
      ),
      self._MakeConfig(
        platforms=['linux'], form_factors=['smartwatch'], experiments=[]
      ),
      self._MakeConfig(is_low_end_device=None, experiments=[]),
    )
    for config in bad_configs:
      with self.subTest(config=config):
        with self.assertRaises(ValueError):
          fieldtrial_to_struct.ConfigToStudies(config, ['windows'])


if __name__ == '__main__':
  unittest.main()
