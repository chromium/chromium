# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Config loader and matcher for `create_update_cl.toml` blocked updates."""

from dataclasses import dataclass
import os
import re
import sys
from typing import Dict, List, Optional
import toml

THIS_DIR = os.path.dirname(__file__)
CHROMIUM_DIR = os.path.normpath(os.path.join(THIS_DIR, '..', '..'))
CRATES_DIR = os.path.join(
    CHROMIUM_DIR, 'third_party', 'rust', 'chromium_crates_io'
)
CREATE_UPDATE_CL_CONFIG = os.path.join(THIS_DIR, 'create_update_cl.toml')

if CRATES_DIR not in sys.path:
    sys.path.append(CRATES_DIR)
import crate_utils

# Chromium crate epoch (`v9`, `v0_14`, `v0_0_3`) matching
# `crate_utils.ConvertCrateIdToCrateEpoch`.
_EPOCH_RE = re.compile(r'^v(?:[1-9]\d*|0_[1-9]\d*|0_0_\d+)$')
# Exact Cargo semver version (`8.7.0`, `1.0.0-alpha.1`).
_EXACT_VERSION_RE = re.compile(
    r'^\d+\.\d+\.\d+(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$'
)


@dataclass(frozen=True)
class BlockedUpdate:
    crate_name: str
    to_spec: str
    bug: str
    from_spec: Optional[str] = None


def _ValidateVersionSpec(spec: str) -> str:
    if not isinstance(spec, str):
        raise ValueError(f'Invalid version spec: {spec!r}')
    spec = spec.strip()
    if (
        spec != '*'
        and not _EPOCH_RE.match(spec)
        and not _EXACT_VERSION_RE.match(spec)
    ):
        raise ValueError(
            f'Invalid version spec {spec!r}: expected an epoch '
            '(e.g. "v9", "v0_14", "v0_0_3"), exact version (e.g. "8.7.0"), '
            'or "*"'
        )
    return spec


def _VersionSpecMatches(spec: str, crate_id: str) -> bool:
    """Returns whether `crate_id` matches an epoch, exact version, or `*`."""
    spec = _ValidateVersionSpec(spec)
    if spec == '*':
        return True
    if _EPOCH_RE.match(spec):
        return crate_utils.ConvertCrateIdToCrateEpoch(crate_id) == spec
    return crate_utils.ConvertCrateIdToCrateVersion(crate_id) == spec


def _RequireNonEmptyStr(entry: dict, key: str, label: str) -> str:
    value = entry.get(key)
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f'{label} missing or invalid `{key}`')
    return value.strip()


def _ParseBlockedEntry(crate_name: str, idx: int, entry) -> BlockedUpdate:
    label = f'blocked_updates.{crate_name}[{idx}]'
    if not isinstance(entry, dict):
        raise ValueError(f'{label} must be a table')
    unknown = sorted(set(entry) - {'to', 'from', 'bug'})
    if unknown:
        raise ValueError(f'{label} has unknown key(s): {", ".join(unknown)}')
    to_spec = _ValidateVersionSpec(_RequireNonEmptyStr(entry, 'to', label))
    bug = _RequireNonEmptyStr(entry, 'bug', label)
    from_spec = None
    if 'from' in entry:
        from_spec = _ValidateVersionSpec(
            _RequireNonEmptyStr(entry, 'from', label)
        )
    return BlockedUpdate(crate_name, to_spec, bug, from_spec)


def LoadBlockedUpdates(
    config_path: str = CREATE_UPDATE_CL_CONFIG,
) -> Dict[str, List[BlockedUpdate]]:
    """Loads `[blocked_updates]` entries from `create_update_cl.toml`."""
    if not os.path.exists(config_path):
        return {}
    with open(config_path, encoding='utf-8') as f:
        data = toml.load(f)
    unknown_top = sorted(set(data) - {'blocked_updates'})
    if unknown_top:
        raise ValueError(
            'Unknown top-level key(s) in create_update_cl.toml: '
            f'{", ".join(unknown_top)}'
        )
    raw_table = data.get('blocked_updates', {})
    if not isinstance(raw_table, dict):
        raise ValueError('[blocked_updates] must be a table')
    result: Dict[str, List[BlockedUpdate]] = {}
    for crate_name, entries in raw_table.items():
        if not isinstance(entries, list):
            raise ValueError(
                f'blocked_updates.{crate_name} must be an array of tables'
            )
        parsed = [
            _ParseBlockedEntry(crate_name, i, e) for i, e in enumerate(entries)
        ]
        if parsed:
            result[crate_name] = parsed
    return result


def FindBlockedUpdate(
    old_crate_id: str,
    new_crate_id: str,
    blocked_updates: Optional[Dict[str, List[BlockedUpdate]]] = None,
) -> Optional[BlockedUpdate]:
    """Returns the first matching `BlockedUpdate`, or `None`."""
    if blocked_updates is None:
        blocked_updates = LoadBlockedUpdates()
    crate_name = crate_utils.ConvertCrateIdToCrateName(old_crate_id)
    assert crate_name == crate_utils.ConvertCrateIdToCrateName(new_crate_id)
    entries = blocked_updates.get(crate_name)
    if not entries:
        return None
    for entry in entries:
        if not _VersionSpecMatches(entry.to_spec, new_crate_id):
            continue
        if entry.from_spec and not _VersionSpecMatches(
            entry.from_spec, old_crate_id
        ):
            continue
        return entry
    return None
