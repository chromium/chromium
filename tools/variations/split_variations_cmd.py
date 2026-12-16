# Copyright 2019 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

r"""A script to split Chrome variations into two sets.

Chrome runs with many experiments and variations (field trials) that are
randomly selected based on a configuration from a server. They lead to
different code paths and different Chrome behaviors. When a bug is caused by
one of the experiments or variations, it is useful to be able to bisect into
the set and pin-point which one is responsible.

Go to chrome://version/?show-variations-cmd, at the bottom a few commandline
switches define the current experiments and variations Chrome runs with.

Sample use:

python split_variations_cmd.py --file="variations_cmd.txt" --output-dir=".\out"

"variations_cmd.txt" is the command line switches data saved from
chrome://version/?show-variations-cmd. This command splits them into two sets.
If needed, the script can run on one set to further divide until a single
experiment/variation is pin-pointed as responsible.

Note that on Windows, directly passing the command line switches taken from
chrome://version/?show-variations-cmd to Chrome in "Command Prompt" won't work.
This is because Chrome in "Command Prompt" doesn't seem to handle
--force-fieldtrials="value"; it only handles --force-fieldtrials=value.
Run Chrome through "Windows PowerShell" instead.
"""

from __future__ import annotations

from collections.abc import Callable, Mapping, Sequence
import optparse
import os
import re
import sys
from typing import Any, NamedTuple
import urllib.parse

_ENABLE_FEATURES_SWITCH_NAME = 'enable-features'
_DISABLE_FEATURES_SWITCH_NAME = 'disable-features'
_FORCE_FIELD_TRIALS_SWITCH_NAME = 'force-fieldtrials'
_FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME = 'force-fieldtrial-params'
_VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME = 'variations-override-country'
_DISABLE_FIELD_TRIAL_CONFIG_SWITCH_NAME = 'disable-field-trial-config'

# Matches one --name[="quoted"|unquoted] switch followed by ASCII separator
# whitespace or end of string. Double quotes and backslashes are disallowed
# inside values so quoting cannot be escaped or split across tokens. Single
# quotes are allowed inside values (Chrome's EscapeQueryParamValue leaves them
# unescaped), except as the opening character of an unquoted value.
_SWITCH_RE = re.compile(
  r'--(?P<name>[^= \t\r\n]+)'
  r'(?:=(?:"(?P<quoted>[^"\\]+)"|(?P<unquoted>[^ \t\r\n"\'\\][^ \t\r\n"\\]*)))?'
  r'(?:[ \t\r\n]+|\Z)'
)


class _Trial(NamedTuple):
  star: bool
  trial_name: str
  group_name: str


class _Param(NamedTuple):
  key: str
  value: str


class _TrialParams(NamedTuple):
  trial_name: str
  group_name: str
  params: list[_Param]


class _Feature(NamedTuple):
  star: bool
  key: str
  value: str | None


VariationsCmd = dict[str, Any]


def _ParseForceFieldTrials(data: str) -> list[_Trial]:
  """Parses --force-fieldtrials switch value string.

  The switch value string is parsed to a list of _Trial objects.
  """
  items = data.removesuffix('/').split('/')
  if len(items) % 2 != 0:
    raise ValueError('odd number of items in --force-fieldtrials value')
  trial_names = items[0::2]
  group_names = items[1::2]
  results: list[_Trial] = []
  for trial_name, group_name in zip(trial_names, group_names):
    star = False
    if trial_name.startswith('*'):
      star = True
      trial_name = trial_name[1:]
    if not trial_name or not group_name:
      raise ValueError('Empty trial or group name in --force-fieldtrials')
    results.append(_Trial(star, trial_name, group_name))
  return results


def _BuildForceFieldTrialsSwitchValue(trials: Sequence[_Trial]) -> str:
  """Generates --force-fieldtrials switch value string.

  This is the opposite of _ParseForceFieldTrials().

  Args:
      trials: A list of _Trial objects from which the switch value string
          is generated.
  """
  return ''.join(
    '%s%s/%s/' % ('*' if trial.star else '', trial.trial_name, trial.group_name)
    for trial in trials
  )


