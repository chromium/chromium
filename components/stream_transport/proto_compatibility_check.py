# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Wire-compatibility presubmit checker for Chromium proto mirrors.

TODO(crbug.com/560671416): Remove this helper (and the calling PRESUBMIT.py
checks) once automated server-to-Chromium proto sync covers both
stream_transport and browser_actuator protos.

Enforces additive-only wire compatibility on modified .proto files:
- No package name changes (breaks google.protobuf.Any type_url).
- No renumbered fields or enum values.
- No reused field or enum numbers (including previously reserved numbers).
- No removed reserved numbers or ranges.
- No deletions unless previously [deprecated = true] and now reserved.
- No field wire-type, repeated/singular, or oneof membership changes.
- No deleted messages or enums.
"""

from dataclasses import dataclass, field
import math
import re

_COMMENT_OR_STRING_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|/\*.*?\*/|//[^\n]*',
    re.DOTALL,
)
_PACKAGE_RE = re.compile(r'^package\s+([.\w]+)\s*;')
_MESSAGE_RE = re.compile(r'^(?:export\s+)?message\s+([A-Za-z_]\w*)\s*\{')
_ENUM_RE = re.compile(r'^(?:export\s+)?enum\s+([A-Za-z_]\w*)\s*\{')
_ONEOF_RE = re.compile(r'^oneof\s+([A-Za-z_]\w*)\s*\{')
_RESERVED_RE = re.compile(r'^reserved\s+(.+?)\s*;')
_FIELD_RE = re.compile(
    r'^(?:(optional|repeated|required)\s+)?'
    r'(map\s*<[^>]+>|[.\w]+)\s+'
    r'([A-Za-z_]\w*)\s*=\s*(\d+)\s*(\[.*\])?\s*;'
)
_ENUM_VAL_RE = re.compile(r'^([A-Za-z_]\w*)\s*=\s*(-?\d+)\s*(\[.*\])?\s*;')
_DEPRECATED_RE = re.compile(r'\bdeprecated\s*=\s*true\b')
_INT_RE = re.compile(r'^-?\d+$')
_RANGE_RE = re.compile(r'^(-?\d+)\s+to\s+(-?\d+|max)$')
_SKIP_PREFIXES = (
    'option ',
    'import ',
    'syntax ',
    'edition ',
    'extensions ',
    'extend ',
)


@dataclass(frozen=True)
class _Entry:
    name: str
    number: int
    kind: str  # Field type (with 'repeated ' prefix) or '' for enum values.
    deprecated: bool
    oneof: str = ''


@dataclass
class _Block:
    by_number: dict = field(default_factory=dict)
    by_name: dict = field(default_factory=dict)
    # List of (start, end) inclusive intervals; end is math.inf for `N to max`.
    reserved: list = field(default_factory=list)


def _ParseReserved(expr):
    intervals = []
    for part in expr.split(','):
        tok = part.strip()
        if _INT_RE.match(tok):
            num = int(tok)
            intervals.append((num, num))
        elif m := _RANGE_RE.match(tok):
            start = int(m.group(1))
            end = math.inf if m.group(2) == 'max' else int(m.group(2))
            if start <= end:
                intervals.append((start, end))
    return intervals


def _NormalizeIntervals(intervals):
    if not intervals:
        return []
    ordered = sorted(intervals)
    merged = [ordered[0]]
    for start, end in ordered[1:]:
        prev_s, prev_e = merged[-1]
        if start <= prev_e + 1:
            merged[-1] = (prev_s, max(prev_e, end))
        else:
            merged.append((start, end))
    return merged


def _IsReserved(intervals, num):
    return any(start <= num <= end for start, end in intervals)


def _IsIntervalCovered(iv, normalized_intervals):
    old_s, old_e = iv
    return any(
        new_s <= old_s and old_e <= new_e
        for new_s, new_e in normalized_intervals
    )


def _FormatInterval(iv):
    start, end = iv
    if math.isinf(end):
        return f'range {start} to max'
    if start == end:
        return f'number {start}'
    return f'range {start} to {end}'


def _StripComments(text):
    def _Replace(m):
        s = m.group(0)
        return s if s[0] in ('"', "'") else ' '

    return _COMMENT_OR_STRING_RE.sub(_Replace, text)


def _Tokenize(text):
    text = _StripComments(text)
    tokens, buf, depth = [], [], 0
    quote, escaped = None, False
    for ch in text:
        if quote is not None:
            buf.append(ch)
            if escaped:
                escaped = False
            elif ch == '\\':
                escaped = True
            elif ch == quote:
                quote = None
        elif ch in ('"', "'"):
            quote = ch
            buf.append(ch)
        elif ch == '[':
            depth += 1
            buf.append(ch)
        elif ch == ']':
            depth = max(0, depth - 1)
            buf.append(ch)
        elif depth == 0 and ch in '{};':
            if ch != '}':
                buf.append(ch)
            stmt = ' '.join(''.join(buf).split())
            if stmt:
                tokens.append(stmt)
            if ch == '}':
                tokens.append('}')
            buf = []
        else:
            buf.append(ch)
    return tokens


def _ParseProto(text):
    messages, enums, stack, package = {}, {}, [], ''

    def _Prefix():
        for k, n in reversed(stack):
            if k in ('message', 'enum'):
                return n
        return ''

    def _CurMsg():
        for k, n in reversed(stack):
            if k == 'message':
                return messages[n]
            if k != 'oneof':
                return None
        return None

    for stmt in _Tokenize(text):
        if stmt == '}':
            if stack:
                stack.pop()
        elif not stack and (m := _PACKAGE_RE.match(stmt)):
            package = m.group(1)
        elif m := _MESSAGE_RE.match(stmt):
            prefix = _Prefix()
            q = f'{prefix}.{m.group(1)}' if prefix else m.group(1)
            messages.setdefault(q, _Block())
            stack.append(('message', q))
        elif m := _ENUM_RE.match(stmt):
            prefix = _Prefix()
            q = f'{prefix}.{m.group(1)}' if prefix else m.group(1)
            enums.setdefault(q, _Block())
            stack.append(('enum', q))
        elif m := _ONEOF_RE.match(stmt):
            stack.append(('oneof', m.group(1)))
        elif stmt.endswith('{'):
            stack.append(('other', ''))
        elif m := _RESERVED_RE.match(stmt):
            target = (
                enums[stack[-1][1]]
                if stack and stack[-1][0] == 'enum'
                else _CurMsg()
            )
            if target is not None:
                target.reserved.extend(_ParseReserved(m.group(1)))
        elif stmt.startswith(_SKIP_PREFIXES):
            continue
        elif stack and stack[-1][0] == 'enum':
            if m := _ENUM_VAL_RE.match(stmt):
                e = _Entry(
                    m.group(1),
                    int(m.group(2)),
                    '',
                    bool(_DEPRECATED_RE.search(m.group(3) or '')),
                )
                blk = enums[stack[-1][1]]
                blk.by_number[e.number] = blk.by_name[e.name] = e
        elif (blk := _CurMsg()) is not None:
            if m := _FIELD_RE.match(stmt):
                ftype = ''.join(m.group(2).split())
                kind = (
                    f'repeated {ftype}' if m.group(1) == 'repeated' else ftype
                )
                oneof = (
                    stack[-1][1] if stack and stack[-1][0] == 'oneof' else ''
                )
                e = _Entry(
                    m.group(3),
                    int(m.group(4)),
                    kind,
                    bool(_DEPRECATED_RE.search(m.group(5) or '')),
                    oneof=oneof,
                )
                blk.by_number[e.number] = blk.by_name[e.name] = e

    return messages, enums, package


def _DiffBlocks(path, label, old_blocks, new_blocks, check_type):
    errors = []
    for name, old_blk in sorted(old_blocks.items()):
        if name not in new_blocks:
            errors.append(f'{path}: {label} {name} was deleted.')
            continue
        new_blk = new_blocks[name]
        old_reserved = _NormalizeIntervals(old_blk.reserved)
        new_reserved = _NormalizeIntervals(new_blk.reserved)
        for num, old_e in sorted(old_blk.by_number.items()):
            new_by_num = new_blk.by_number.get(num)
            new_by_name = new_blk.by_name.get(old_e.name)
            if new_by_num is not None:
                if new_by_num.name != old_e.name:
                    errors.append(
                        f'{path}: {name} number {num} changed name from '
                        f'"{old_e.name}" to "{new_by_num.name}".'
                    )
                elif check_type and new_by_num.kind != old_e.kind:
                    errors.append(
                        f'{path}: {name}.{old_e.name} (={num}) changed type '
                        f'from "{old_e.kind}" to "{new_by_num.kind}".'
                    )
                elif check_type and new_by_num.oneof != old_e.oneof:
                    errors.append(
                        f'{path}: {name}.{old_e.name} (={num}) changed oneof '
                        f'from "{old_e.oneof}" to "{new_by_num.oneof}".'
                    )
            elif new_by_name is not None:
                errors.append(
                    f'{path}: {name}.{old_e.name} was renumbered from {num} '
                    f'to {new_by_name.number}.'
                )
            elif not (old_e.deprecated and _IsReserved(new_reserved, num)):
                errors.append(
                    f'{path}: {name}.{old_e.name} (={num}) was deleted. '
                    f'Deprecate first and add "reserved {num};" before removal.'
                )
        for num, reused in sorted(new_blk.by_number.items()):
            if _IsReserved(old_reserved, num):
                errors.append(
                    f'{path}: {name}.{reused.name} reuses reserved {label} '
                    f'number {num}.'
                )
        for iv in old_reserved:
            if not _IsIntervalCovered(iv, new_reserved):
                if iv[0] == iv[1] and iv[0] in new_blk.by_number:
                    continue
                errors.append(
                    f'{path}: {name} reserved {label} {_FormatInterval(iv)} '
                    f'was removed.'
                )
    return errors


def CheckProtoWireCompatibility(input_api, output_api):
    """Ensures modified .proto files are additive-only."""
    if input_api.no_diffs:
        return []
    errors = []
    for f in input_api.AffectedFiles(include_deletes=False):
        path = f.LocalPath()
        if not path.endswith('.proto') or f.Action() == 'A':
            continue
        old_msgs, old_enums, old_pkg = _ParseProto('\n'.join(f.OldContents()))
        new_msgs, new_enums, new_pkg = _ParseProto('\n'.join(f.NewContents()))
        if old_pkg != new_pkg:
            errors.append(
                f'{path}: package changed from "{old_pkg}" to "{new_pkg}".'
            )
        errors.extend(
            _DiffBlocks(path, 'message', old_msgs, new_msgs, check_type=True)
        )
        errors.extend(
            _DiffBlocks(path, 'enum', old_enums, new_enums, check_type=False)
        )
    if errors:
        return [
            output_api.PresubmitError(
                'Wire-incompatible proto change detected (must be '
                'additive-only):',
                items=errors,
            )
        ]
    return []
