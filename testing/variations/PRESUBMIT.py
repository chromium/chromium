# Copyright 2015 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script validating field trial configs.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details on the presubmit API built into depot_tools.
"""

import copy
import io
import json
import sys

# TODO(b/365662411): Upgrade to PRESUBMIT_VERSION 2.0.0.

from collections import OrderedDict

# LINT.IfChange
VALID_STUDY_CONFIG_KEYS = [
  'platforms',
  'form_factors',
  'is_low_end_device',
  'experiments',
]

SUPPORTED_PLATFORMS = [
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

SUPPORTED_FORM_FACTORS = [
  'desktop',
  'phone',
  'tablet',
]

STRING_EXPERIMENT_KEYS = [
  'forcing_flag',
  'min_os_version',
]

STRING_LIST_EXPERIMENT_KEYS = [
  'enable_features',
  'disable_features',
  'hardware_classes',
  'exclude_hardware_classes',
  'hardware_manufacturers',
  'exclude_hardware_manufacturers',
]

COMMENT_EXPERIMENT_KEYS = [f'//{i}' for i in range(10)]

VALID_EXPERIMENT_KEYS = (
  ['name', 'params', 'disable_benchmarking']
  + STRING_EXPERIMENT_KEYS
  + STRING_LIST_EXPERIMENT_KEYS
  + COMMENT_EXPERIMENT_KEYS
)

FIELDTRIAL_CONFIG_FILE_NAME = 'fieldtrial_testing_config.json'


def PrettyPrint(contents):
  """Pretty prints a fieldtrial configuration.

  Args:
    contents: File contents as a string.

  Returns:
    Pretty printed file contents.
  """

  # We have a preferred ordering of the fields (e.g. platforms on top). This
  # code loads everything into OrderedDicts and then tells json to dump it out.
  # The JSON dumper will respect the dict ordering.
  #
  # The ordering is as follows:
  # {
  #     'StudyName Alphabetical': [
  #         {
  #             'platforms': [sorted platforms]
  #             'form_factors': [sorted form factors; optional]
  #             'is_low_end_device': "true or false (bool); optional"
  #             'experiments': [
  #                 {
  #                     name: ...
  #                     forcing_flag: "forcing flag string"
  #                     params: {sorted dict}
  #                     enable_features: [sorted features]
  #                     disable_features: [sorted features]
  #                     min_os_version: "version string"
  #                     disable_benchmarking: "true or false (bool); optional"
  #                     hardware_classes: [sorted classes]
  #                     exclude_hardware_classes: [sorted classes]
  #                     hardware_manufacturers: [sorted manufacturers]
  #                     exclude_hardware_manufacturers: [sorted manufacturers]
  #                     (Unexpected extra keys will be caught by the validator)
  #                 }
  #             ],
  #             ....
  #         },
  #         ...
  #     ]
  #     ...
  # }
  config = json.loads(contents)
  ordered_config = OrderedDict()
  for key in sorted(config.keys()):
    study = copy.deepcopy(config[key])
    ordered_study = []
    for study_config in study:
      ordered_study_config = OrderedDict()
      ordered_study_config['platforms'] = study_config['platforms']
      if 'form_factors' in study_config:
        ordered_study_config['form_factors'] = study_config['form_factors']
      if 'is_low_end_device' in study_config:
        ordered_study_config['is_low_end_device'] = study_config[
          'is_low_end_device'
        ]
      ordered_study_config['experiments'] = []
      for experiment_group in study_config['experiments']:
        ordered_experiment_group = OrderedDict()
        for index in range(0, 10):
          comment_key = '//' + str(index)
          if comment_key in experiment_group:
            ordered_experiment_group[comment_key] = experiment_group[
              comment_key
            ]
        ordered_experiment_group['name'] = experiment_group['name']
        if 'forcing_flag' in experiment_group:
          ordered_experiment_group['forcing_flag'] = experiment_group[
            'forcing_flag'
          ]
        if 'params' in experiment_group:
          ordered_experiment_group['params'] = OrderedDict(
            sorted(experiment_group['params'].items(), key=lambda t: t[0])
          )
        if 'enable_features' in experiment_group:
          ordered_experiment_group['enable_features'] = sorted(
            experiment_group['enable_features']
          )
        if 'disable_features' in experiment_group:
          ordered_experiment_group['disable_features'] = sorted(
            experiment_group['disable_features']
          )
        if 'min_os_version' in experiment_group:
          ordered_experiment_group['min_os_version'] = experiment_group[
            'min_os_version'
          ]
        if 'disable_benchmarking' in experiment_group:
          ordered_experiment_group['disable_benchmarking'] = experiment_group[
            'disable_benchmarking'
          ]
        if 'hardware_classes' in experiment_group:
          ordered_experiment_group['hardware_classes'] = sorted(
            experiment_group['hardware_classes']
          )
        if 'exclude_hardware_classes' in experiment_group:
          ordered_experiment_group['exclude_hardware_classes'] = sorted(
            experiment_group['exclude_hardware_classes']
          )
        if 'hardware_manufacturers' in experiment_group:
          ordered_experiment_group['hardware_manufacturers'] = sorted(
            experiment_group['hardware_manufacturers']
          )
        if 'exclude_hardware_manufacturers' in experiment_group:
          ordered_experiment_group['exclude_hardware_manufacturers'] = sorted(
            experiment_group['exclude_hardware_manufacturers']
          )
        ordered_study_config['experiments'].append(ordered_experiment_group)
      ordered_study.append(ordered_study_config)
    ordered_config[key] = ordered_study
  return (
    json.dumps(
      ordered_config, sort_keys=False, indent=4, separators=(',', ': ')
    )
    + '\n'
  )


# LINT.ThenChange(/components/variations/field_trial_config/field_trial_testing_config_schema.json,
#                 /tools/variations/fieldtrial_to_struct.py)


def ValidateData(json_data, file_path, message_type):
  """Validates the format of a fieldtrial configuration.

  Args:
    json_data: Parsed JSON object representing the fieldtrial config.
    file_path: String representing the path to the JSON file.
    message_type: Type of message from |output_api| to return in the case of
      errors/warnings.

  Returns:
    A list of |message_type| messages. In the case of all tests passing with no
    warnings/errors, this will return [].
  """

  def _CreateMessage(message_format, *args):
    return _CreateMalformedConfigMessage(
      message_type, file_path, message_format, *args
    )

  if not isinstance(json_data, dict):
    return _CreateMessage('Expecting dict')
  for study, study_configs in iter(json_data.items()):
    warnings = _ValidateEntry(study, study_configs, _CreateMessage)
    if warnings:
      return warnings

  return []


def _ValidateEntry(study, study_configs, create_message_fn):
  """Validates one entry of the field trial configuration."""
  if not isinstance(study, str):
    return create_message_fn('Expecting keys to be string, got %s', type(study))
  if not isinstance(study_configs, list):
    return create_message_fn('Expecting list for study %s', study)

  # Add context to other messages.
  def _CreateStudyMessage(message_format, *args):
    suffix = ' in Study[%s]' % study
    return create_message_fn(message_format + suffix, *args)

  for study_config in study_configs:
    warnings = _ValidateStudyConfig(study_config, _CreateStudyMessage)
    if warnings:
      return warnings
  return []


def _ValidateStringEnumList(
  values, field_name, allowed_values, create_message_fn
):
  """Validates that |values| is a list of strings in |allowed_values|."""
  if not isinstance(values, list):
    return create_message_fn('Expecting list for %s', field_name)
  for value in values:
    if not isinstance(value, str):
      return create_message_fn(
        'Expecting string for %s, got %s',
        field_name.removesuffix('s'),
        type(value),
      )
  unsupported = sorted(set(values).difference(allowed_values))
  if unsupported:
    return create_message_fn(
      'Unsupported %s %s', field_name.replace('_', ' '), unsupported
    )
  return []


def _ValidateStudyConfig(study_config, create_message_fn):
  """Validates one config in a configuration entry."""
  if not isinstance(study_config, dict):
    return create_message_fn('Expecting dict for experiment config')
  for key in study_config.keys():
    if key not in VALID_STUDY_CONFIG_KEYS:
      return create_message_fn('Key[%s] is not a valid key', key)
  if 'experiments' not in study_config:
    return create_message_fn('Missing valid experiments for experiment config')
  if not isinstance(study_config['experiments'], list):
    return create_message_fn('Expecting list for experiments')
  if len(study_config['experiments']) != 1:
    return create_message_fn(
      'Expecting exactly 1 experiment per study config, got %d. See '
      'testing/variations/README.md',
      len(study_config['experiments']),
    )
  for experiment_group in study_config['experiments']:
    warnings = _ValidateExperimentGroup(experiment_group, create_message_fn)
    if warnings:
      return warnings
  if 'platforms' not in study_config:
    return create_message_fn('Missing valid platforms for experiment config')
  warnings = _ValidateStringEnumList(
    study_config['platforms'],
    'platforms',
    SUPPORTED_PLATFORMS,
    create_message_fn,
  )
  if warnings:
    return warnings
  if 'form_factors' in study_config:
    warnings = _ValidateStringEnumList(
      study_config['form_factors'],
      'form_factors',
      SUPPORTED_FORM_FACTORS,
      create_message_fn,
    )
    if warnings:
      return warnings
  if 'is_low_end_device' in study_config and not isinstance(
    study_config['is_low_end_device'], bool
  ):
    return create_message_fn('Expecting bool for is_low_end_device')
  return []


def _ValidateExperimentGroup(experiment_group, create_message_fn):
  """Validates one group of one config in a configuration entry."""
  if not isinstance(experiment_group, dict):
    return create_message_fn('Expecting dict for experiment')
  name = experiment_group.get('name', '')
  if not name or not isinstance(name, str):
    return create_message_fn('Missing valid name for experiment')

  # Add context to other messages.
  def _CreateGroupMessage(message_format, *args):
    suffix = ' in Group[%s]' % name
    return create_message_fn(message_format + suffix, *args)

  if 'params' in experiment_group:
    params = experiment_group['params']
    if not isinstance(params, dict):
      return _CreateGroupMessage('Expected dict for params')
    for key, value in iter(params.items()):
      if not isinstance(key, str) or not isinstance(value, str):
        return _CreateGroupMessage('Invalid param (%s: %s)', key, value)
  if 'disable_benchmarking' in experiment_group and not isinstance(
    experiment_group['disable_benchmarking'], bool
  ):
    return _CreateGroupMessage('Expecting bool for disable_benchmarking')
  for key in STRING_EXPERIMENT_KEYS:
    if key in experiment_group and not isinstance(experiment_group[key], str):
      return _CreateGroupMessage('Expecting str for %s', key)
  for key in STRING_LIST_EXPERIMENT_KEYS:
    if key in experiment_group:
      value = experiment_group[key]
      if not isinstance(value, list) or not all(
        isinstance(item, str) for item in value
      ):
        return _CreateGroupMessage('Expecting list of str for %s', key)
  for index in range(10):
    comment_key = '//' + str(index)
    if comment_key in experiment_group and not isinstance(
      experiment_group[comment_key], str
    ):
      return _CreateGroupMessage('Expecting str for %s', comment_key)
  for key in experiment_group.keys():
    if key not in VALID_EXPERIMENT_KEYS:
      return _CreateGroupMessage('Key[%s] is not a valid key', key)
  return []


def _CreateMalformedConfigMessage(
  message_type, file_path, message_format, *args
):
  """Returns a list containing one |message_type| with the error message.

  Args:
    message_type: Type of message from |output_api| to return in the case of
      errors/warnings.
    message_format: The error message format string.
    file_path: The path to the config file.
    *args: The args for message_format.

  Returns:
    A list containing a message_type with a formatted error message and
    'Malformed config file [file]: ' prepended to it.
  """
  error_message_format = 'Malformed config file %s: ' + message_format
  format_args = (file_path,) + args
  return [message_type(error_message_format % format_args)]


def CheckPretty(contents, file_path, message_type):
  """Validates the pretty printing of fieldtrial configuration.

  Args:
    contents: File contents as a string.
    file_path: String representing the path to the JSON file.
    message_type: Type of message from |output_api| to return in the case of
      errors/warnings.

  Returns:
    A list of |message_type| messages. In the case of all tests passing with no
    warnings/errors, this will return [].
  """
  pretty = PrettyPrint(contents)
  if contents != pretty:
    return [
      message_type(
        'Pretty printing error: Run '
        'python3 testing/variations/PRESUBMIT.py %s' % file_path
      )
    ]
  return []


def _GetStudyConfigFeatures(study_config):
  """Gets the set of features overridden in a study config."""
  features = set()
  for experiment_group in study_config.get('experiments', []):
    features.update(experiment_group.get('enable_features', []))
    features.update(experiment_group.get('disable_features', []))
  return features


def _GetDuplicatedFeatures(study1, study2):
  """Gets the set of features that are overridden in two overlapping studies."""
  duplicated_features = set()
  for study_config1 in study1:
    features = _GetStudyConfigFeatures(study_config1)
    platforms = set(study_config1.get('platforms', []))
    for study_config2 in study2:
      # If the study configs do not specify any common platform, they do not
      # overlap, so we can skip them.
      if platforms.isdisjoint(set(study_config2.get('platforms', []))):
        continue

      common_features = features & _GetStudyConfigFeatures(study_config2)
      duplicated_features.update(common_features)

  return duplicated_features


def CheckDuplicatedFeatures(new_json_data, old_json_data, message_type):
  """Validates that features are not specified in multiple studies.

  Note that a feature may be specified in different studies that do not overlap.
  For example, if they specify different platforms. In such a case, this will
  not give a warning/error. However, it is possible that this incorrectly
  gives an error, as it is possible for studies to have complex filters (e.g.,
  if they make use of additional filters such as form_factors,
  is_low_end_device, etc.). In those cases, the PRESUBMIT check can be bypassed.
  Since this will only check for studies that were changed in this particular
  commit, bypassing the PRESUBMIT check will not block future commits.

  Args:
    new_json_data: Parsed JSON object representing the new fieldtrial config.
    old_json_data: Parsed JSON object representing the old fieldtrial config.
    message_type: Type of message from |output_api| to return in the case of
      errors/warnings.

  Returns:
    A list of |message_type| messages. In the case of all tests passing with no
    warnings/errors, this will return [].
  """
  # Get list of studies that changed.
  changed_studies = []
  for study_name in new_json_data:
    if (
      study_name not in old_json_data
      or new_json_data[study_name] != old_json_data[study_name]
    ):
      changed_studies.append(study_name)

  # A map between a feature name and the name of studies that use it. E.g.,
  # duplicated_features_to_studies_map["FeatureA"] = {"StudyA", "StudyB"}.
  # Only features that are defined in multiple studies are added to this map.
  duplicated_features_to_studies_map = dict()

  # Compare the changed studies against all studies defined.
  for changed_study_name in changed_studies:
    for study_name in new_json_data:
      if changed_study_name == study_name:
        continue

      duplicated_features = _GetDuplicatedFeatures(
        new_json_data[changed_study_name], new_json_data[study_name]
      )

      for feature in duplicated_features:
        if feature not in duplicated_features_to_studies_map:
          duplicated_features_to_studies_map[feature] = set()
        duplicated_features_to_studies_map[feature].update(
          [changed_study_name, study_name]
        )

  if len(duplicated_features_to_studies_map) == 0:
    return []

  duplicated_features_strings = [
    '%s (in studies %s)' % (feature, ', '.join(studies))
    for feature, studies in duplicated_features_to_studies_map.items()
  ]

  return [
    message_type(
      'The following feature(s) were specified in multiple '
      'studies: %s' % ', '.join(duplicated_features_strings)
    )
  ]


def CheckUndeclaredFeatures(input_api, output_api, json_data, changed_lines):
  """Checks that feature names are all valid declared features.

  There have been more than one instance of developers accidentally mistyping
  a feature name in the fieldtrial_testing_config.json file, which leads
  to the config silently doing nothing.

  This check aims to catch these errors by validating that the feature name
  is defined somewhere in the Chrome source code.

  Args:
    input_api: Presubmit InputApi
    output_api: Presubmit OutputApi
    json_data: The parsed fieldtrial_testing_config.json
    changed_lines: The AffectedFile.ChangedContents() of the json file

  Returns:
    List of validation messages - empty if there are no errors.
  """

  declared_features = set()
  # I was unable to figure out how to do a proper top-level include that did
  # not depend on getting the path from input_api. I found this pattern
  # elsewhere in the code base. Please change to a top-level include if you
  # know how.
  old_sys_path = sys.path[:]
  try:
    # //testing/variations/presubmit imports.
    sys.path.append(
      input_api.os_path.join(input_api.PresubmitLocalPath(), 'presubmit')
    )
    import find_features

    declared_features = find_features.FindDeclaredFeatures(input_api)
  finally:
    sys.path = old_sys_path

  if not declared_features:
    return [
      output_api.PresubmitError(
        'Presubmit unable to find any declared flags in source. Please '
        'check PRESUBMIT.py for errors.'
      )
    ]

  messages = []
  # Join all changed lines into a single string. This will be used to check
  # if feature names are present in the changed lines by substring search.
  changed_contents = ' '.join([x[1].strip() for x in changed_lines])
  for study_name in json_data:
    study = json_data[study_name]
    for config in study:
      features = set(_GetStudyConfigFeatures(config))
      # Determine if a study has been touched by the current change by checking
      # if any of the features are part of the changed lines of the file.
      # This limits the noise from old configs that are no longer valid.
      probably_affected = False
      for feature in features:
        if feature in changed_contents:
          probably_affected = True
          break

      if probably_affected and not declared_features.issuperset(features):
        missing_features = features - declared_features
        # CrOS has external feature declarations starting with this prefix
        # (checked by build tools in base/BUILD.gn).
        # Warn, but don't break, if they are present in the CL
        cros_late_boot_features = {
          s for s in missing_features if s.startswith('CrOSLateBoot')
        }
        missing_features = missing_features - cros_late_boot_features
        if cros_late_boot_features:
          msg = (
            'CrOSLateBoot features added to '
            'study %s are not checked by presubmit.'
            '\nPlease manually check that they exist in the code base.'
          ) % study_name
          messages.append(
            output_api.PresubmitResult(msg, cros_late_boot_features)
          )

        if missing_features:
          msg = (
            'Presubmit was unable to verify existence of features in '
            'study %s.\nThis happens most commonly if the feature is '
            'defined by code generation.\n'
            'Please verify that the feature names have been spelled '
            'correctly before submitting. The affected features are:'
          ) % study_name
          messages.append(output_api.PresubmitResult(msg, missing_features))

  return messages


def CommonChecks(input_api, output_api):
  affected_files = input_api.AffectedFiles(
    include_deletes=False, file_filter=lambda x: x.LocalPath().endswith('.json')
  )
  for f in affected_files:
    if not f.LocalPath().endswith(FIELDTRIAL_CONFIG_FILE_NAME):
      return [
        output_api.PresubmitError(
          '%s is the only json file expected in this folder. If new jsons '
          'are added, please update the presubmit process with proper '
          'validation. ' % FIELDTRIAL_CONFIG_FILE_NAME
        )
      ]
    contents = input_api.ReadFile(f)
    try:
      json_data = input_api.json.loads(contents)
      result = ValidateData(
        json_data, f.AbsoluteLocalPath(), output_api.PresubmitError
      )
      if result:
        return result
      result = CheckPretty(contents, f.LocalPath(), output_api.PresubmitError)
      if result:
        return result
      result = CheckDuplicatedFeatures(
        json_data,
        input_api.json.loads('\n'.join(f.OldContents())),
        output_api.PresubmitError,
      )
      if result:
        return result
      if input_api.is_committing:
        result = CheckUndeclaredFeatures(
          input_api, output_api, json_data, f.ChangedContents()
        )
        if result:
          return result
    except ValueError:
      return [
        output_api.PresubmitError('Malformed JSON file: %s' % f.LocalPath())
      ]
  return []


def CheckChangeOnUpload(input_api, output_api):
  return CommonChecks(input_api, output_api)


def CheckChangeOnCommit(input_api, output_api):
  return CommonChecks(input_api, output_api)


def main(argv):
  with io.open(argv[1], encoding='utf-8') as f:
    content = f.read()
  pretty = PrettyPrint(content)
  io.open(argv[1], 'wb').write(pretty.encode('utf-8'))


if __name__ == '__main__':
  sys.exit(main(sys.argv))