def _ParseForceFieldTrialParams(data: str) -> list[_TrialParams]:
  """Parses --force-fieldtrial-params switch value string.

  The switch value string is parsed to a list of _TrialParams objects.

  Format is trial_name.group_name:param0/value0/.../paramN/valueN.
  """
  if any(c.isspace() for c in data):
    raise ValueError(
      'Whitespace not allowed in --%s' % _FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME
    )
  items = data.split(',')
  results: list[_TrialParams] = []
  for item in items:
    tokens = item.split(':')
    if len(tokens) != 2:
      raise ValueError(
        'Wrong format, expected trial_name.group_name:'
        'p0/v0/.../pN/vN, got %s' % item
      )
    trial_group = tokens[0].split('.')
    if len(trial_group) != 2:
      raise ValueError(
        'Wrong format, expected trial_name.group_name, got %s' % tokens[0]
      )
    trial_name, group_name = trial_group
    if not trial_name or trial_name.startswith('*') or not group_name:
      raise ValueError('Wrong field trial params format: %s' % item)
    params = tokens[1].split('/')
    if len(params) < 2 or len(params) % 2 != 0:
      raise ValueError(
        'Field trial params should be param/value pairs %s' % tokens[1]
      )
    pairs: list[_Param] = []
    for i in range(0, len(params), 2):
      if not params[i]:
        raise ValueError('Empty param key in %s' % item)
      pairs.append(_Param(key=params[i], value=params[i + 1]))
    results.append(_TrialParams(trial_name, group_name, pairs))
  return results


def _BuildForceFieldTrialParamsSwitchValue(
  trials: Sequence[_TrialParams],
) -> str:
  """Generates --force-fieldtrial-params switch value string.

  This is the opposite of _ParseForceFieldTrialParams().

  Args:
      trials: A list of _TrialParams objects from which the switch value
          string is generated.
  """
  return ','.join(
    '%s.%s:%s'
    % (
      trial.trial_name,
      trial.group_name,
      '/'.join('%s/%s' % (param.key, param.value) for param in trial.params),
    )
    for trial in trials
  )


def _ValidateForceFieldTrialsAndParams(
  trials: Sequence[_Trial], params: Sequence[_TrialParams]
) -> None:
  """Checks if all params have corresponding field trials specified.

  |trials| comes from --force-fieldtrials switch, |params| comes from
  --force-fieldtrial-params switch.
  """
  if len(params) > len(trials):
    raise ValueError(
      "params size (%d) larger than trials size (%d)"
      % (len(params), len(trials))
    )
  # Params are URL encoded, so we need to decode spaces as well. Unquote_plus
  # acts like unquote but also decodes + into spaces.
  # See https://docs.python.org/3/library/urllib.parse.html#urllib.parse.unquote_plus
  trial_groups = {trial.trial_name: trial.group_name for trial in trials}
  for param in params:
    trial_name = urllib.parse.unquote_plus(param.trial_name)
    group_name = urllib.parse.unquote_plus(param.group_name)
    if trial_name not in trial_groups:
      raise ValueError("Fail to find trial_name %s in trials" % trial_name)
    if group_name != trial_groups[trial_name]:
      raise ValueError(
        "group_name mismatch for trial_name %s, %s vs %s"
        % (trial_name, group_name, trial_groups[trial_name])
      )


def _SplitFieldTrials(
  trials: Sequence[_Trial], trial_params: Sequence[_TrialParams]
) -> list[VariationsCmd]:
  """Splits (--force-fieldtrials, --force-fieldtrial-params) pair to two pairs.

  Note that any list in the output pairs could be empty, depending on the
  number of elements in the input lists.
  """
  middle = (len(trials) + 1) // 2
  params = {
    urllib.parse.unquote_plus(trial.trial_name): trial for trial in trial_params
  }

  trials_first = list(trials[:middle])
  params_first: list[_TrialParams] = []
  for trial in trials_first:
    if trial.trial_name in params:
      params_first.append(params[trial.trial_name])

  trials_second = list(trials[middle:])
  params_second: list[_TrialParams] = []
  for trial in trials_second:
    if trial.trial_name in params:
      params_second.append(params[trial.trial_name])

  return [
    {
      _FORCE_FIELD_TRIALS_SWITCH_NAME: trials_first,
      _FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME: params_first,
    },
    {
      _FORCE_FIELD_TRIALS_SWITCH_NAME: trials_second,
      _FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME: params_second,
    },
  ]


