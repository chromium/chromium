# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit helpers for ios

See https://www.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

import re

from . import update_bundle_filelist


# Maximum number of lines describing why a filelist is out of date that are
# included in the presubmit error.
_MAX_BUNDLE_DATA_ERROR_LINES = 20

# fmt: off
_TEST_EXPECTATION_LINE_PATTERN = re.compile(
    r'^(?:([^\s\[]\S*)\s+)?'  # Group 1 (optional in regex): Bug link
    r'(?:\[([^\]]+)\]\s+)?'   # Group 2 (optional): [Tags] block
    r'(\S+)\s+'               # Group 3 (required): TestClass[/Method]
    r'\[([^\]]+)\]'           # Group 4 (required): [Expectations] block
    r'(?:\s*#.*)?$'           # Optional trailing comment (# ...)
)
# fmt: on

# Prefixes that in-source annotations may add to a test method name.
_TEST_METHOD_PREFIXES = ('DISABLED_', 'FLAKY_', 'MAYBE_')


def CheckBundleData(input_api, output_api, base, globroot='//'):
    filelist = input_api.os_path.join(
        input_api.PresubmitLocalPath(), base + '.filelist'
    )
    globlist = input_api.os_path.join(
        input_api.PresubmitLocalPath(), base + '.globlist'
    )
    if globroot.startswith('//'):
        globroot = input_api.os_path.join(
            input_api.change.RepositoryRoot(), globroot[2:]
        )
    else:
        globroot = input_api.os_path.join(
            input_api.PresubmitLocalPath(), globroot
        )
    errors = []
    if (
        update_bundle_filelist.process_filelist(
            filelist,
            globlist,
            globroot,
            check=True,
            verbose=input_api.verbose,
            errors=errors,
        )
        == 0
    ):
        return []

    def RepositoryRelative(path):
        relative = input_api.os_path.relpath(
            path, input_api.change.RepositoryRoot()
        )
        return relative.replace('\\', '/')

    relative_filelist = RepositoryRelative(filelist)
    relative_globlist = RepositoryRelative(globlist)

    # Avoid showing the absolute paths of the machine running the presubmit.
    details = '\n'.join(errors)
    details = details.replace(filelist, relative_filelist)
    details = details.replace(globlist, relative_globlist)
    details = details.splitlines()
    if len(details) > _MAX_BUNDLE_DATA_ERROR_LINES:
        omitted = len(details) - _MAX_BUNDLE_DATA_ERROR_LINES
        details = details[:_MAX_BUNDLE_DATA_ERROR_LINES]
        details.append('... (%d more lines)' % omitted)
    details = '\n'.join(details)

    if errors and errors[0].startswith(
        update_bundle_filelist.GLOBLIST_READ_ERROR
    ):
        # Re-generating the .filelist cannot fix this.
        return [
            output_api.PresubmitError(
                '%s could not be read.\n%s\n\n'
                '%s is generated from this .globlist. Fix the .globlist, '
                'then re-run the presubmit.'
                % (relative_globlist, details, relative_filelist)
            )
        ]

    command = 'python3 build/ios/update_bundle_filelist.py %s %s %s' % (
        relative_filelist,
        relative_globlist,
        RepositoryRelative(globroot),
    )
    return [
        output_api.PresubmitError(
            '%s is out of date.\n%s\n\n'
            'This .filelist is generated from the .globlist next to it. To '
            'fix, run this command from the src/ directory and include the '
            'updated .filelist in this CL:\n  %s'
            % (relative_filelist, details, command)
        )
    ]


