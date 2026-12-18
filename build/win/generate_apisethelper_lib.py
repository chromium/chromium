#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Slices allowlisted API-set imports from the Windows SDK OneCore_apiset.Lib.

Produces a deterministic COFF import library (apisethelper.lib) containing only
the allowlisted (apiset_dll, export_name) short-import members along with their
matching COFF import-descriptor and null-thunk boilerplate members so the
resulting archive links cleanly with both lld-link and MSVC link.exe across
x86, x64, and arm64.
"""

import argparse
import os
import struct
import sys

sys.path.insert(
    0, os.path.abspath(os.path.join(os.path.dirname(__file__), os.pardir))
)
import action_helpers

_ARCHIVE_MAGIC = b'!<arch>\n'
_ARCHIVE_HEADER_SIZE = 60
_ARCHIVE_HEADER_END = b'`\n'

_IMPORT_OBJECT_SIG1 = 0x0000
_IMPORT_OBJECT_SIG2 = 0xFFFF
_IMPORT_OBJECT_HEADER_SIZE = 20

_IMPORT_CODE = 0

_IMPORT_NAME = 1
_IMPORT_NAME_NOPREFIX = 2
_IMPORT_NAME_UNDECORATED = 3
_IMPORT_NAME_EXPORTAS = 4

_MACHINE_BY_ARCH = {
    'x86': 0x014C,  # IMAGE_FILE_MACHINE_I386
    'x64': 0x8664,  # IMAGE_FILE_MACHINE_AMD64
    'arm64': 0xAA64,  # IMAGE_FILE_MACHINE_ARM64
}

_SOURCE_LIB_NAME = 'OneCore_apiset.Lib'
_NULL_IMPORT_DESCRIPTOR = b'__NULL_IMPORT_DESCRIPTOR'


def _find_source_lib(sdk_lib_dir):
    """Finds OneCore_apiset.Lib in `sdk_lib_dir`."""
    direct = os.path.join(sdk_lib_dir, _SOURCE_LIB_NAME)
    if os.path.isfile(direct):
        return direct
    target_lower = _SOURCE_LIB_NAME.lower()
    for entry in sorted(os.listdir(sdk_lib_dir)):
        if entry.lower() == target_lower:
            candidate = os.path.join(sdk_lib_dir, entry)
            if os.path.isfile(candidate):
                return candidate
    raise FileNotFoundError(f'{_SOURCE_LIB_NAME} not found in {sdk_lib_dir}')


def _parse_exports_file(path):
    """Parses `<apiset_dll> <export_name>` lines from `path`."""
    exports = []
    seen = set()
    with open(path, 'r', encoding='utf-8') as f:
        for line_num, raw_line in enumerate(f, 1):
            line = raw_line.split('#', 1)[0].strip()
            if not line:
                continue
            parts = line.split()
            if len(parts) != 2:
                raise ValueError(
                    f'{path}:{line_num}: expected "<dll> <symbol>", '
                    f'got {raw_line.strip()!r}'
                )
            dll, symbol = parts
            key = (dll.lower(), symbol)
            if key in seen:
                raise ValueError(
                    f'{path}:{line_num}: duplicate entry {dll} {symbol}'
                )
            seen.add(key)
            exports.append(key)
    if not exports:
        raise ValueError(f'{path}: allowlist must not be empty')
    return exports


def _read_member(data, offset):
    """Reads a single COFF archive member starting at `offset`."""
    if offset + _ARCHIVE_HEADER_SIZE > len(data):
        raise ValueError(f'Truncated archive header at offset {offset}')
    header = data[offset : offset + _ARCHIVE_HEADER_SIZE]
    if header[58:60] != _ARCHIVE_HEADER_END:
        raise ValueError(
            f'Invalid archive header terminator at offset {offset}'
        )
    raw_name = header[0:16]
    size = int(header[48:58].strip())
    body_start = offset + _ARCHIVE_HEADER_SIZE
    body_end = body_start + size
    if body_end > len(data):
        raise ValueError(f'Truncated archive member body at offset {offset}')
    next_offset = body_end + (size & 1)
    return raw_name, data[body_start:body_end], next_offset


def _parse_first_linker_member(body):
    """Returns a mapping of symbol_bytes -> list of member offsets."""
    if len(body) < 4:
        raise ValueError('Truncated first linker member')
    num_symbols = struct.unpack_from('>I', body, 0)[0]
    offsets_end = 4 + 4 * num_symbols
    if offsets_end > len(body):
        raise ValueError('Truncated first linker member offset table')
    offsets = struct.unpack_from(f'>{num_symbols}I', body, 4)
    names = body[offsets_end:].split(b'\x00')
    if len(names) < num_symbols:
        raise ValueError('Truncated first linker member string table')
    sym_to_offsets = {}
    for sym, off in zip(names[:num_symbols], offsets):
        sym_to_offsets.setdefault(sym, []).append(off)
    return sym_to_offsets


def _resolve_export_name(symbol, name_type, strings):
    """Returns the effective PE export name for a COFF short-import member."""
    if name_type == _IMPORT_NAME:
        return symbol
    if name_type == _IMPORT_NAME_NOPREFIX:
        return symbol[1:] if symbol and symbol[0] in '?@_' else symbol
    if name_type == _IMPORT_NAME_UNDECORATED:
        stripped = symbol[1:] if symbol and symbol[0] in '?@_' else symbol
        return stripped.split('@', 1)[0]
    if name_type == _IMPORT_NAME_EXPORTAS:
        if len(strings) < 3:
            raise ValueError(f'Missing EXPORTAS name for {symbol!r}')
        return strings[2].decode('ascii')
    return None


def _zero_coff_obj_timestamp(body):
    """Zeroes TimeDateStamp (bytes 4..8) in a standard COFF object header."""
    if len(body) < 20:
        raise ValueError('Truncated COFF object member')
    return body[:4] + b'\x00\x00\x00\x00' + body[8:]


def _zero_import_timestamp(body):
    """Zeroes TimeDateStamp (bytes 8..12) in a COFF IMPORT_OBJECT_HEADER."""
    return body[:8] + b'\x00\x00\x00\x00' + body[12:]


def _find_coff_member_for_symbol(
    data, sym_to_offsets, target_symbol, target_machine, allow_multiple=False
):
    """Finds a standard COFF object member exporting `target_symbol`."""
    offsets = sym_to_offsets.get(target_symbol, [])
    matches = []
    seen_offsets = set()
    for off in offsets:
        if off in seen_offsets:
            continue
        seen_offsets.add(off)
        _, body, _ = _read_member(data, off)
        if len(body) < 20:
            continue
        machine = struct.unpack_from('<H', body, 0)[0]
        sig2 = struct.unpack_from('<H', body, 2)[0]
        if machine == _IMPORT_OBJECT_SIG1 and sig2 == _IMPORT_OBJECT_SIG2:
            continue
        if machine == target_machine:
            matches.append((off, body))
    if not matches:
        raise ValueError(
            f'Missing COFF descriptor member {target_symbol!r} '
            f'for machine 0x{target_machine:04x}'
        )
    if not allow_multiple and len(matches) > 1:
        raise ValueError(
            f'Expected 1 COFF descriptor member for {target_symbol!r}, '
            f'found {len(matches)}'
        )
    return matches[0]


def _make_archive_member(header_name, body):
    """Formats a deterministic COFF archive member."""
    if len(header_name) > 16:
        raise ValueError(f'Archive member name too long: {header_name!r}')
    header = (
        header_name.ljust(16, b' ')
        + b'0'.ljust(12, b' ')  # TimeDateStamp = 0 (deterministic)
        + b' '.ljust(6, b' ')  # User ID
        + b' '.ljust(6, b' ')  # Group ID
        + b'0'.ljust(8, b' ')  # Mode
        + str(len(body)).encode('ascii').ljust(10, b' ')
        + _ARCHIVE_HEADER_END
    )
    assert len(header) == _ARCHIVE_HEADER_SIZE
    padding = b'\n' if (len(body) & 1) else b''
    return header + body + padding


def _write_coff_archive(output_path, entries):
    """Writes a COFF archive with first/second linker members and longnames.

    Args:
        output_path: Destination `.lib` path.
        entries: Sequence of `(member_name, [symbol, ...], body)`.
    """
    longnames = bytearray()
    longname_offsets = {}
    header_names = []
    for name, _, _ in entries:
        short = (name + '/').encode('ascii')
        if len(short) <= 16:
            header_names.append(short)
        else:
            offset = longname_offsets.get(name)
            if offset is None:
                offset = len(longnames)
                longname_offsets[name] = offset
                longnames.extend(name.encode('ascii') + b'\x00')
            header_names.append(f'/{offset}'.encode('ascii'))

    sym_pairs = []
    for member_idx, (_, symbols, _) in enumerate(entries):
        for sym in symbols:
            sym_pairs.append((sym, member_idx))
    # The COFF second linker member requires symbols sorted lexically.
    sym_pairs_sorted = sorted(sym_pairs, key=lambda item: item[0])

    num_members = len(entries)
    num_symbols = len(sym_pairs)

    strtab1 = b''.join(sym + b'\x00' for sym, _ in sym_pairs)
    m1_size = 4 + 4 * num_symbols + len(strtab1)
    m1_total = _ARCHIVE_HEADER_SIZE + m1_size + (m1_size & 1)

    strtab2 = b''.join(sym + b'\x00' for sym, _ in sym_pairs_sorted)
    m2_size = 4 + 4 * num_members + 4 + 2 * num_symbols + len(strtab2)
    m2_total = _ARCHIVE_HEADER_SIZE + m2_size + (m2_size & 1)

    ln_total = (
        _ARCHIVE_HEADER_SIZE + len(longnames) + (len(longnames) & 1)
        if longnames
        else 0
    )

    cursor = len(_ARCHIVE_MAGIC) + m1_total + m2_total + ln_total
    member_offsets = []
    member_blobs = []
    for header_name, (_, _, body) in zip(header_names, entries):
        member_offsets.append(cursor)
        blob = _make_archive_member(header_name, body)
        member_blobs.append(blob)
        cursor += len(blob)

    m1_body = (
        struct.pack('>I', num_symbols)
        + b''.join(
            struct.pack('>I', member_offsets[idx]) for _, idx in sym_pairs
        )
        + strtab1
    )
    m2_body = (
        struct.pack('<I', num_members)
        + b''.join(struct.pack('<I', off) for off in member_offsets)
        + struct.pack('<I', num_symbols)
        + b''.join(struct.pack('<H', idx + 1) for _, idx in sym_pairs_sorted)
        + strtab2
    )

    with action_helpers.atomic_output(output_path) as f:
        f.write(_ARCHIVE_MAGIC)
        f.write(_make_archive_member(b'/', m1_body))
        f.write(_make_archive_member(b'/', m2_body))
        if longnames:
            f.write(_make_archive_member(b'//', bytes(longnames)))
        for blob in member_blobs:
            f.write(blob)


def slice_import_lib(source_lib_path, wanted_exports, arch, output_path):
    """Extracts `wanted_exports` from `source_lib_path` into `output_path`."""
    target_machine = _MACHINE_BY_ARCH[arch]
    wanted_set = set(wanted_exports)

    with open(source_lib_path, 'rb') as f:
        data = f.read()

    if not data.startswith(_ARCHIVE_MAGIC):
        raise ValueError(f'{source_lib_path} is not a valid COFF archive')

    first_name, first_body, pos = _read_member(data, len(_ARCHIVE_MAGIC))
    if first_name.strip() != b'/':
        raise ValueError(f'{source_lib_path} is missing first linker member')
    sym_to_offsets = _parse_first_linker_member(first_body)

    # Build reverse index so descriptor members retain their archive symbols.
    offset_to_syms = {}
    for sym, offsets in sym_to_offsets.items():
        for off in offsets:
            offset_to_syms.setdefault(off, []).append(sym)

    matched_imports = {}
    referenced_dlls = {}
    while pos < len(data):
        raw_name, body, pos = _read_member(data, pos)
        if raw_name.strip() in (b'/', b'//'):
            continue
        if len(body) < _IMPORT_OBJECT_HEADER_SIZE:
            continue
        (
            sig1,
            sig2,
            _version,
            machine,
            _timestamp,
            data_size,
            _ordinal_hint,
            type_field,
        ) = struct.unpack_from('<HHHHIIHH', body, 0)
        if (
            sig1 != _IMPORT_OBJECT_SIG1
            or sig2 != _IMPORT_OBJECT_SIG2
            or machine != target_machine
        ):
            continue
        strings = body[
            _IMPORT_OBJECT_HEADER_SIZE : _IMPORT_OBJECT_HEADER_SIZE + data_size
        ].split(b'\x00')
        if len(strings) < 2:
            continue
        symbol = strings[0].decode('ascii')
        dll = strings[1].decode('ascii')
        import_type = type_field & 0x3
        name_type = (type_field >> 2) & 0x7
        export_name = _resolve_export_name(symbol, name_type, strings)
        if export_name is None:
            continue

        key = (dll.lower(), export_name)
        if key not in wanted_set:
            continue
        if key in matched_imports:
            raise ValueError(
                f'Duplicate short-import match for {dll}!{export_name} '
                f'in {source_lib_path}'
            )

        sym_bytes = symbol.encode('ascii')
        archive_syms = [b'__imp_' + sym_bytes]
        if import_type == _IMPORT_CODE:
            archive_syms.append(sym_bytes)
        matched_imports[key] = (dll, archive_syms, _zero_import_timestamp(body))
        referenced_dlls[dll.lower()] = dll

    missing = sorted(wanted_set - set(matched_imports.keys()))
    if missing:
        formatted = ', '.join(f'{dll}!{sym}' for dll, sym in missing)
        raise ValueError(
            f'Missing allowlisted imports in {source_lib_path} ({arch}): '
            f'{formatted}'
        )

    entries = []
    # Include the shared __NULL_IMPORT_DESCRIPTOR member once (required by
    # MSVC link.exe).
    null_desc_off, null_desc_body = _find_coff_member_for_symbol(
        data,
        sym_to_offsets,
        _NULL_IMPORT_DESCRIPTOR,
        target_machine,
        allow_multiple=True,
    )
    entries.append(
        (
            'apisethelper_null_desc.obj',
            sorted(set(offset_to_syms[null_desc_off])),
            _zero_coff_obj_timestamp(null_desc_body),
        )
    )

    # Include per-DLL descriptor and null-thunk members (required by MSVC
    # link.exe), followed by the allowlisted short-import members.
    for dll_lower in sorted(referenced_dlls.keys()):
        dll = referenced_dlls[dll_lower]
        stem = dll[:-4] if dll_lower.endswith('.dll') else dll
        stem_bytes = stem.encode('ascii')
        for marker_sym in (
            b'__IMPORT_DESCRIPTOR_' + stem_bytes,
            b'\x7f' + stem_bytes + b'_NULL_THUNK_DATA',
        ):
            off, body = _find_coff_member_for_symbol(
                data, sym_to_offsets, marker_sym, target_machine
            )
            entries.append(
                (
                    dll,
                    sorted(set(offset_to_syms[off])),
                    _zero_coff_obj_timestamp(body),
                )
            )

    for key in sorted(matched_imports.keys()):
        entries.append(matched_imports[key])

    _write_coff_archive(output_path, entries)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '--sdk-lib-dir',
        required=True,
        help='Path to Windows Kits um/<arch> directory containing '
        'OneCore_apiset.Lib.',
    )
    parser.add_argument(
        '--sdk-version',
        required=True,
        help='Windows SDK version string (forces Ninja rebuilds on SDK rolls).',
    )
    parser.add_argument(
        '--arch',
        required=True,
        choices=sorted(_MACHINE_BY_ARCH.keys()),
        help='Target CPU architecture.',
    )
    parser.add_argument(
        '--exports',
        required=True,
        help='Path to allowlist file listing "<apiset_dll> <export_name>".',
    )
    parser.add_argument(
        '--output',
        required=True,
        help='Destination path for apisethelper.lib.',
    )
    args = parser.parse_args(argv)

    source_lib = _find_source_lib(args.sdk_lib_dir)
    wanted_exports = _parse_exports_file(args.exports)
    slice_import_lib(source_lib, wanted_exports, args.arch, args.output)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