def _ParseFeatureListString(data: str, is_disable: bool) -> list[_Feature]:
  """Parses --enable/--disable-features switch value string.

  The switch value string is parsed to a list of _Feature objects.

  Args:
      data: --enable-features or --disable-features switch value string.
      is_disable: Parses --disable-features switch value string if True;
          --enable-features switch value string if False.
  """
  items = data.split(',')
  results: list[_Feature] = []
  for item in items:
    pair = item.split('<', 1)
    feature = pair[0]
    value: str | None = None
    if len(pair) > 1:
      value = pair[1]
    star = feature.startswith('*')
    if star:
      if is_disable:
        raise ValueError('--disable-features should not mark a feature with *')
      feature = feature[1:]
    if not feature or any(c.isspace() for c in feature):
      raise ValueError('Invalid feature name: %r' % item)
    if value is not None and not value:
      raise ValueError('Empty trial name in feature override: %r' % item)
    results.append(_Feature(star, feature, value))
  return results


def _BuildFeaturesSwitchValue(features: Sequence[_Feature]) -> str:
  """Generates --enable/--disable-features switch value string.

  This function does the opposite of _ParseFeatureListString().

  Args:
      features: A list of _Feature objects from which the switch value string
          is generated.
  """
  return ','.join(
    '%s%s%s'
    % (
      '*' if feature.star else '',
      feature.key,
      '<%s' % feature.value if feature.value is not None else '',
    )
    for feature in features
  )


def _SplitFeatures(
  features: Sequence[_Feature],
  field_trials_splits: Sequence[Mapping[str, Sequence[Any]]] | None = None,
) -> tuple[list[_Feature], list[_Feature]]:
  """Splits a list of _Features objects into two lists.

  This function ensures that if a feature is associated with a specific field
  trial (by value), it stays in the same split group as that trial.

  Args:
      features: A list of _Feature objects to be split.
      field_trials_splits: A list of <=2 dictionaries, each having key
          _FORCE_FIELD_TRIALS_SWITCH_NAME mapping to a list of _Trial objects.
          This is used to keep features associated with field trials in the
          same split.

  Note that either returned list could be empty, depending on the number of
  elements in the input list, and the organized input field_trials_splits.
  """
  # Format: [ [_Feature1, _Feature2, ...], [_Feature3, ...], ... ]
  feature_groups: list[list[_Feature]] = []
  # Format: { feature_value1:group_index1, feature_value2: group_index2, ... }
  value_to_group_index: dict[str, int] = {}

  # Group features by value, those without value gets assigned to a new group.
  for feature in features:
    if feature.value is None:
      feature_groups.append([feature])
    else:
      if feature.value in value_to_group_index:
        feature_groups[value_to_group_index[feature.value]].append(feature)
      else:
        feature_groups.append([feature])
        value_to_group_index[feature.value] = len(feature_groups) - 1

  # Extract trial names from the split field trials.
  trials_splits: list[set[str]] = []
  if field_trials_splits:
    trials_splits.append(
      set(
        t.trial_name
        for t in field_trials_splits[0].get(_FORCE_FIELD_TRIALS_SWITCH_NAME, [])
      )
    )
    trials_splits.append(
      set(
        t.trial_name
        for t in field_trials_splits[1].get(_FORCE_FIELD_TRIALS_SWITCH_NAME, [])
      )
    )
  else:
    trials_splits = [set(), set()]

  results: list[list[_Feature]] = [[], []]

  # Assign features into the same split with associated field_trials.
  for group in feature_groups:
    value = group[0].value
    for i in range(2):
      if value in trials_splits[i]:
        results[i].extend(group)
        feature_groups.remove(group)
        break

  # The rest of features are split into results, balancing with best-effort.
  for group in feature_groups:
    i = 0 if results[0] <= results[1] else 1
    results[i].extend(group)

  return results[0], results[1]


def _ParseVariationsOverrideCountry(data: str) -> str:
  """Parses --variations-override-country switch value string."""
  if any(c.isspace() for c in data):
    raise ValueError(
      'Whitespace not allowed in --%s'
      % _VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME
    )
  return data


def _BuildVariationsOverrideCountrySwitchValue(country: str) -> str:
  """Generates --variations-override-country switch value string."""
  return country


# Ordered mapping from allowlisted switch name to (parser_fn, builder_fn).
_SWITCH_SPECS: dict[str, tuple[Callable[[str], Any], Callable[[Any], str]]] = {
  _FORCE_FIELD_TRIALS_SWITCH_NAME: (
    _ParseForceFieldTrials,
    _BuildForceFieldTrialsSwitchValue,
  ),
  _FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME: (
    _ParseForceFieldTrialParams,
    _BuildForceFieldTrialParamsSwitchValue,
  ),
  _ENABLE_FEATURES_SWITCH_NAME: (
    lambda value: _ParseFeatureListString(value, is_disable=False),
    _BuildFeaturesSwitchValue,
  ),
  _DISABLE_FEATURES_SWITCH_NAME: (
    lambda value: _ParseFeatureListString(value, is_disable=True),
    _BuildFeaturesSwitchValue,
  ),
  _VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME: (
    _ParseVariationsOverrideCountry,
    _BuildVariationsOverrideCountrySwitchValue,
  ),
}