def CheckNotFatalUntilAdoption(input_api, output_api, path_filter=None):
    """Encourages base::NotFatalUntil in iOS-facing code."""

    def FileFilter(affected_file):
        if affected_file.Action() == 'D':
            return False
        if path_filter and not path_filter(affected_file):
            return False
        return input_api.FilterSourceFile(
            affected_file,
            files_to_check=[r'.*\.(cc|h|mm)$'],
            files_to_skip=input_api.DEFAULT_FILES_TO_SKIP,
        )

    # Regex for standard CHECKs (excluding CHECK_DEREF)
    check_re = input_api.re.compile(
        r'\b(CHECK|CHECK_EQ|CHECK_NE|CHECK_LT|CHECK_LE|CHECK_GT|'
        r'CHECK_GE|PCHECK)\s*\('
    )
    nfu_re = input_api.re.compile(r'base::NotFatalUntil')

    problems = []

    for f in input_api.AffectedSourceFiles(FileFilter):
        changed_lines = list(f.ChangedContents())
        if not changed_lines:
            continue

        new_contents = f.NewContents()
        for line_num, line in changed_lines:
            # Strip comments to avoid false positives.
            clean_line = input_api.re.sub(r'//.*', '', line)

            if check_re.search(clean_line) and not nfu_re.search(clean_line):
                # Check if this line or the next few lines
                # contain NotFatalUntil. This handles multi-line macros.
                context = '\n'.join(new_contents[line_num - 1 : line_num + 3])
                if nfu_re.search(context):
                    continue

                # Check if this is a "promotion" (removing NotFatalUntil from an
                # existing CHECK).
                is_promotion = False
                if f.OldContents():
                    old_window_start = max(0, line_num - 3)
                    old_window_end = line_num + 2
                    old_context = '\n'.join(
                        f.OldContents()[old_window_start:old_window_end]
                    )
                    if check_re.search(old_context) and nfu_re.search(
                        old_context
                    ):
                        is_promotion = True

                if not is_promotion:
                    problems.append(
                        '%s:%d: %s' % (f.LocalPath(), line_num, line.strip())
                    )

    if not problems:
        return []

    return [
        output_api.PresubmitPromptWarning(
            'Consider using base::NotFatalUntil for new CHECKs in iOS-facing '
            'code to allow safer rollout. //ios/web_view is used as a shared '
            'framework by other embedders which '
            'require a buffer period to update and handle new invariants '
            'before they become fatal crashes '
            '(see style guide: https://chromium.googlesource.com/chromium/'
            'src/+/HEAD/styleguide/c++/checks.md#notfataluntil).\n'
            'Affected lines:\n' + '\n'.join(problems)
        )
    ]


def CheckDiscourageCheckDeref(input_api, output_api, path_filter=None):
    """Discourages CHECK_DEREF in iOS-facing code."""

    def FileFilter(affected_file):
        if affected_file.Action() == 'D':
            return False
        if path_filter and not path_filter(affected_file):
            return False
        return input_api.FilterSourceFile(
            affected_file,
            files_to_check=[r'.*\.(cc|h|mm)$'],
            files_to_skip=input_api.DEFAULT_FILES_TO_SKIP,
        )

    check_deref_re = input_api.re.compile(r'\bCHECK_DEREF\s*\(')

    problems = []

    for f in input_api.AffectedSourceFiles(FileFilter):
        for line_num, line in f.ChangedContents():
            # Strip comments to avoid false positives.
            clean_line = input_api.re.sub(r'//.*', '', line)

            if check_deref_re.search(clean_line):
                problems.append(
                    '%s:%d: %s' % (f.LocalPath(), line_num, line.strip())
                )

    if not problems:
        return []

    return [
        output_api.PresubmitPromptWarning(
            'Avoid using CHECK_DEREF in iOS/web_view code. Its design is '
            'incompatible with non-fatal rollouts (continuing on null triggers '
            'a hardware crash). Instead, use a standard CHECK with a milestone '
            'or a manual pointer check followed by a safe fallback (e.g., an '
            'early return).\n'
            'Affected lines:\n' + '\n'.join(problems)
        )
    ]


