# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Determines the default values in tests of features and params from the field
trial testing config, //testing/variations/fieldtrial_testing_config.json.
"""

import json
import math
import os
from typing import Dict, List, NamedTuple, Optional, Sequence

import models

# Field trial testing config values are written into string literals of the
# generated Java code, e.g. Map.entry(FooParam.NAME, "<value>").
# For the code to compile, and for the Java string to equal the config value,
# these characters must be escaped:
# * '"' and '\', which would end the literal or start an escape sequence. For
#   example, the value C:\temp would become C:<tab>emp.
# * Newlines and carriage returns, which would leave the literal unclosed.
# The other characters below, and other control characters (with octal escape
# sequences), are allowed in literals, but are escaped so that the generated
# code has no invisible characters.
_JAVA_ESCAPES = {
    '\b': r'\b',
    '\t': r'\t',
    '\n': r'\n',
    '\f': r'\f',
    '\r': r'\r',
    '"': r'\"',
    '\\': r'\\',
}


class _FeatureOverride(NamedTuple):
    """How the field trial testing config overrides a feature."""

    # The study whose experiment overrides the feature.
    study: str
    enabled: bool
    # The params of the experiment.
    params: Dict[str, str]


def _platform(is_desktop_android: bool, is_webview: bool) -> str:
    if is_webview:
        return 'android_webview'
    if is_desktop_android:
        return 'android_desktop'
    return 'android'


def _choose_experiment(
    study_configs: List[dict], platform: str, form_factor: str
) -> Optional[dict]:
    """Returns the experiment of the first study config that lists `platform`
    and matches `form_factor`, or None if there is none.
    """
    for study_config in study_configs:
        if platform not in study_config.get('platforms', []):
            continue
        form_factors = study_config.get('form_factors', [])
        if form_factors and form_factor not in form_factors:
            continue
        experiments = study_config.get('experiments', [])
        if experiments:
            return experiments[0]
    return None


def _read_overrides(
    path: str, display_path: str, platform: str, form_factor: str
) -> Dict[str, _FeatureOverride]:
    """Returns the overrides of features, by feature name, that the field trial
    testing config at `path` applies on `platform`, on a device with
    `form_factor`.

    Like AssociateDefaultFieldTrialConfig() in
    //components/variations/field_trial_config/field_trial_util.cc:
    * Each study applies the experiment of the first study config that lists
      the platform and matches the form factor. Other filters, such as
      is_low_end_device and min_os_version, are ignored.
    * Studies are applied in order of their names. An experiment that enables
      or disables a feature that an earlier study already overrides is skipped
      entirely, including its other features and its params.
    """
    try:
        with open(path, encoding='utf-8') as f:
            config = json.load(f)
    except ValueError as e:
        raise models.GeneratorError(
            [
                f'{display_path}: error: Cannot read the field trial testing '
                f'config: {e}'
            ]
        ) from e

    overrides = {}
    for study in sorted(config):
        experiment = _choose_experiment(config[study], platform, form_factor)
        if experiment is None:
            continue
        enable_features = experiment.get('enable_features', [])
        disable_features = experiment.get('disable_features', [])
        features = enable_features + disable_features
        if any(feature in overrides for feature in features):
            continue
        params = experiment.get('params', {})
        # Enabled features are registered first, and only the first override
        # of a feature takes effect, in case an experiment lists it twice.
        for feature in enable_features:
            overrides.setdefault(feature, _FeatureOverride(study, True, params))
        for feature in disable_features:
            overrides.setdefault(
                feature, _FeatureOverride(study, False, params)
            )
    return overrides


def _is_valid_value(param_type: models.ParamType, value: str) -> bool:
    """Whether `value` can be parsed as a param of type `param_type`. Python's
    int() and float() accept some values that C++ ignores, e.g. " 5".
    """
    if param_type.name == 'Boolean':
        # Unlike Java, C++ only accepts lowercase values.
        return value in ('true', 'false')
    try:
        if param_type.name == 'Int':
            int(value)
        elif param_type.name == 'Double':
            float(value)
    except ValueError:
        return False
    return True


def _java_string_content(value: str) -> str:
    """Returns the content of a Java string literal whose value is the field
    trial testing config value `value` (see _JAVA_ESCAPES).
    """
    parts = []
    for c in value:
        if c in _JAVA_ESCAPES:
            parts.append(_JAVA_ESCAPES[c])
        elif ord(c) < 0x20 or ord(c) == 0x7F:
            parts.append(f'\\{ord(c):03o}')
        else:
            parts.append(c)
    return ''.join(parts)


def _default_value_content(
    value: Optional[models.ParamValue],
) -> Optional[str]:
    """Returns the default value of a param as the content of a Java string
    literal, or None if it is unknown.
    """
    # bool is checked first because it is a subclass of int.
    if isinstance(value, bool):
        return 'true' if value else 'false'
    if isinstance(value, int):
        return str(value)
    if isinstance(value, float):
        # Java's Double.valueOf() doesn't accept "inf" or "nan".
        return repr(value) if math.isfinite(value) else None
    # Unlike config values, string default values are already escaped, since
    # cpp_parser._param_value() keeps them as written in the C++ string
    # literal, like feature and param names. Escaping them again would double
    # their backslashes.
    return value


def default_values_in_tests(
    path: str,
    display_path: str,
    is_desktop_android: bool,
    is_webview: bool,
    features: Sequence[models.ResolvedFeature],
    params: Sequence[models.ResolvedParam],
) -> Optional[models.DefaultValuesInTests]:
    """Returns the default values in tests of `features` and `params`: their
    values in the field trial testing config at `path` for the platform of the
    build, or else their default values in their C++ definitions. Returns None
    if `path` doesn't exist. Errors refer to the config as `display_path`.

    Raises GeneratorError listing every feature and param whose value is in
    neither, and every config value that can't be parsed as the type of its
    param.
    """
    if not os.path.isfile(path):
        return None
    platform = _platform(is_desktop_android, is_webview)
    # Desktop Android builds are assumed to run on desktops, and other builds
    # on phones. Like at runtime, this includes WebView.
    form_factor = 'desktop' if is_desktop_android else 'phone'
    overrides = _read_overrides(path, display_path, platform, form_factor)

    errors = []
    feature_values = []
    for feature in features:
        override = overrides.get(feature.feature_name)
        if override is not None:
            feature_values.append((feature, override.enabled))
        elif feature.default_value is not None:
            feature_values.append((feature, feature.default_value))
        else:
            entry = feature.entry
            definition = feature.definition
            errors.append(
                f'{entry.source_path}:{entry.line}: error: Cannot determine '
                f'the default value in tests of "{entry.written}": the '
                f'default state in its definition ({definition.path}:'
                f'{definition.line}) is unknown, and {display_path} doesn\'t '
                f'override feature "{feature.feature_name}" on platform '
                f'"{platform}". Please write the default state as '
                f'base::FEATURE_ENABLED_BY_DEFAULT or '
                f'base::FEATURE_DISABLED_BY_DEFAULT, or add an entry for this '
                f'feature in {display_path}.'
            )

    param_values = []
    for param in params:
        entry = param.entry
        where = f'{entry.source_path}:{entry.line}'
        override = overrides.get(param.feature_name)
        value = None
        # Like at runtime, the params of an experiment only apply to the
        # features that it enables.
        if override is not None and override.enabled:
            value = override.params.get(param.param_name)
        # Like in C++, an empty value of a non-string param means the default
        # value.
        if value == '' and param.param_type.name != 'String':
            value = None
        if value is not None:
            if _is_valid_value(param.param_type, value):
                param_values.append((param, _java_string_content(value)))
            else:
                errors.append(
                    f'{where}: error: Study "{override.study}" in '
                    f'{display_path} sets param "{param.param_name}" of '
                    f'feature "{param.feature_name}" to "{value}" on platform '
                    f'"{platform}", which is not a valid '
                    f'{param.param_type.java_type}.'
                )
            continue
        default_value = _default_value_content(param.default_value)
        if default_value is not None:
            param_values.append((param, default_value))
        else:
            definition = param.definition
            errors.append(
                f'{where}: error: Cannot determine the default value in tests '
                f'of "{entry.written}": the default value in its definition '
                f'({definition.path}:{definition.line}) is unknown, and '
                f'{display_path} doesn\'t set param "{param.param_name}" of '
                f'feature "{param.feature_name}" on platform "{platform}". '
                f'Please write the default value as a literal, or add an entry '
                f'for this param in {display_path}.'
            )

    if errors:
        raise models.GeneratorError(errors)
    return models.DefaultValuesInTests(
        platform=platform,
        features=tuple(feature_values),
        params=tuple(param_values),
    )