def ParseCommandLineSwitchesString(data: str) -> dict[str, str]:
  """Parses variations command line switches string into a dictionary.

  Only allowlisted variations switches are accepted.

  Format: { switch1:value1, switch2:value2, ..., switchN:valueN }.
  """
  switch_data: dict[str, str] = {}
  data = data.strip(' \t\r\n')
  pos = 0
  while pos < len(data):
    match = _SWITCH_RE.match(data, pos)
    if not match:
      raise ValueError('Invalid switch syntax near %r' % data[pos : pos + 40])
    pos = match.end()
    switch_name = match.group('name')
    switch_value = match.group('quoted') or match.group('unquoted')
    if switch_name == _DISABLE_FIELD_TRIAL_CONFIG_SWITCH_NAME:
      if switch_value is not None:
        raise ValueError(
          '--%s does not take a value' % _DISABLE_FIELD_TRIAL_CONFIG_SWITCH_NAME
        )
      continue
    if switch_name not in _SWITCH_SPECS:
      raise ValueError('Unexpected switch: %r' % ('--' + switch_name))
    if switch_value is None:
      raise ValueError(
        'Wrong format, expected name=value, got %r' % switch_name
      )
    if switch_name in switch_data:
      raise ValueError('Duplicate switch: --%s' % switch_name)
    if not switch_value.isprintable():
      raise ValueError(
        'Non-printable character not allowed in --%s' % switch_name
      )
    if (
      switch_name == _FORCE_FIELD_TRIALS_SWITCH_NAME
      and not switch_value.endswith('/')
    ):
      # Older versions of Chrome do not include '/' in the end, but newer
      # versions do.
      # TODO(zmo): Verify if '/' is included in the end, older versions of
      # Chrome can still accept such switch.
      switch_value = switch_value + '/'
    switch_data[switch_name] = switch_value
  return switch_data


def ParseVariationsCmdFromString(input_string: str) -> VariationsCmd:
  """Parses commandline switches string into internal representation.

  Commandline switches string comes from chrome://version/?show-variations-cmd.
  Currently we parse the following five command line switches:
    --force-fieldtrials
    --force-fieldtrial-params
    --enable-features
    --disable-features
    --variations-override-country
  """
  switch_data = ParseCommandLineSwitchesString(input_string)
  results: VariationsCmd = {}
  for switch_name, switch_value in switch_data.items():
    if switch_name not in _SWITCH_SPECS:
      raise ValueError(
        'Unexpected: %r' % ('--' + switch_name + '=' + switch_value)
      )
    parser, builder = _SWITCH_SPECS[switch_name]
    results[switch_name] = parser(switch_value)
    assert switch_value == builder(results[switch_name])
  if (
    _FORCE_FIELD_TRIALS_SWITCH_NAME in results
    and _FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME in results
  ):
    _ValidateForceFieldTrialsAndParams(
      results[_FORCE_FIELD_TRIALS_SWITCH_NAME],
      results[_FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME],
    )
  return results


def ParseVariationsCmdFromFile(filename: str) -> VariationsCmd:
  """Parses commandline switches string into internal representation.

  Same as ParseVariationsCmdFromString(), except the commandline switches
  string comes from a file.
  """
  with open(filename, 'r') as f:
    data = f.read()
  return ParseVariationsCmdFromString(data)


def VariationsCmdToStrings(
  data: Mapping[str, Any], quote: bool = True
) -> list[str]:
  """Converts a dictionary of {switch_name:switch_value} to a list of strings.

  Each string is in the format of '--switch_name="switch_value"' when |quote|
  is True, or '--switch_name=switch_value' when |quote| is False.

  Args:
      data: Input data dictionary. Keys are commandline switches:
        'force-fieldtrials'
        'force-fieldtrial-params'
        'enable-features'
        'disable-features'
        'variations-override-country'
      quote: Whether to wrap each switch value in double quotes.

  Returns:
      A list of strings.
  """
  fmt = '--%s="%s"' if quote else '--%s=%s'
  return [
    fmt % (name, builder(data[name]))
    for name, (_, builder) in _SWITCH_SPECS.items()
    if data.get(name)
  ]