def _AffectedExpectationsFiles(input_api, file_paths):
    """Returns affected files matching `file_paths`, in `file_paths` order.

    Each entry in `file_paths` is matched against the repo-relative POSIX path
    (`f.LocalPath()` with `\\` normalized to `/`). If an entry contains no `/`,
    it falls back to matching by basename for callers that still pass file
    names.
    """
    by_path = {}
    by_name = {}
    for f in input_api.AffectedFiles(include_deletes=False):
        norm_path = f.LocalPath().replace('\\', '/')
        by_path[norm_path] = f
        by_name.setdefault(input_api.os_path.basename(norm_path), []).append(f)

    matched = []
    seen = set()
    for entry in file_paths:
        norm_entry = entry.replace('\\', '/')
        if '/' in norm_entry:
            candidates = [by_path[norm_entry]] if norm_entry in by_path else []
        else:
            candidates = by_name.get(norm_entry, [])
        for f in candidates:
            if f not in seen:
                seen.add(f)
                matched.append(f)
    return matched


def CheckTestExpectations(input_api, output_api, file_names):
    """Checks syntax and bug format for lines in `file_names`.

    `file_names` lists repo-relative paths (or basenames for legacy callers) of
    expectations files to validate.
    """
    results = []
    affected_files = _AffectedExpectationsFiles(input_api, file_names)
    if not affected_files:
        return results

    pattern = _TEST_EXPECTATION_LINE_PATTERN
    bug_pattern = input_api.re.compile(
        r'^(?:https?://)?crbug\.com/[a-zA-Z0-9_.-]+(?:/[a-zA-Z0-9_.-]+)*$'
    )
    valid_expectations = {'failure', 'pass', 'skip', 'crash'}
    # "Other" category tags use AND matching, so an expectation containing
    # both tags of one of these pairs can never apply.
    mutually_exclusive_tag_pairs = (
        ('chrome', 'chromium'),
        ('simulator', 'device'),
        ('debug', 'release'),
    )

    for f in affected_files:
        for line_num, line in f.ChangedContents():
            trimmed = line.strip()
            if not trimmed or trimmed.startswith('#'):
                continue

            match = pattern.match(trimmed)
            if not match:
                results.append(
                    output_api.PresubmitError(
                        f'{f.LocalPath()}:{line_num}: Line does not respect '
                        f'prescribed syntax:\n  {trimmed}\n'
                        'Expected format: crbug.com/BUG [ [Tags] ] '
                        'TestClassName[/TestMethodName] [ [Expectations] ]'
                    )
                )
                continue

            bug_str = match.group(1)
            if not bug_str or not bug_pattern.match(bug_str):
                results.append(
                    output_api.PresubmitError(
                        f'{f.LocalPath()}:{line_num}: Missing or invalid bug '
                        f'field:\n  {trimmed}\n'
                        'The bug field must be of the form crbug.com/BUG.'
                    )
                )

            tags = {tag.lower() for tag in (match.group(2) or '').split()}
            for tag_a, tag_b in mutually_exclusive_tag_pairs:
                if tag_a in tags and tag_b in tags:
                    results.append(
                        output_api.PresubmitError(
                            f'{f.LocalPath()}:{line_num}: Mutually exclusive '
                            f"tags '{tag_a}' and '{tag_b}' in line:\n"
                            f'  {trimmed}\n'
                            '"Other" category tags use AND matching, so this '
                            'expectation can never match any configuration.'
                        )
                    )

            test_id = match.group(3)
            if '*' in test_id:
                results.append(
                    output_api.PresubmitError(
                        f"{f.LocalPath()}:{line_num}: Wildcards ('*') are not "
                        f'supported in test names:\n  {trimmed}\n'
                        'For class-level expectations, specify just the class '
                        'name without wildcards (e.g., TestClassName).'
                    )
                )

            expectations_str = match.group(4)
            exps = expectations_str.split() if expectations_str else []
            if not exps:
                results.append(
                    output_api.PresubmitError(
                        f'{f.LocalPath()}:{line_num}: Missing expectations in '
                        f'line:\n  {trimmed}'
                    )
                )
            else:
                for exp in exps:
                    if exp.lower() not in valid_expectations:
                        results.append(
                            output_api.PresubmitError(
                                f'{f.LocalPath()}:{line_num}: Invalid '
                                f"expectation '{exp}' in line:\n  {trimmed}\n"
                                'Valid expectations are Failure, Pass, Skip, '
                                'Crash.'
                            )
                        )

    return results


