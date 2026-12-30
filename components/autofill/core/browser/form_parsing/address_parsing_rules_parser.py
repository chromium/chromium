# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# Loads and validates declarative AddressFieldParserNG YAML rules.

import collections.abc
import math
import pathlib
import sys

_SRC_PATH = pathlib.Path(__file__).resolve().parents[5]
sys.path.append(str(_SRC_PATH / 'third_party'))
import pyyaml  # noqa: E402


# YAML SafeLoader that rejects duplicate explicit mapping keys instead of
# silently overwriting earlier entries.
class _NoDuplicateKeyLoader(pyyaml.SafeLoader):
    def construct_mapping(self, node, deep=False):
        if isinstance(node, pyyaml.MappingNode):
            seen = set()
            for key_node, _ in node.value:
                # Skip merge keys so `<<: *base` can be overridden by explicit
                # keys when `super().construct_mapping` flattens the mapping.
                if key_node.tag == 'tag:yaml.org,2002:merge':
                    continue
                key = self.construct_object(key_node, deep=deep)
                if isinstance(key, collections.abc.Hashable):
                    if key in seen:
                        raise ValueError(
                            f'{str(key_node.start_mark).strip()}: '
                            f'duplicate key {key!r}'
                        )
                    seen.add(key)
        return super().construct_mapping(node, deep=deep)


# Parses YAML from `stream` safely, rejecting duplicate mapping keys.
def load_yaml(stream):
    return pyyaml.load(stream, Loader=_NoDuplicateKeyLoader)


_TOP_LEVEL_KEYS = frozenset({'default'})
_SCOPE_KEYS = frozenset(
    {
        'prefer_label',
        'skip_score',
        'tier_offsets',
        'allow_interior_empty_label_skip',
    }
)
# Canonical order of the four joint `(name, label)` match-tier offsets.
TIER_OFFSET_KEYS = (
    'name_and_high_label',
    'preferred_only',
    'other_only',
    'low_label_only',
)


def _check_dict_keys(mapping, allowed_keys, context):
    if not isinstance(mapping, dict):
        raise ValueError(
            f'{context}: expected mapping, got {type(mapping).__name__}'
        )
    unknown = sorted(str(k) for k in set(mapping.keys()) - allowed_keys)
    if unknown:
        raise ValueError(f'{context}: unknown key(s): {", ".join(unknown)}')


def _check_bool(val, context):
    if not isinstance(val, bool):
        raise ValueError(f'{context}: expected bool, got {type(val).__name__}')
    return val


def _check_float(val, context):
    # Reject booleans explicitly since `bool` subclasses `int` in Python.
    if isinstance(val, bool) or not isinstance(val, (int, float)):
        raise ValueError(
            f'{context}: expected number, got {type(val).__name__}'
        )
    result = float(val)
    if not math.isfinite(result):
        raise ValueError(f'{context}: expected finite number, got {val!r}')
    return result


# Validates that `tier_offsets` maps all four canonical tiers to finite floats.
def _parse_tier_offsets(raw, context):
    _check_dict_keys(raw, frozenset(TIER_OFFSET_KEYS), context)
    missing = [k for k in TIER_OFFSET_KEYS if k not in raw]
    if missing:
        raise ValueError(
            f'{context}: missing tier_offsets key(s): {", ".join(missing)}'
        )
    return {
        key: _check_float(val, f'{context}.{key}') for key, val in raw.items()
    }


# Validates the `default` scope from parsed YAML and returns
# `(default_scope, countries)`. Follow-up CLs extend the schema with skip
# patterns, field rules, bonuses, and per-country overrides.
#
# Expected YAML schema:
#   default:
#     prefer_label: false
#     skip_score: -0.01
#     allow_interior_empty_label_skip: true  # optional, defaults to false
#     tier_offsets:
#       name_and_high_label: 0.1
#       preferred_only: 0.05
#       other_only: 0.0
#       low_label_only: -0.05
def parse_config(raw):
    _check_dict_keys(raw, _TOP_LEVEL_KEYS, 'root')
    if 'default' not in raw:
        raise ValueError('root: missing required top-level key "default"')
    raw_default = raw['default']
    _check_dict_keys(raw_default, _SCOPE_KEYS, 'default')
    for req in ('prefer_label', 'skip_score', 'tier_offsets'):
        if req not in raw_default:
            raise ValueError(f'default: missing required key "{req}"')

    default_scope = {
        'prefer_label': _check_bool(
            raw_default['prefer_label'], 'default.prefer_label'
        ),
        'skip_score': _check_float(
            raw_default['skip_score'], 'default.skip_score'
        ),
        'tier_offsets': _parse_tier_offsets(
            raw_default['tier_offsets'], 'default.tier_offsets'
        ),
        'allow_interior_empty_label_skip': _check_bool(
            raw_default.get('allow_interior_empty_label_skip', False),
            'default.allow_interior_empty_label_skip',
        ),
    }
    return default_scope, {}
