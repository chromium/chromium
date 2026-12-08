#!/usr/bin/env python
# Copyright 2015 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import json
import os.path
import sys
import optparse

_script_path = os.path.realpath(__file__)

sys.path.insert(0, os.path.normpath(_script_path + "/../../json_comment_eater"))
try:
  import json_comment_eater
finally:
  sys.path.pop(0)

sys.path.insert(0, os.path.normpath(_script_path + "/../../json_to_struct"))
try:
  import json_to_struct
finally:
  sys.path.pop(0)

# LINT.IfChange
_platforms = [
  'android',
  'android_desktop',
  'android_webview',
  'chromeos',
  'fuchsia',
  'ios',
  'linux',
  'mac',
  'windows',
]

_form_factors = [
  'desktop',
  'phone',
  'tablet',
]

_STRING_EXPERIMENT_KEYS = (
  'forcing_flag',
  'min_os_version',
)

_STRING_LIST_EXPERIMENT_KEYS = (
  'hardware_classes',
  'exclude_hardware_classes',
  'hardware_manufacturers',
  'exclude_hardware_manufacturers',
  'enable_features',
  'disable_features',
)
# LINT.ThenChange(/components/variations/field_trial_config/field_trial_testing_config_schema.json,
#                 /testing/variations/PRESUBMIT.py)


# Convert a platform argument to the matching Platform enum value in
# components/variations/proto/study.proto.
def _PlatformEnumValue(platform):
  if not isinstance(platform, str) or platform not in _platforms:
    raise ValueError(f'Unsupported platform: {platform!r}')
  return 'Study::PLATFORM_' + platform.upper()


def _FormFactorEnumValue(form_factor):
  if not isinstance(form_factor, str) or form_factor not in _form_factors:
    raise ValueError(f'Unsupported form factor: {form_factor!r}')
  return 'Study::' + form_factor.upper()


def _Load(filename):
  """Loads a JSON file into a Python object and return this object."""
  with open(filename, 'r', encoding='utf-8') as handle:
    result = json.loads(json_comment_eater.Nom(handle.read()))
  return result


def _LoadFieldTrialConfig(filename, platforms):
  """Loads a field trial config JSON and converts it into a format that can be
  used by json_to_struct.
  """
  return _FieldTrialConfigToDescription(_Load(filename), platforms)


def _CreateExperiment(
  experiment_data, platform_enums, form_factor_enums, is_low_end_device
):
  """Creates an experiment dictionary with all necessary information.

  Args:
    experiment_data: An experiment json config.
    platform_enums: A list of C++ Study::Platform enum values for this trial.
    form_factor_enums: A list of C++ Study::FormFactor enum values for this
      trial.
    is_low_end_device: An optional validated bool (True/False), or None if not
      specified.

  Returns:
    An experiment dict.
  """
  if not isinstance(experiment_data, dict):
    raise ValueError(
      f'Expected dict for experiment config, got {experiment_data!r}'
    )
  name = experiment_data.get('name')
  if not isinstance(name, str):
    raise ValueError(f'Expected str for experiment name, got {name!r}')
  experiment = {
    'name': name,
    'platforms': list(platform_enums),
    'form_factors': list(form_factor_enums),
  }
  if is_low_end_device is not None:
    experiment['is_low_end_device'] = is_low_end_device
  for key in _STRING_EXPERIMENT_KEYS:
    if key in experiment_data:
      value = experiment_data[key]
      if not isinstance(value, str):
        raise ValueError(f'Expected str for {key}, got {value!r}')
      if value:
        experiment[key] = value
  if 'disable_benchmarking' in experiment_data:
    disable_benchmark_data = experiment_data['disable_benchmarking']
    if not isinstance(disable_benchmark_data, bool):
      raise ValueError(
        'Expected bool for disable_benchmarking, got '
        f'{disable_benchmark_data!r}'
      )
    experiment['disable_benchmarking'] = disable_benchmark_data
  for key in _STRING_LIST_EXPERIMENT_KEYS:
    if key in experiment_data:
      value = experiment_data[key]
      if not isinstance(value, list) or not all(
        isinstance(item, str) for item in value
      ):
        raise ValueError(f'Expected list of str for {key}, got {value!r}')
      if value:
        experiment[key] = value
  if 'params' in experiment_data:
    params_data = experiment_data['params']
    if not isinstance(params_data, dict):
      raise ValueError(f'Expected dict for params, got {params_data!r}')
    for key, value in params_data.items():
      if not isinstance(key, str) or not isinstance(value, str):
        raise ValueError(
          f'Expected str key and value for params, got {key!r}: {value!r}'
        )
    if params_data:
      experiment['params'] = [
        {'key': param, 'value': params_data[param]}
        for param in sorted(params_data.keys())
      ]
  return experiment