class _ExpectationLine:
    """A parsed line of an expectations file."""

    def __init__(
        self, path, line_num, text, tags, test_id, expectations, changed
    ):
        self.path = path
        self.line_num = line_num
        self.text = text
        self.test_id = test_id.replace('.', '/')
        self.expectations = {e.lower() for e in expectations}
        self.changed = changed
        self.tags_by_category = {'os': set(), 'device': set(), 'other': set()}
        for tag in tags:
            self.tags_by_category[_GetTagCategory(tag)].add(tag)

    def Location(self):
        return f'{self.path}:{self.line_num}'


def _GetTagCategory(tag):
    """Mirrors `GetTagCategory` in //ios/testing/test_expectations.mm."""
    if tag.startswith('ipad') or tag.startswith('iphone'):
        return 'device'
    if tag.startswith('ios') or tag.startswith('build-'):
        return 'os'
    return 'other'


def _TagCovers(category, broad, narrow):
    """Returns whether every configuration with tag `narrow` also has `broad`.

    `TestExpectations` activates all levels of the OS version and device model
    hierarchies (e.g. ios18, ios18.1 and ios18.1.2, or iphone, iphone16 and
    iphone16,1), so a broader tag is active whenever a narrower one is. The
    `ios` tag is always active, so it covers every OS tag including `build-*`.
    """
    if broad == narrow:
        return True
    if category == 'os':
        if broad == 'ios':
            return True
        return narrow.startswith(broad + '.')
    if category == 'device':
        if broad in ('iphone', 'ipad'):
            return narrow.startswith(broad)
        return narrow.startswith(broad + ',')
    return False


def _CategoryUnconstrained(category, tags):
    """Returns whether `tags` matches every configuration in `category`."""
    if not tags:
        return True
    if category == 'os':
        return 'ios' in tags
    if category == 'device':
        return {'iphone', 'ipad'} <= tags
    return False


def _LineShadows(later, earlier):
    """Returns whether `later` applies on every configuration `earlier` does.

    In that case `earlier` can never be the effective expectation, since the
    last matching line wins.
    """
    for category in ('os', 'device'):
        later_tags = later.tags_by_category[category]
        earlier_tags = earlier.tags_by_category[category]
        if _CategoryUnconstrained(category, later_tags):
            continue
        if _CategoryUnconstrained(category, earlier_tags):
            return False
        for narrow in earlier_tags:
            if not any(_TagCovers(category, b, narrow) for b in later_tags):
                return False
    return later.tags_by_category['other'] <= earlier.tags_by_category['other']


def _ParseExpectationLines(path, contents, changed_line_nums):
    lines = []
    for index, raw_line in enumerate(contents):
        text = raw_line.strip()
        if not text or text.startswith('#'):
            continue
        match = _TEST_EXPECTATION_LINE_PATTERN.match(text)
        if not match:
            continue
        tags = [t.lower() for t in (match.group(2) or '').split()]
        expectations = (match.group(4) or '').split()
        line_num = index + 1
        lines.append(
            _ExpectationLine(
                path,
                line_num,
                text,
                tags,
                match.group(3),
                expectations,
                line_num in changed_line_nums,
            )
        )
    return lines