def SplitVariationsCmd(
  results: Mapping[str, Any],
) -> list[VariationsCmd]:
  """Splits internal representation of commandline switches into two.

  This function can be called recursively when bisecting a set of experiments
  until one is identified to be responsble for a certain browser behavior.

  The commandline switches come from chrome://version/?show-variations-cmd.
  """
  enable_features = results.get(_ENABLE_FEATURES_SWITCH_NAME, [])
  disable_features = results.get(_DISABLE_FEATURES_SWITCH_NAME, [])
  field_trials = results.get(_FORCE_FIELD_TRIALS_SWITCH_NAME, [])
  field_trial_params = results.get(_FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME, [])
  variation_country = results.get(_VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME, '')
  field_trials_splits = _SplitFieldTrials(field_trials, field_trial_params)
  enable_features_splits = _SplitFeatures(enable_features, field_trials_splits)
  disable_features_splits = _SplitFeatures(
    disable_features, field_trials_splits
  )
  splits: list[VariationsCmd] = []
  for index in range(2):
    cmd_line: VariationsCmd = {}
    cmd_line.update(field_trials_splits[index])
    cmd_line[_ENABLE_FEATURES_SWITCH_NAME] = enable_features_splits[index]
    cmd_line[_DISABLE_FEATURES_SWITCH_NAME] = disable_features_splits[index]
    splits.append(cmd_line)
  if variation_country:
    # Attach the variation country only to non-empty halves (or solely to the
    # first split if no trials or features are present) so an empty half stays
    # empty and bisection terminates.
    has_non_empty_split = False
    for cmd_line in splits:
      if any(cmd_line.values()):
        cmd_line[_VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME] = variation_country
        has_non_empty_split = True
    if not has_non_empty_split:
      splits[0][_VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME] = variation_country
  return splits


def SplitVariationsCmdFromString(input_string: str) -> list[str]:
  """Splits commandline switches.

  This function can be called recursively when bisecting a set of experiments
  until one is identified to be responsble for a certain browser behavior.

  Same as SplitVariationsCmd(), except data comes from a string rather than
  an internal representation.

  Args:
      input_string: Variations string to be split.

  Returns:
      If input can be split, returns a list of two strings, each is half of
      the input variations cmd; otherwise, returns a list of one string.
  """
  data = ParseVariationsCmdFromString(input_string)
  splits = SplitVariationsCmd(data)
  results: list[str] = []
  for split in splits:
    cmd_list = VariationsCmdToStrings(split)
    if cmd_list:
      results.append(' '.join(cmd_list))
  return results


def SplitVariationsCmdFromFile(
  input_filename: str, output_dir: str | None = None
) -> list[str]:
  """Splits commandline switches.

  This function can be called recursively when bisecting a set of experiments
  until one is identified to be responsble for a certain browser behavior.

  Same as SplitVariationsCmd(), except data comes from a file rather than
  an internal representation.

  Args:
      input_filename: Variations file to be split.
      output_dir: Folder to output the split variations file(s). If None,
          output to the same folder as the input_filename. If the folder
          doesn't exist, it will be created.

  Returns:
      If input can be split, returns a list of two output filenames;
      otherwise, returns a list of one output filename.
  """
  with open(input_filename, 'r') as f:
    input_string = f.read()
  splits = SplitVariationsCmdFromString(input_string)
  dirname, filename = os.path.split(input_filename)
  basename, ext = os.path.splitext(filename)
  if output_dir is None:
    output_dir = dirname
  if not os.path.exists(output_dir):
    os.makedirs(output_dir)
  split_filenames: list[str] = []
  for index in range(len(splits)):
    output_filename = "%s_%d%s" % (basename, index + 1, ext)
    output_filename = os.path.join(output_dir, output_filename)
    with open(output_filename, 'w') as output_file:
      output_file.write(splits[index])
    split_filenames.append(output_filename)
  return split_filenames


def main() -> int:
  parser = optparse.OptionParser()
  parser.add_option(
    "-f",
    "--file",
    dest="filename",
    metavar="FILE",
    help="specify a file with variations cmd for processing.",
  )
  parser.add_option(
    "--output-dir",
    dest="output_dir",
    help="specify a folder where output files are saved. "
    "If not specified, it is the folder of the input file.",
  )
  options, _ = parser.parse_args()
  if not options.filename:
    parser.error("Input file is not specificed")
  SplitVariationsCmdFromFile(options.filename, options.output_dir)
  return 0


if __name__ == '__main__':
  sys.exit(main())
