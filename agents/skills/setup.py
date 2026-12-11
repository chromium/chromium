#!/usr/bin/env vpython3

# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Installs and manages Chromium agent skills.

'link' and 'uninstall' manage local skill links under .agents/skills, which
any agent that discovers that location can use. 'list', 'enable' and 'disable'
are implemented with the Gemini CLI and require it to be installed.

The DEPS hook runs 'link --core' with plain Python 3.9 or later. This command
must use only the standard library.
"""

from __future__ import annotations

import argparse
import copy
import functools
import json
import logging
import os
import re
import subprocess
import sys
from collections.abc import Iterable
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

_PROJECT_ROOT = Path(__file__).resolve().parents[2]
SKILL_DIRS = [
    _PROJECT_ROOT / 'agents' / 'internal' / 'skills',
    _PROJECT_ROOT / 'agents' / 'shared' / 'skills',
    _PROJECT_ROOT / 'agents' / 'skills',
    _PROJECT_ROOT / 'internal' / 'agents' / 'skills',
    _PROJECT_ROOT / 'third_party' / 'depot_tools' / 'agents' / 'skills',
]


@dataclass
class SkillInfo:
    """Holds information about a skill."""

    name: str
    enabled: bool = False
    location: str | None = None
    path: Path | None = None
    available: bool = False
    installed: bool = False


@functools.cache
def _get_gemini_cmd():
    sys.path.append(str(_PROJECT_ROOT))
    from agents.common import gemini_helpers

    return gemini_helpers.get_gemini_command(use_alias=True)


def get_installed_skills() -> dict[str, SkillInfo]:
    """Returns a dictionary of installed skills.

    Returns:
      A dictionary mapping skill names to SkillInfo objects.
    """
    gemini_cmd = _get_gemini_cmd()
    output = ''
    try:
        res = subprocess.run(
            gemini_cmd + ['skills', 'list', '--debug'],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=True,
        )
        output = res.stdout
    except subprocess.CalledProcessError as e:
        logging.info(' list error, %s', e)
        raise
    skills = {}
    # Regex to find each skill block.
    # It matches the skill name, status, description and location.
    skill_pattern = re.compile(
        r'^\s*([a-zA-Z0-9_-]+)\s+\[(Enabled|Disabled)\]\s*\n'
        r'\s*Description:\s+(.*?)\s*\n'
        r'\s*Location:\s+(.*)',
        re.MULTILINE,
    )
    for match in skill_pattern.finditer(output):
        name, status, _, location = match.groups()
        # Strip the SKILLS.md file from the location
        location = Path(location).parent
        skills[name] = SkillInfo(
            name=name,
            enabled=(status == 'Enabled'),
            location=location.as_posix(),
            installed=True,
        )
    return skills


def get_available_skills() -> dict[str, SkillInfo]:
    """Returns a list of available skills in the project.

    Returns:
      A dictionary mapping skill names to SkillInfo objects.
    """

    available_skills = {}
    for d in SKILL_DIRS:
        if d.exists():
            for skill in sorted(d.iterdir()):
                if skill.is_dir() and (skill / 'SKILL.md').exists():
                    available_skills[skill.name] = SkillInfo(
                        name=skill.name, available=True, path=skill
                    )
    return available_skills


def _shorten_path(path_str: str | Path | None) -> str:
    """Shortens a path string for display.

    Shortens $CHROMIUM_SRC to // and user home to ~
    """
    if path_str is None:
        return '-'

    path = Path(path_str)
    # Check if it's under project root
    try:
        if path.is_relative_to(_PROJECT_ROOT):
            relative_path = path.relative_to(_PROJECT_ROOT)
            return f'//{relative_path.as_posix()}'
    except ValueError:
        # Occurs on Windows if paths are on different drives.
        pass

    # Check if it's under user home
    try:
        home = Path.home()
        if path.is_relative_to(home):
            relative_path = path.relative_to(home)
            return f'~/{relative_path.as_posix()}'
    except (ValueError, RuntimeError):
        # ValueError on Windows for different drives.
        # RuntimeError if home directory cannot be determined.
        pass

    return path.as_posix()


def _print_skills_table(data: dict[str, SkillInfo]) -> None:
    """Prints a formatted table of skills."""
    headers = ['SKILL', 'AVAILABLE', 'INSTALLED', 'ENABLED', 'LOCATION']
    col_widths = {h: len(h) for h in headers}

    display_data = {}
    for name, skill_data in data.items():
        # Only show location for installed skills.
        location = '-'
        if skill_data.installed:
            location = _shorten_path(skill_data.location)

        display_data[name] = {
            'available': 'yes' if skill_data.available else 'no',
            'installed': 'yes' if skill_data.installed else 'no',
            'enabled': 'yes' if skill_data.enabled else 'no',
            'location': location,
        }
        col_widths['SKILL'] = max(col_widths['SKILL'], len(name))
        col_widths['LOCATION'] = max(col_widths['LOCATION'], len(location))

    col_sep = '  '
    header_line = col_sep.join(h.ljust(col_widths[h]) for h in headers)
    print(header_line)
    print(col_sep.join('-' * col_widths[h] for h in headers))

    for name in sorted(data.keys()):
        row_data = display_data[name]
        row = [
            name.ljust(col_widths['SKILL']),
            row_data['available'].ljust(col_widths['AVAILABLE']),
            row_data['installed'].ljust(col_widths['INSTALLED']),
            row_data['enabled'].ljust(col_widths['ENABLED']),
            row_data['location'].ljust(col_widths['LOCATION']),
        ]
        print(col_sep.join(row))


def _run_skill_command(action: str, name_or_path: str | Path) -> None:
    """Runs a skill management command.

    Args:
      action: The action to perform (e.g., 'enable', 'disable').
      name_or_path: The name of the skill or the path to the skill directory.
    """
    is_path = isinstance(name_or_path, Path)
    target = name_or_path.as_posix() if is_path else name_or_path
    display_name = name_or_path.name if is_path else name_or_path
    gemini_cmd = _get_gemini_cmd()
    cmd = gemini_cmd + ['skills', action, target]

    action_labels = {
        'enable': 'Enabling',
        'disable': 'Disabling',
    }
    logging.info(
        '  %s skill: %s',
        action_labels.get(action, action.capitalize()),
        display_name,
    )
    subprocess.run(cmd, capture_output=True, text=True, check=True)


def _handle_list(args: argparse.Namespace) -> bool:
    del args
    return list_skills()


def list_skills() -> bool:
    """Handles the 'list' command."""
    installed = get_installed_skills()
    available = get_available_skills()
    all_skills = copy.deepcopy(available)
    for name, info in installed.items():
        if name in all_skills:
            all_skills[name].installed = info.installed
            all_skills[name].enabled = info.enabled
            all_skills[name].location = info.location
        else:
            all_skills[name] = info

    _print_skills_table(all_skills)
    return True


def _handle_link(args: argparse.Namespace) -> bool:
    if args.core:
        return _link_core_skills(best_effort=args.best_effort)
    return link_skills(args.names)


def _skill_install_dir() -> Path:
    return _PROJECT_ROOT / '.agents' / 'skills'


def _link_skill(path: Path, *, warn_on_conflict: bool = False) -> None:
    logging.info('Linking skill: %s', path.name)
    link = _skill_install_dir() / path.name
    link.parent.mkdir(parents=True, exist_ok=True)
    try:
        link.symlink_to(path, target_is_directory=True)
    except FileExistsError:
        if warn_on_conflict and not _is_link_to_skill(link, path):
            logging.warning(
                'Leaving existing skill entry "%s" unchanged. '
                'Expected a link to %s.',
                link.name,
                path,
            )
        else:
            logging.info('Skill entry "%s" already exists.', link.name)


def _is_link_to_skill(link: Path, path: Path) -> bool:
    if not link.is_symlink():
        return False
    try:
        return link.samefile(path)
    except OSError:
        return False


def _parse_core_skill_path(raw_path: str) -> Path | None:
    # JSON can decode escaped, unpaired surrogates.
    try:
        raw_path.encode('utf-8')
    except UnicodeEncodeError:
        logging.error('Core skill path is not valid Unicode: %r', raw_path)
        return None

    relative_path = PurePosixPath(raw_path)
    if (
        relative_path.anchor
        or not relative_path.name
        or '..' in relative_path.parts
        or '\\' in raw_path
        or ':' in raw_path
        or '\0' in raw_path
    ):
        logging.error('Invalid core skill path: %s', raw_path)
        return None

    return _PROJECT_ROOT.joinpath(*relative_path.parts)


def _is_core_skill_source(path: Path, raw_path: str) -> bool:
    try:
        directory = path.resolve()
        skill_file = directory / 'SKILL.md'
        if not (
            directory.is_relative_to(_PROJECT_ROOT)
            and skill_file.resolve().is_relative_to(_PROJECT_ROOT)
        ):
            logging.error(
                'Core skill path is outside the checkout: %s', raw_path
            )
            return False
        if not skill_file.is_file():
            logging.error('Core skill is missing SKILL.md: %s', raw_path)
            return False
    except (OSError, RuntimeError) as error:
        logging.error('Cannot inspect core skill %s: %s', raw_path, error)
        return False
    return True


def _is_core_install_dir_local(error_level: int) -> bool:
    install_dir = _skill_install_dir()
    for directory in (install_dir.parent, install_dir):
        try:
            if directory.is_symlink() or directory.resolve() != directory:
                logging.log(
                    error_level,
                    'Core skill install path must not redirect: %s',
                    directory,
                )
                return False
            if directory.exists() and not directory.is_dir():
                logging.log(
                    error_level,
                    'Core skill install path is not a directory: %s',
                    directory,
                )
                return False
        except (OSError, RuntimeError) as error:
            logging.log(
                error_level,
                'Cannot inspect install path %s: %s',
                directory,
                error,
            )
            return False
    return True


def _link_core_skills(*, best_effort: bool) -> bool:
    """Links the skill directories listed in the core manifest."""
    manifest_path = _PROJECT_ROOT / 'agents' / 'core_skills.json'
    try:
        with manifest_path.open(encoding='utf-8') as manifest:
            data = json.load(manifest)
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as error:
        logging.error(
            'Cannot read core skill manifest %s: %s', manifest_path, error
        )
        return False

    entries = data.get('entries') if isinstance(data, dict) else None
    if not isinstance(entries, list):
        logging.error('Expected an entries list in %s', manifest_path)
        return False
    install_error_level = logging.WARNING if best_effort else logging.ERROR
    if not _is_core_install_dir_local(install_error_level):
        return best_effort

    success = True
    paths_by_name: dict[str, list[tuple[str, Path]]] = {}
    for index, entry in enumerate(entries, start=1):
        raw_path = entry.get('path') if isinstance(entry, dict) else None
        if not isinstance(raw_path, str):
            logging.error(
                'Expected a skill path in entry %d of %s', index, manifest_path
            )
            success = False
            continue
        path = _parse_core_skill_path(raw_path)
        if path is None:
            success = False
            continue
        paths_by_name.setdefault(path.name.casefold(), []).append(
            (raw_path, path)
        )

    for candidates in paths_by_name.values():
        if len(candidates) > 1:
            logging.error(
                'Duplicate core skill name: %s',
                ', '.join(raw_path for raw_path, _ in candidates),
            )
            success = False
            continue
        raw_path, path = candidates[0]
        if not _is_core_skill_source(path, raw_path):
            success = False
            continue
        try:
            _link_skill(path, warn_on_conflict=True)
        except OSError as error:
            if not best_effort:
                raise
            logging.warning('Cannot link core skill "%s": %s', path.name, error)
    return success


def link_skills(names: list[str]) -> bool:
    """Handles the 'link' command."""
    available = get_available_skills()
    success = True
    for name in names:
        skill = available.get(name)
        if not skill or skill.path is None:
            logging.error('Error: Skill "%s" not found.', name)
            success = False
            continue
        _link_skill(skill.path)
    return success


def _handle_uninstall(args: argparse.Namespace) -> bool:
    return uninstall_skills(args.names)


def _is_local_link_name(name: str) -> bool:
    """Returns True if `name` may be joined under .agents/skills.

    Only a single, non-empty, unanchored path component is safe to join, so
    that a name can never refer to a path outside of .agents/skills.
    """
    if not name or name in ('.', '..'):
        return False
    if '/' in name or '\\' in name:
        return False
    # Rejects drive-relative names such as 'C:name' on Windows.
    return not os.path.splitdrive(name)[0]


def _unlink_local_skill(name: str) -> bool:
    """Removes the link created by `link_skills()` for `name`, if any.

    Returns:
      True if a local symlink was removed.
    """
    if not _is_local_link_name(name):
        return False
    link = _skill_install_dir() / name
    # Only unlink. Do not delete as it risks permanently losing files.
    if not link.is_symlink():
        return False
    logging.info('Uninstalling skill: %s', name)
    link.unlink()
    return True


def uninstall_skills(names: Iterable[str]) -> bool:
    """Handles the 'uninstall' command."""
    names = set(names)
    # First remove every local link, so that argument order cannot leave one
    # behind and so that Gemini is only needed for the remaining skills.
    remaining = [name for name in names if not _unlink_local_skill(name)]
    if not remaining:
        return True

    installed = get_installed_skills()
    success = True
    for name in remaining:
        logging.info('Uninstalling skill: %s', name)
        skill = installed.get(name)
        if not skill:
            logging.info('No installed skill found named %s. Skipping', name)
            continue
        # Only unlink. Do not delete as it risks permanently losing files.
        if Path(skill.location).is_symlink():
            os.unlink(skill.location)
        else:
            try:
                _run_skill_command('uninstall', name)
            except subprocess.CalledProcessError as e:
                logging.error(
                    'Error: Failed to uninstall "%s": %s',
                    name,
                    e.stderr.strip() if e.stderr else str(e),
                )
                success = False
            except FileNotFoundError:
                success = False
    return success


def _handle_enable(args: argparse.Namespace) -> bool:
    return enable_disable_skills('enable', args.names)


def _handle_disable(args: argparse.Namespace) -> bool:
    return enable_disable_skills('disable', args.names)


def enable_disable_skills(action: str, names: list[str]) -> bool:
    """Handles 'enable' and 'disable' commands."""
    installed = get_installed_skills()
    success = True
    for name in names:
        if name not in installed:
            logging.error('Error: Skill "%s" is not linked. ', name)
            success = False
            continue
        try:
            _run_skill_command(action, name)
        except subprocess.CalledProcessError as e:
            logging.error(
                'Error: Failed to %s "%s": %s',
                action,
                name,
                e.stderr.strip() if e.stderr else str(e),
            )
            success = False
        except FileNotFoundError:
            success = False
    return success


def main() -> None:
    """CLI for managing skills."""
    parser = argparse.ArgumentParser(
        description='Manage Chromium agent skills.'
    )
    subparsers = parser.add_subparsers(dest='command', help='Commands')

    list_parser = subparsers.add_parser(
        'list', help='List skills (requires Gemini CLI)'
    )
    list_parser.set_defaults(func=_handle_list)

    link_parser = subparsers.add_parser(
        'link', help='Link skills into .agents/skills'
    )
    link_selection = link_parser.add_mutually_exclusive_group(required=True)
    link_selection.add_argument(
        '--core', action='store_true', help='Link skills from core_skills.json'
    )
    link_selection.add_argument(
        'names', nargs='*', default=[], help='Names of the skills'
    )
    link_parser.add_argument(
        '--quiet', action='store_true', help='Show only warnings and errors'
    )
    link_parser.add_argument(
        '--best-effort',
        action='store_true',
        help=(
            'Continue with a warning instead of failing on local install '
            'errors (requires --core)'
        ),
    )
    link_parser.set_defaults(func=_handle_link)

    # Common parser for commands that always take skill names.
    names_parser = argparse.ArgumentParser(add_help=False)
    names_parser.add_argument('names', nargs='+', help='Names of the skills')

    for cmd, help_text, handler in [
        ('uninstall', 'Uninstall skills or local links', _handle_uninstall),
        ('enable', 'Enable skills (requires Gemini CLI)', _handle_enable),
        ('disable', 'Disable skills (requires Gemini CLI)', _handle_disable),
    ]:
        p = subparsers.add_parser(cmd, help=help_text, parents=[names_parser])
        p.set_defaults(func=handler)

    args = parser.parse_args()

    if not args.command:
        parser.print_help()
        sys.exit(1)

    if args.command == 'link' and args.best_effort and not args.core:
        link_parser.error('--best-effort requires --core')

    log_level = (
        logging.WARNING if getattr(args, 'quiet', False) else logging.INFO
    )
    logging.basicConfig(level=log_level, format='%(message)s')

    try:
        success = args.func(args)
        if args.command != 'list':
            logging.info('Done')
        if not success:
            sys.exit(1)
    except subprocess.CalledProcessError as e:
        logging.error('Error: %s', e.stderr.strip() if e.stderr else str(e))
        sys.exit(1)
    except Exception as e:
        logging.error('Error: %s', e)
        sys.exit(1)


if __name__ == '__main__':
    main()