def CheckTestExpectationsShadowing(input_api, output_api, file_paths):
    """Reports an error for expectation lines that can never take effect.

    A line is dead when a later line for the same test identifier in the same
    file applies to every configuration the line applies to. Only problems that
    involve a line changed by this CL are reported.
    """
    affected_files = _AffectedExpectationsFiles(input_api, file_paths)
    if not affected_files:
        return []

    results = []
    for f in affected_files:
        changed = {num for num, _ in f.ChangedContents()}
        lines_by_test = {}
        for line in _ParseExpectationLines(
            f.LocalPath(), f.NewContents(), changed
        ):
            lines_by_test.setdefault(line.test_id, []).append(line)

        for lines in lines_by_test.values():
            for i, earlier in enumerate(lines):
                for later in lines[i + 1 :]:
                    if not (earlier.changed or later.changed):
                        continue
                    if not _LineShadows(later, earlier):
                        continue
                    same_tags = (
                        earlier.tags_by_category == later.tags_by_category
                    )
                    same_expectations = (
                        earlier.expectations == later.expectations
                    )
                    if not same_expectations:
                        kind = 'overridden'
                    elif same_tags:
                        kind = 'duplicated'
                    else:
                        kind = 'shadowed'
                    results.append(
                        output_api.PresubmitError(
                            f'{earlier.Location()}: Expectation is {kind} by '
                            f'{later.Location()} and never takes effect:\n'
                            f'  {earlier.text}\n'
                            f'  {later.text}\n'
                            'The last matching line wins. Remove the earlier '
                            'line, or narrow the tags of the later line.'
                        )
                    )
                    break
    return results


def _GitGrepFiles(input_api, cwd, pattern, pathspecs):
    """Returns the paths (relative to `cwd`) of files matching `pattern`.

    Returns None if `git grep` cannot run or fails with a real error (as
    opposed to exit status 1, which means no matches).
    """
    cmd = ['git', 'grep', '-l', '-E', '-e', pattern, '--'] + list(pathspecs)
    try:
        output = input_api.subprocess.check_output(
            cmd, cwd=cwd, stderr=input_api.subprocess.DEVNULL
        )
    except input_api.subprocess.CalledProcessError as e:
        # `git grep` exits with 1 when nothing matches.
        if e.returncode == 1:
            return []
        return None
    except OSError:
        return None
    return [p for p in output.decode('utf-8').splitlines() if p]


def _FindTestSourcesWithGit(input_api, class_names):
    """Returns {class name: [(path, contents, is_internal)]} for test classes.

    Searches Objective-C `@implementation`s and Swift classes in //ios, and in
    the internal checkout when present. Works whether the presubmit runs from
    the Chromium repository or from the internal checkout. Returns None if the
    repository layout cannot be detected or `git grep` fails.
    """
    root = input_api.os_path.normpath(input_api.change.RepositoryRoot())
    parent = input_api.os_path.dirname(root)
    if input_api.os_path.isdir(input_api.os_path.join(root, 'ios')):
        src_root = root
        internal_root = input_api.os_path.join(root, 'ios_internal')
    elif input_api.os_path.isdir(input_api.os_path.join(parent, 'ios')):
        src_root = parent
        internal_root = root
    else:
        return None

    escaped = '|'.join(re.escape(c) for c in sorted(class_names))
    # Avoid `\b` because it is not POSIX ERE and is unsupported on some git
    # builds (e.g. macOS). Exact class names are enforced by `definition`.
    pattern = r'(@implementation|class)[[:space:]]+(%s)' % escaped
    roots = [(src_root, ['ios/*.mm', 'ios/*.m', 'ios/*.swift'], False)]
    if input_api.os_path.isdir(internal_root):
        roots.append((internal_root, ['*.mm', '*.m', '*.swift'], True))

    definition = re.compile(r'(?:@implementation|\bclass)\s+(\w+)\b')
    sources = {}
    for cwd, pathspecs, is_internal in roots:
        matched_files = _GitGrepFiles(input_api, cwd, pattern, pathspecs)
        if matched_files is None:
            return None
        for rel_path in matched_files:
            abs_path = input_api.os_path.join(cwd, rel_path)
            contents = input_api.ReadFile(abs_path)
            for defined in set(definition.findall(contents)):
                if defined in class_names:
                    sources.setdefault(defined, []).append(
                        (abs_path, contents, is_internal)
                    )
    return sources


def _MethodDefinedIn(method, contents):
    prefixes = '|'.join(_TEST_METHOD_PREFIXES)
    return re.search(r'\b(?:%s)?%s\b' % (prefixes, re.escape(method)), contents)