def _CreateTrial(study_name, experiment_configs, platforms):
  """Returns the applicable experiments for |study_name| and |platforms|.

  This iterates through all of the experiment_configs for |study_name|
  and picks out the applicable experiments based off of the valid platforms
  and device type settings if specified.
  """
  if not isinstance(study_name, str):
    raise ValueError(f'Expected str for study name, got {study_name!r}')
  if not isinstance(experiment_configs, list):
    raise ValueError(
      f'Expected list for study {study_name!r}, got {experiment_configs!r}'
    )
  experiments = []
  for config in experiment_configs:
    if not isinstance(config, dict):
      raise ValueError(
        f'Expected dict for study config in {study_name!r}, got {config!r}'
      )
    config_platforms = config.get('platforms')
    if not isinstance(config_platforms, list):
      raise ValueError(f'Expected list for platforms, got {config_platforms!r}')
    for p in config_platforms:
      _PlatformEnumValue(p)
    form_factors = config.get('form_factors', [])
    if not isinstance(form_factors, list):
      raise ValueError(f'Expected list for form_factors, got {form_factors!r}')
    form_factor_enums = [_FormFactorEnumValue(f) for f in form_factors]
    if 'is_low_end_device' in config:
      is_low_end_device = config['is_low_end_device']
      if not isinstance(is_low_end_device, bool):
        raise ValueError(
          f'Expected bool for is_low_end_device, got {is_low_end_device!r}'
        )
    else:
      is_low_end_device = None
    config_experiments = config.get('experiments')
    if not isinstance(config_experiments, list):
      raise ValueError(
        f'Expected list for experiments, got {config_experiments!r}'
      )

    platform_enums = [
      _PlatformEnumValue(p) for p in platforms if p in config_platforms
    ]

    for e in config_experiments:
      experiment = _CreateExperiment(
        e,
        platform_enums,
        form_factor_enums,
        is_low_end_device,
      )
      if platform_enums:
        experiments.append(experiment)
  return {
    'name': study_name,
    'experiments': experiments,
  }


def _GenerateTrials(config, platforms):
  if not isinstance(config, dict):
    raise ValueError(f'Expected dict for fieldtrial config, got {config!r}')
  for study_name in config:
    if not isinstance(study_name, str):
      raise ValueError(f'Expected str for study name, got {study_name!r}')
  for study_name in sorted(config.keys()):
    study = _CreateTrial(study_name, config[study_name], platforms)
    # To avoid converting studies with empty experiments (e.g. the study doesn't
    # apply to the target platforms), this generator only yields studies that
    # have non-empty experiments.
    if study['experiments']:
      yield study


def ConfigToStudies(config, platforms):
  """Returns the applicable studies from config for the platforms."""
  return [study for study in _GenerateTrials(config, platforms)]


def _FieldTrialConfigToDescription(config, platforms):
  return {
    'elements': {
      'kFieldTrialConfig': {'studies': ConfigToStudies(config, platforms)}
    }
  }


def main(arguments):
  parser = optparse.OptionParser(
    description='Generates a struct from a JSON description.',
    usage='usage: %prog [option] -s schema -p platform description',
  )
  parser.add_option(
    '-b', '--destbase', help='base directory of generated files.'
  )
  parser.add_option(
    '-d',
    '--destdir',
    help='directory to output generated files, relative to destbase.',
  )
  parser.add_option(
    '-n',
    '--namespace',
    help='C++ namespace for generated files. e.g search_providers.',
  )
  parser.add_option(
    '-p',
    '--platform',
    action='append',
    choices=_platforms,
    help='target platform for the field trial, mandatory.',
  )
  parser.add_option(
    '-s', '--schema', help='path to the schema file, mandatory.'
  )
  parser.add_option('-o', '--output', help='output filename, mandatory.')
  parser.add_option(
    '-j',
    '--java',
    action='store_true',
    help='specify this flag to generate a java class.',
  )
  parser.add_option('-y', '--year', help='year to put in the copy-right.')
  (opts, args) = parser.parse_args(args=arguments)

  if not opts.schema:
    parser.error('You must specify a --schema.')

  if not opts.platform:
    parser.error('You must specify at least 1 --platform.')

  description_filename = os.path.normpath(args[0])
  shortroot = opts.output
  if opts.destdir:
    output_root = os.path.join(os.path.normpath(opts.destdir), shortroot)
  else:
    output_root = shortroot

  if opts.destbase:
    basepath = os.path.normpath(opts.destbase)
  else:
    basepath = ''

  schema = _Load(opts.schema)
  description = _LoadFieldTrialConfig(description_filename, opts.platform)
  json_to_struct.GenerateStruct(
    basepath,
    output_root,
    opts.namespace,
    schema,
    description,
    os.path.split(description_filename)[1],
    os.path.split(opts.schema)[1],
    opts.year,
  )

  # TODO(peilinwang) filter the schema by platform, form_factor, etc.
  if opts.java:
    json_to_struct.GenerateClass(
      basepath,
      output_root,
      opts.namespace,
      schema,
      description,
      os.path.split(description_filename)[1],
      os.path.split(opts.schema)[1],
      opts.year,
    )


if __name__ == '__main__':
  main(sys.argv[1:])