def CheckTestExpectationsTestsExist(
    input_api,
    output_api,
    file_paths,
    allow_internal_tests=False,
    find_test_sources=None,
):
    """Warns when a changed expectation names a test that cannot be found.

    This catches typos and expectations left behind for deleted or renamed
    tests. It is a warning rather than an error because tests can be defined
    in ways this check does not understand (e.g. methods inherited from a
    base class or generated at runtime).

    When `allow_internal_tests` is False, also warns if a test class is only
    defined in the internal repository.

    `find_test_sources` maps a set of class names to
    {class name: [(path, contents, is_internal)]}, or None if the lookup failed
    and the check should be skipped.
    """
    changed_lines = []
    for f in _AffectedExpectationsFiles(input_api, file_paths):
        changed = {num for num, _ in f.ChangedContents()}
        for line in _ParseExpectationLines(
            f.LocalPath(), f.NewContents(), changed
        ):
            if line.changed:
                changed_lines.append(line)
    if not changed_lines:
        return []

    if find_test_sources is None:
        find_test_sources = _FindTestSourcesWithGit
    class_names = {line.test_id.split('/')[0] for line in changed_lines}
    sources = find_test_sources(input_api, class_names)
    if sources is None:
        return []

    results = []
    for line in changed_lines:
        class_name, _, method = line.test_id.partition('/')
        class_sources = sources.get(class_name)
        if not class_sources:
            internal_hint = ''
            if not allow_internal_tests:
                internal_hint = (
                    ' If this is an internal test, its expectation belongs in '
                    'the internal test expectations file.'
                )
            results.append(
                output_api.PresubmitPromptWarning(
                    f'{line.Location()}: Could not find test class '
                    f"'{class_name}':\n  {line.text}\n"
                    'Check for typos, or remove the expectation if the test '
                    f'was deleted or renamed.{internal_hint}'
                )
            )
            continue

        if not allow_internal_tests and all(
            is_internal for _, _, is_internal in class_sources
        ):
            results.append(
                output_api.PresubmitPromptWarning(
                    f"{line.Location()}: '{class_name}' is an internal test, "
                    f'but this file is public:\n  {line.text}\n'
                    'Move the expectation to the internal test expectations '
                    'file.'
                )
            )

        if method and not any(
            _MethodDefinedIn(method, contents)
            for _, contents, _ in class_sources
        ):
            results.append(
                output_api.PresubmitPromptWarning(
                    f"{line.Location()}: Could not find test method '{method}' "
                    f"in the sources of '{class_name}':\n  {line.text}\n"
                    'Check for typos, or remove the expectation if the test '
                    'was deleted or renamed.'
                )
            )
    return results


_TEST_SOURCE_EXTENSIONS = ('.mm', '.m', '.swift')
# Matches primary class definitions while excluding Objective-C categories such
# as `@implementation Foo (Category)`.
_PRIMARY_CLASS_DEF_PATTERN = re.compile(
    r'(?:@implementation\s+(\w+)\b(?!\s*\()|\bclass\s+(\w+)\b)'
)
# Matches any class or Objective-C category where test methods may live.
_CLASS_OR_CATEGORY_DEF_PATTERN = re.compile(
    r'(?:@implementation|\bclass)\s+(\w+)\b'
)


def _StripLineComments(lines):
    """Joins `lines` with `//` line comments stripped."""
    return '\n'.join(re.sub(r'//.*', '', line) for line in lines)


def _FindPrimaryClasses(text):
    """Returns the set of primary class names defined in `text`."""
    return {
        m.group(1) or m.group(2)
        for m in _PRIMARY_CLASS_DEF_PATTERN.finditer(text)
    }


def _LoadExpectationsByClass(input_api, file_paths, affected_by_path):
    """Returns `{class_name: [_ExpectationLine, ...]}` for `file_paths`.

    Uses `NewContents()` for any expectation file modified in this CL, and
    reads unmodified files from disk.
    """
    repo_root = input_api.change.RepositoryRoot()
    expected_by_class = {}
    for file_path in file_paths:
        norm_path = file_path.replace('\\', '/')
        if norm_path in affected_by_path:
            affected_file = affected_by_path[norm_path]
            if affected_file.Action() == 'D':
                continue
            contents = affected_file.NewContents()
        else:
            abs_path = input_api.os_path.join(repo_root, file_path)
            if not input_api.os_path.exists(abs_path):
                continue
            contents = input_api.ReadFile(abs_path).splitlines()
        for entry in _ParseExpectationLines(norm_path, contents, set()):
            class_name = entry.test_id.split('/', 1)[0]
            expected_by_class.setdefault(class_name, []).append(entry)
    return expected_by_class


def CheckRemovedTestsInExpectations(input_api, output_api, file_paths):
    """Warns when deleted or renamed tests leave stale expectations behind.

    Scans modified or deleted `.mm`, `.m`, and `.swift` files for test classes
    or methods that are still referenced by `file_paths` in this CL.
    """
    affected_files = list(input_api.AffectedFiles(include_deletes=True))
    source_files = [
        f
        for f in affected_files
        if f.LocalPath().endswith(_TEST_SOURCE_EXTENSIONS)
    ]
    if not any(f.Action() != 'A' and f.OldContents() for f in source_files):
        return []

    affected_by_path = {
        f.LocalPath().replace('\\', '/'): f for f in affected_files
    }
    expected_by_class = _LoadExpectationsByClass(
        input_api, file_paths, affected_by_path
    )
    if not expected_by_class:
        return []

    # Collect post-CL definitions across all affected source files (including
    # newly added files) so moving a test between files does not warn.
    new_primary_classes = set()
    new_texts_by_class = {}
    file_texts = []
    for f in source_files:
        new_text = (
            '' if f.Action() == 'D' else _StripLineComments(f.NewContents())
        )
        if new_text:
            new_primary_classes |= _FindPrimaryClasses(new_text)
            for cls in set(_CLASS_OR_CATEGORY_DEF_PATTERN.findall(new_text)):
                if cls in expected_by_class:
                    new_texts_by_class.setdefault(cls, []).append(new_text)
        if f.Action() != 'A' and f.OldContents():
            old_text = _StripLineComments(f.OldContents())
            file_texts.append((old_text, new_text))

    removed_classes = set()
    removed_methods = set()
    for old_text, new_text in file_texts:
        old_primary = _FindPrimaryClasses(old_text)
        for cls in old_primary & expected_by_class.keys():
            if cls not in new_primary_classes:
                removed_classes.add(cls)

        old_any_classes = set(_CLASS_OR_CATEGORY_DEF_PATTERN.findall(old_text))
        for cls in old_any_classes & expected_by_class.keys():
            if cls in removed_classes:
                continue
            for entry in expected_by_class[cls]:
                _, _, method = entry.test_id.partition('/')
                if not method:
                    continue
                if _MethodDefinedIn(method, old_text) and not _MethodDefinedIn(
                    method, new_text
                ):
                    if not any(
                        _MethodDefinedIn(method, other_new)
                        for other_new in new_texts_by_class.get(cls, [])
                    ):
                        removed_methods.add((cls, method))

    results = []
    for cls, entries in expected_by_class.items():
        if cls in removed_classes:
            for entry in entries:
                results.append(
                    output_api.PresubmitPromptWarning(
                        f"{entry.Location()}: Test class '{cls}' appears to "
                        'have been deleted or renamed, leaving a stale '
                        f'expectation:\n  {entry.text}\n'
                        f'Update or remove this line in {entry.path}.'
                    )
                )
            continue

        for entry in entries:
            _, _, method = entry.test_id.partition('/')
            if method and (cls, method) in removed_methods:
                results.append(
                    output_api.PresubmitPromptWarning(
                        f"{entry.Location()}: Test method '{cls}/{method}' "
                        'appears to have been deleted or renamed, leaving a '
                        f'stale expectation:\n  {entry.text}\n'
                        f'Update or remove this line in {entry.path}.'
                    )
                )
    return results
