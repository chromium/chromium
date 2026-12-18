# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for ios.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

import os
import re
import subprocess
import xml.etree.ElementTree as ElementTree

NULLABILITY_PATTERN = r'(nonnull|nullable|_Nullable|_Nonnull)'
TODO_PATTERN = r'TO[D]O\(([^\)]*)\)'
BUG_PATTERN = r'^(crbug\.com|b)/\d+$'
DEPRECATED_BUG_PATTERN = r'^b/\d+$'
INCLUDE_PATTERN = r'^#include'
PIPE_IN_COMMENT_PATTERN = r'//.*[^|]\|(?!\|)'
IOS_PACKAGE_PATTERN = r'^ios'
BOXED_BOOL_PATTERN = r'@\((YES|NO)\)'
USER_DEFAULTS_PATTERN = r'\[NSUserDefaults standardUserDefaults]'
UMBRELLA_HEADER_PATTERN = r'#import\s+<([\w]+)\/(?!\1\.h)[^>]+>'
# System include directories under `/usr/include/` that are not Apple
# frameworks and do not provide a single umbrella header (e.g. `<objc/objc.h>`
# does not include `<objc/runtime.h>`).
_NON_FRAMEWORK_HEADER_DIRS = frozenset(
    {
        'CommonCrypto',
        'arpa',
        'libkern',
        'mach',
        'net',
        'netinet',
        'netinet6',
        'objc',
        'os',
        'sys',
        'xpc',
    }
)
UNITTEST_FILE_PATTERN = r'_unittests?\.(mm|cc)$'
OCMOCK_VERIFY_TEST_FILE_PATTERN = r'_(?:unittests?|inttests?)\.mm$'
# Matches standalone `[mock verify];` calls (including multiline calls ending
# with `verify];`, inline bodies like `void TearDown() { [mock verify]; }`, and
# calls followed by trailing `/* ... */` comments) while excluding
# verify-after-running chains like `[[mock verify] someMethod:]`,
# `[mock verifyWithDelay:...]`, and selector arguments like
# `[obj setSomething:verify];`.
BARE_OCMOCK_VERIFY_PATTERN = r'(?:^|\s)verify\s*\]\s*;(?:\s|\}|$)'
OCM_VERIFY_ALL_PATTERN = r'\bOCMVerifyAll\s*\('
CHROME_COORDINATOR_SUBCLASSING_IMPORT_PATTERN = (
    r'^\s*#\s*(import|include)\s+"ios/chrome/browser/shared/coordinator/'
    r'chrome_coordinator/chrome_coordinator\+subclassing\.h"'
)
SYSTEM_COLORS_PATTERN = (
    r'\[UIColor (?!white|black|clear)[a-z][a-zA-Z]*Color\]|'
    r'UIColor\.(?!white|black|clear)[a-z][a-zA-Z]*Color'
)
# Best-effort heuristics for raw GCD calls; intentionally simple line-based
# patterns (won't match arbitrary Swift receiver names or multi-line chains).
GCD_DISPATCH_PATTERN = (
    r'\bdispatch_(?:async|after|sync|barrier_async|barrier_sync|'
    r'group_async|group_notify|async_f|after_f|sync_f|'
    r'barrier_async_f|barrier_sync_f|group_async_f|group_notify_f)\s*\('
)
SWIFT_GCD_DISPATCH_PATTERN = (
    r'(?:\bDispatchQueue\b[^\n]*\.(?:async|asyncAfter|sync)\s*[({]|'
    r'\b\w*[Qq]ueue\.(?:async|sync)\s*[({]|'
    r'\.asyncAfter\s*\(|\.notify\s*\([^)\n]*\bqueue:)'
)
GCD_EXTENSION_PATH_PATTERN = r'^ios/chrome/[^/]*extension/'

# Color management constants
COLOR_SHARED_DIR = 'ios/chrome/common/ui/colors/'
COLOR_FILE_PATTERN = '.colorset/Contents.json'


def FormatMessageWithFiles(message, errors):
    """Helper to format warning/error messages with affected files."""
    if not errors:
        return message
    return '\n'.join([message + '\n\nAffected file(s):'] + errors) + '\n'


def IsSubListOf(needle, hay):
    """Returns whether there is a slice of |hay| equal to |needle|."""
    for i, line in enumerate(hay):
        if line == needle[0]:
            if needle == hay[i : i + len(needle)]:
                return True
    return False


def _CheckNullabilityAnnotations(input_api, output_api):
    """Checks whether there are nullability annotations in ios code.

    They are accepted in ios/web_view/public since it tries to mimic
    the platform library but not anywhere else.
    """
    nullability_regex = input_api.re.compile(NULLABILITY_PATTERN)

    errors = []
    for f in input_api.AffectedFiles():
        if (
            f.LocalPath().startswith('ios/web_view/public/')
            or f.LocalPath().startswith('ios/third_party/')
            or f.LocalPath().endswith(('.md', 'PRESUBMIT_test.py'))
        ):
            # ios/web_view/public tries to mimic an existing API that
            # might have nullability in it and that is acceptable.
            continue
        for line_num, line in f.ChangedContents():
            if nullability_regex.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))
    if not errors:
        return []

    plural_suffix = '' if len(errors) == 1 else 's'
    warning_message = (
        'Found Nullability annotation%(plural)s. '
        'These should only be used when needed for Swift interop.'
        % {'plural': plural_suffix}
    )

    return [output_api.PresubmitPromptWarning(warning_message, items=errors)]


def _CheckBugInToDo(input_api, output_api):
    """Checks whether TODOs in ios code are identified by a bug number."""
    errors = []
    warnings = []
    for f in input_api.AffectedFiles():
        if f.LocalPath().endswith(('.md', 'PRESUBMIT_test.py')):
            continue
        for line_num, line in f.ChangedContents():
            if _HasToDoWithNoBug(input_api, line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))
            if _HasToDoWithDeprecatedBug(input_api, line):
                warnings.append('%s:%s' % (f.LocalPath(), line_num))
    if not errors and not warnings:
        return []

    output = []
    if errors:
        singular_article = 'a ' if len(errors) == 1 else ''
        plural_suffix = '' if len(errors) == 1 else 's'
        error_message = (
            '\n'.join(
                [
                    'Found TO'
                    'DO%(plural)s without %(a)sbug number%(plural)s (expected format '
                    'is "TO'
                    'DO(crbug.com/######)"):'
                    % {'plural': plural_suffix, 'a': singular_article}
                ]
                + errors
            )
            + '\n'
        )
        output.append(output_api.PresubmitError(error_message))

    if warnings:
        singular_article = 'a ' if len(warnings) == 1 else ''
        plural_suffix = '' if len(warnings) == 1 else 's'
        warning_message = (
            '\n'.join(
                [
                    'Found TO'
                    'DO%(plural)s with %(a)sdeprecated bug link%(plural)s (found '
                    '"b/#####", expected format is "crbug.com/######"):'
                    % {'plural': plural_suffix, 'a': singular_article}
                ]
                + warnings
            )
            + '\n'
        )
        output.append(output_api.PresubmitPromptWarning(warning_message))

    return output


def _CheckHasNoIncludeDirectives(input_api, output_api):
    """Checks that #include preprocessor directives are not present."""
    errors = []
    for f in input_api.AffectedFiles():
        if not _IsInIosPackage(input_api, f.LocalPath()):
            continue
        _, ext = os.path.splitext(f.LocalPath())
        if ext != '.mm':
            continue
        for line_num, line in f.ChangedContents():
            if _HasIncludeDirective(input_api, line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))
    if not errors:
        return []

    singular_plural = 'it' if len(errors) == 1 else 'them'
    plural_suffix = '' if len(errors) == 1 else 's'
    error_message = (
        '\n'.join(
            [
                'Found usage of `#include` preprocessor directive%(plural)s! Please, '
                'replace %(singular_plural)s with `#import` preprocessor '
                'directive%(plural)s instead. '
                'Consider replacing all existing `#include` with `#import` (if any) in '
                'this file for the code clean up. See '
                'https://chromium.googlesource.com/chromium/src.git/+/refs/heads/main'
                '/styleguide/objective-c/objective-c.md'
                '#import-and-include-in-the-directory for more details. '
                '\n\nAffected file%(plural)s:'
                % {'plural': plural_suffix, 'singular_plural': singular_plural}
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitError(error_message)]


def _CheckHasNoPipeInComment(input_api, output_api):
    """Checks that comments don't contain pipes."""
    pipe_regex = input_api.re.compile(PIPE_IN_COMMENT_PATTERN)

    errors = []
    for f in input_api.AffectedFiles():
        if not _IsInIosPackage(input_api, f.LocalPath()):
            continue
        if f.LocalPath().endswith(('.md', 'PRESUBMIT_test.py')):
            continue
        for line_num, line in f.ChangedContents():
            if pipe_regex.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))
    if not errors:
        return []
    warning_message = (
        '\n'.join(
            [
                'Please use backticks "`" instead of pipes "|" if you need to quote'
                ' variable names and symbols in comments.\n'
                'Found potential uses of pipes in:'
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitPromptWarning(warning_message)]


def _CheckCanImproveTestUsingExpectNSEQ(input_api, output_api):
    """Checks that test files use EXPECT_NSEQ when possible."""
    errors = []
    # Substrings that should not be used together with EXPECT_TRUE or
    # EXPECT_FALSE in tests.
    wrong_patterns = ["isEqualToString:", "isEqualToData:", "isEqualToArray:"]
    for f in input_api.AffectedFiles():
        if '_unittest.' not in f.LocalPath():
            continue
        for line_num, line in f.ChangedContents():
            if line.startswith(("EXPECT_TRUE", "EXPECT_FALSE")):
                # Condition is in one line.
                if any(x in line for x in wrong_patterns):
                    errors.append('%s:%s' % (f.LocalPath(), line_num))
                # Condition is split on multiple lines.
                elif not line.endswith(";"):
                    # Check this is not the last line.
                    if line_num < len(f.NewContents()):
                        next_line = f.NewContents()[line_num]
                        if any(x in next_line for x in wrong_patterns):
                            errors.append('%s:%s' % (f.LocalPath(), line_num))

    if not errors:
        return []

    plural_suffix = '' if len(errors) == 1 else 's'
    warning_message = (
        '\n'.join(
            [
                'Found possible improvement in unittest. Prefer using'
                ' EXPECT_NSEQ() or EXPECT_NSNE() when possible.'
                '\n\nAffected file%(plural)s:'
                % {
                    'plural': plural_suffix,
                }
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitPromptWarning(warning_message)]


def _CheckExpectOCMockVerify(input_api, output_api):
    """Checks that unit/integration tests use EXPECT_OCMOCK_VERIFY."""
    test_file_regex = input_api.re.compile(OCMOCK_VERIFY_TEST_FILE_PATTERN)
    bare_verify_regex = input_api.re.compile(BARE_OCMOCK_VERIFY_PATTERN)
    verify_all_regex = input_api.re.compile(OCM_VERIFY_ALL_PATTERN)

    errors = []
    for f in input_api.AffectedFiles(include_deletes=False):
        local_path = f.LocalPath().replace('\\', '/')
        if not local_path.startswith('ios/') or local_path.startswith(
            'ios/third_party/'
        ):
            continue
        if not test_file_regex.search(local_path):
            continue
        for line_num, line in f.ChangedContents():
            code_line = line.split('//', 1)[0].rstrip()
            if code_line.lstrip().startswith(('/*', '*')):
                continue
            if bare_verify_regex.search(code_line) or verify_all_regex.search(
                code_line
            ):
                errors.append('%s:%s' % (f.LocalPath(), line_num))

    if not errors:
        return []

    error_message = (
        'Use `EXPECT_OCMOCK_VERIFY(mock)` (for test outcomes) or '
        '`ASSERT_OCMOCK_VERIFY(mock)` (when the test must stop on '
        'precondition/invariant failure, e.g. before invoking a captured '
        'callback) from `third_party/ocmock/gtest_support.h` instead of '
        '`[mock verify]` or `OCMVerifyAll(mock)` in GTest unit and '
        'integration tests. Bare `[mock verify]` and `OCMVerifyAll` throw an '
        'uncaught `NSException` in GTest, aborting the test process and '
        'skipping `TearDown()`.'
    )
    return [output_api.PresubmitError(error_message, items=errors)]


def _IsInIosPackage(input_api, path):
    """Returns True if path is within ios package"""
    ios_package_regex = input_api.re.compile(IOS_PACKAGE_PATTERN)

    return ios_package_regex.search(path)


def _HasIncludeDirective(input_api, line):
    """Returns True if #include is found in the line"""
    include_regex = input_api.re.compile(INCLUDE_PATTERN)

    return include_regex.search(line)


def _HasToDoWithNoBug(input_api, line):
    """Returns True if TODO is not identified by a bug number."""
    todo_regex = input_api.re.compile(TODO_PATTERN)
    bug_regex = input_api.re.compile(BUG_PATTERN)

    todo_match = todo_regex.search(line)
    if not todo_match:
        return False

    return not bug_regex.match(todo_match.group(1))


def _HasToDoWithDeprecatedBug(input_api, line):
    """Returns True if TODO is identified by a deprecated bug number format."""
    todo_regex = input_api.re.compile(TODO_PATTERN)
    deprecated_bug_regex = input_api.re.compile(DEPRECATED_BUG_PATTERN)

    todo_match = todo_regex.search(line)
    if not todo_match:
        return False
    return deprecated_bug_regex.match(todo_match.group(1))


def _CheckHasNoBoxedBOOL(input_api, output_api):
    """Checks that there are no @(YES) or @(NO)."""
    boxed_BOOL_regex = input_api.re.compile(BOXED_BOOL_PATTERN)

    errors = []
    for f in input_api.AffectedFiles():
        if f.LocalPath().endswith(('.md', 'PRESUBMIT_test.py')):
            continue
        for line_num, line in f.ChangedContents():
            if boxed_BOOL_regex.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))
    if not errors:
        return []

    plural_suffix = '' if len(errors) == 1 else 's'
    warning_message = (
        'Found boxed BOOL%(plural)s. '
        'Prefer @YES or @NO in ios code:' % {'plural': plural_suffix}
    )

    return [output_api.PresubmitPromptWarning(warning_message, items=errors)]


def _CheckNoTearDownEGTest(input_api, output_api):
    """Checks that `- (void)tearDown {` is not present in an egtest.mm"""
    errors = []
    for f in input_api.AffectedFiles():
        if '_egtest.' not in f.LocalPath():
            continue
        for line_num, line in f.ChangedContents():
            if line.startswith("- (void)tearDown {"):
                errors.append('%s:%s' % (f.LocalPath(), line_num))

    if not errors:
        return []
    warning_message = (
        '\n'.join(
            [
                'Do not override `- (void)tearDown` in EarlGrey tests. '
                'Host app state is wiped automatically between tests; for '
                'non-sandbox cleanup, register a block with '
                '`addTeardownBlock:` or `setTearDownHandler:` instead:'
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitError(warning_message)]


def _IsAlphabeticallySortedXML(file):
    """Check that the `file` is alphabetically sorted"""
    parser = ElementTree.XMLParser(
        target=ElementTree.TreeBuilder(insert_comments=True)
    )
    with open(file, 'r', encoding='utf8') as xml_file:
        tree = ElementTree.parse(xml_file, parser)
    root = tree.getroot()

    original_tree_string = ElementTree.tostring(root, encoding='utf8')

    messages_element = tree.findall('.//messages')[0]
    messages = messages_element.findall('message')
    messages.sort(key=lambda message: message.attrib["name"])
    for message in messages:
        messages_element.remove(message)
    for message in messages:
        messages_element.append(message)
    ordered_tree_string = ElementTree.tostring(root, encoding='utf8')
    return ordered_tree_string == original_tree_string


def _CheckOrderedStringFile(input_api, output_api):
    """Checks that the string files are alphabetically ordered"""
    errors = []
    for f in input_api.AffectedFiles(include_deletes=False):
        if not f.LocalPath().endswith("_strings.grd"):
            continue
        if not _IsAlphabeticallySortedXML(f.AbsoluteLocalPath()):
            errors.append(
                '  python3 ios/tools/order_string_file.py ' + f.LocalPath()
            )

    if not errors:
        return []
    warning_message = (
        '\n'.join(['Files not alphabetically sorted, try running:'] + errors)
        + '\n'
    )

    return [output_api.PresubmitPromptWarning(warning_message)]


def _CheckOrderedFlagsFile(input_api, output_api):
    """Checks that the flag description files are alphabetically ordered"""
    # The order_flags.py script calls `gclient root` which is not available
    # on Windows CI bots, causing all CLs that touch
    # ios_chrome_flag_descriptions.{h,cc} to fail presubmit on Windows.
    if input_api.platform == 'win32':
        return []
    h_file = None
    for f in input_api.AffectedFiles(include_deletes=False):
        if f.LocalPath().endswith('ios_chrome_flag_descriptions.h'):
            h_file = f.LocalPath()

    if h_file:
        try:
            command = [
                input_api.python3_executable,
                'tools/order_flags.py',
                '--check',
            ]
            if h_file:
                command.extend(['--h-file', h_file])
            subprocess.check_output(command, stderr=subprocess.STDOUT)
        except subprocess.CalledProcessError as e:
            message = 'Flag description files not alphabetically sorted.\n'
            message += e.output.decode('utf-8')
            message += '\nPlease run: python3 ios/tools/order_flags.py'
            return [output_api.PresubmitError(message)]

    return []


def _CheckNotUsingNSUserDefaults(input_api, output_api):
    """Checks the added code to limit new usage of NSUserDefaults"""
    user_defaults_regex = input_api.re.compile(USER_DEFAULTS_PATTERN)

    errors = []
    for f in input_api.AffectedFiles():
        if not f.LocalPath().endswith('.mm'):
            continue
        for line_num, line in f.ChangedContents():
            if user_defaults_regex.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))

    if not errors:
        return []
    warning_message = (
        '\n'.join(
            [
                'A new use of NSUserDefaults was added. If this is a newly added key '
                'consider storing it to PrefService instead.'
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitPromptWarning(warning_message)]


def _CheckNewColorIntroduction(input_api, output_api):
    """Checks for new or modified colorset files.

    Ensures colors are properly added to the shared directory.
    """
    results = []  # noqa: F841

    affected_files = [
        f
        for f in input_api.AffectedFiles()
        if f.LocalPath().endswith(COLOR_FILE_PATTERN)
    ]

    warnings = {'shared_added': [], 'shared_modified': [], 'other_modified': []}
    errors = []

    for affected_file in affected_files:
        action = affected_file.Action()
        local_path = affected_file.LocalPath()
        file_path_error = '%s' % (affected_file.LocalPath())

        if COLOR_SHARED_DIR in local_path:
            if action == 'A':
                warnings['shared_added'].append(file_path_error)
            elif action == 'M':
                warnings['shared_modified'].append(file_path_error)
        else:
            if action == 'A':
                errors.append(file_path_error)
            elif action == 'M':
                warnings['other_modified'].append(file_path_error)

    output = []

    if errors:
        error_message = (
            'New color(s) must be added to the %s directory.' % COLOR_SHARED_DIR
        )
        output.append(
            output_api.PresubmitError(
                FormatMessageWithFiles(error_message, errors)
            )
        )

    warning_message = (
        'Please ensure the color does not already exist in the '
        'shared %s directory.' % COLOR_SHARED_DIR
    )

    if warnings['shared_added']:
        shared_added_message = 'New color(s) added in %s. %s' % (
            COLOR_SHARED_DIR,
            warning_message,
        )
        output.append(
            output_api.PresubmitPromptWarning(
                FormatMessageWithFiles(
                    shared_added_message, warnings['shared_added']
                )
            )
        )

    if warnings['shared_modified']:
        shared_modified_message = 'Color(s) modified in %s. %s' % (
            COLOR_SHARED_DIR,
            warning_message,
        )
        output.append(
            output_api.PresubmitPromptWarning(
                FormatMessageWithFiles(
                    shared_modified_message, warnings['shared_modified']
                )
            )
        )

    if warnings['other_modified']:
        modified_message = 'Color(s) modified. %s' % warning_message
        output.append(
            output_api.PresubmitPromptWarning(
                FormatMessageWithFiles(
                    modified_message, warnings['other_modified']
                )
            )
        )

    return output


def _CheckStyleESLint(input_api, output_api):
    results = []

    try:
        import sys

        old_sys_path = sys.path[:]
        cwd = input_api.PresubmitLocalPath()
        sys.path += [input_api.os_path.join(cwd, '..', 'tools')]
        from web_dev_style import presubmit_support

        results += presubmit_support.CheckStyleESLint(input_api, output_api)
    finally:
        sys.path = old_sys_path

    return results


def _CheckUIGraphicsBeginImageContextWithOptions(input_api, output_api):
    """Checks that UIGraphicsBeginImageContext and
    UIGraphicsBeginImageContextWithOptions are not used"""
    deprecated_regex = input_api.re.compile(
        r'UIGraphicsBeginImageContext(WithOptions)?\('
    )

    errors = []
    for f in input_api.AffectedFiles():
        if not f.LocalPath().endswith('.mm'):
            continue
        for line_num, line in f.ChangedContents():
            if deprecated_regex.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))

    if not errors:
        return []
    error_message = (
        '\n'.join(
            [
                'UIGraphicsBeginImageContext and '
                'UIGraphicsBeginImageContextWithOptions are deprecated, use '
                'UIGraphicsImageRenderer instead.'
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitError(error_message)]


def _CheckOmniboxTextInEgtest(input_api, output_api):
    """Checks use of OmniboxText or chrome_test_util::OmniboxText in egtests."""
    pattern = input_api.re.compile(r'(OmniboxText)')

    errors = []
    for f in input_api.AffectedFiles():
        if not f.LocalPath().endswith('_egtest.mm'):
            continue
        for line_num, line in f.ChangedContents():
            if pattern.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))

    if not errors:
        return []
    warning_message = (
        '\n'.join(
            [
                'Please use [ChromeEarlGrey waitForWebStateVisibleURL:] to check for '
                'URL load in the browser'
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitPromptWarning(warning_message)]


def _CheckUmbrellaHeaderUsage(input_api, output_api):
    """Checks for individual system header imports instead of umbrella headers."""
    umbrella_regex = input_api.re.compile(UMBRELLA_HEADER_PATTERN)

    errors = []
    file_filter = lambda f: f.LocalPath().endswith(('.mm', '.h'))  # noqa: E731

    for f in input_api.AffectedSourceFiles(file_filter):
        for line_num, line in f.ChangedContents():
            match = umbrella_regex.search(line)
            if match:
                framework_name = match.group(1)
                if framework_name in _NON_FRAMEWORK_HEADER_DIRS:
                    continue
                errors.append(
                    '%s:%s (Found: %s. Use <%s/%s.h> instead)'
                    % (
                        f.LocalPath(),
                        line_num,
                        line.strip(),
                        framework_name,
                        framework_name,
                    )
                )
    if not errors:
        return []

    warning_message = (
        'Always use Umbrella Headers for system frameworks. Importing '
        'individual headers increases compilation time and breaks module '
        'optimization.'
    )

    return [output_api.PresubmitPromptWarning(warning_message, items=errors)]


def _CheckNoFlakyUnitTest(input_api, output_api):
    """Checks that there are no tests with FLAKY_ prefix."""
    flaky_specifier_pattern = input_api.re.compile(r'\bFLAKY_')

    unittest_regex = input_api.re.compile(UNITTEST_FILE_PATTERN)
    errors = []
    for f in input_api.AffectedFiles():
        if not unittest_regex.search(f.LocalPath()):
            continue
        for line_num, line in f.ChangedContents():
            if line.lstrip().startswith('//'):
                continue
            if flaky_specifier_pattern.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))

    if not errors:
        return []
    error_message = (
        '\n'.join(
            [
                'Unit tests must not be marked as FLAKY_. If a test is flaky, use '
                'DISABLED_ instead.'
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitError(error_message)]


def _CheckChromeCoordinatorSubclassingHeaderNotImportedInHeaders(
    input_api, output_api
):
    """Checks that chrome_coordinator+subclassing.h is only imported in .mm
    files.

    The header declares additional ChromeCoordinator designated initializers.
    If it were imported in a header, every file importing that header would see
    them, and every ChromeCoordinator subclass with its own designated
    initializer would then fail to compile under -Wobjc-designated-initializers.
    """
    import_regex = input_api.re.compile(
        CHROME_COORDINATOR_SUBCLASSING_IMPORT_PATTERN
    )
    file_filter = lambda f: f.LocalPath().endswith('.h')  # noqa: E731

    errors = []
    for f in input_api.AffectedSourceFiles(file_filter):
        for line_num, line in f.ChangedContents():
            if import_regex.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))

    if not errors:
        return []
    error_message = (
        '\n'.join(
            [
                'chrome_coordinator+subclassing.h must only be imported in .mm '
                'files, never in headers; see the comment in that header.'
            ]
            + errors
        )
        + '\n'
    )

    return [output_api.PresubmitError(error_message)]


def _CheckUsageOfSystemColors(input_api, output_api):
    """Checks whether there are forbidden system color used in ios code.

    Only white, black and clear colors are accepted.
    """
    system_colors_regex = input_api.re.compile(SYSTEM_COLORS_PATTERN)

    errors = []
    file_filter = lambda f: f.LocalPath().endswith(('.mm', '.h'))  # noqa: E731
    for f in input_api.AffectedSourceFiles(file_filter):
        for line_num, line in f.ChangedContents():
            if system_colors_regex.search(line):
                errors.append('%s:%s' % (f.LocalPath(), line_num))
    if not errors:
        return []

    warning_message = (
        'Found forbidden usage of system colors. '
        'Only white, black and clear colors are accepted. '
        'Prefer semantic colors in ios code instead of the system ones:'
    )

    return [output_api.PresubmitPromptWarning(warning_message, items=errors)]


def _CheckLargeImagesets(input_api, output_api):
    """Checks that no large (> 100pt) PDF or SVG files are added to
    .imageset directories.
    """
    import re

    def get_svg_dimensions(file_contents):
        try:
            import xml.etree.ElementTree as ET

            if isinstance(file_contents, bytes):
                text = file_contents.decode('utf-8', errors='ignore')
            else:
                text = file_contents

            root = ET.fromstring(text)
            w_str = root.attrib.get('width', '')
            h_str = root.attrib.get('height', '')
            viewbox_str = root.attrib.get('viewBox', '') or root.attrib.get(
                'viewbox', ''
            )

            def parse_val(v):
                if not v:
                    return 0.0
                m = re.match(r'^([\d.]+)', str(v).strip())
                return float(m.group(1)) if m else 0.0

            w, h = parse_val(w_str), parse_val(h_str)
            if (w == 0.0 or h == 0.0) and viewbox_str:
                parts = re.split(r'[\s,]+', viewbox_str.strip())
                if len(parts) >= 4:
                    w = parse_val(parts[2])
                    h = parse_val(parts[3])
            return w, h
        except Exception:
            return 0.0, 0.0

    def get_pdf_dimensions(file_contents):
        try:
            if isinstance(file_contents, str):
                file_bytes = file_contents.encode('latin-1', errors='ignore')
            else:
                file_bytes = file_contents

            # The PDF spec specifies that MediaBox can have whitespace or
            # newlines.
            pattern = re.compile(
                rb'/MediaBox\s*\[\s*(-?[\d.]+)\s+(-?[\d.]+)\s+'
                rb'(-?[\d.]+)\s+(-?[\d.]+)\s*\]'
            )
            match = pattern.search(file_bytes)
            if match:
                llx = float(match.group(1))
                lly = float(match.group(2))
                urx = float(match.group(3))
                ury = float(match.group(4))
                return abs(urx - llx), abs(ury - lly)
        except Exception:
            pass
        return 0.0, 0.0

    errors = []
    for f in input_api.AffectedFiles(include_deletes=False):
        if f.Action() != 'A':
            continue
        local_path = f.LocalPath()
        lower_path = local_path.lower()
        if '.imageset/' not in lower_path:
            continue

        if lower_path.endswith('.svg'):
            is_svg = True
        elif lower_path.endswith('.pdf'):
            is_svg = False
        else:
            continue

        try:
            with open(f.AbsoluteLocalPath(), 'rb') as fp:
                file_contents = fp.read()
        except (IOError, OSError):
            file_contents = input_api.ReadFile(f.AbsoluteLocalPath(), mode='rb')

        if is_svg:
            w, h = get_svg_dimensions(file_contents)
        else:
            w, h = get_pdf_dimensions(file_contents)

        if w > 100.0 or h > 100.0:
            errors.append('%s (%.1fx%.1f pt)' % (local_path, w, h))

    if not errors:
        return []

    warning_message = (
        'Large vector assets (> 100pt) found in .imageset directories.\n'
        'Apple actool rasterizes these at compile time into uncompressed\n'
        '32-bit ARGB bitmaps, which severely bloats the Assets.car binary\n'
        'size. Please use @2x and @3x PNGs instead.\n'
        'Files:\n'
    )

    return [output_api.PresubmitError(warning_message, items=errors)]


def _IsDocumentationSvg(svg_abs_path):
    """Returns whether the SVG at `svg_abs_path` is a documentation diagram.

    An SVG is treated as a documentation diagram only if there is positive
    evidence that docs use it: either a PNG render with the same name already
    exists next to it, or a Markdown file in its directory or the parent
    directory references it by file name. SVGs that are app assets have
    neither, so they are never flagged.
    """
    if os.path.isfile(svg_abs_path[: -len('.svg')] + '.png'):
        return True

    svg_dir = os.path.dirname(svg_abs_path)
    reference_regex = re.compile(
        r'(?<![\w.-])' + re.escape(os.path.basename(svg_abs_path)) + r'\b'
    )
    for doc_dir in (svg_dir, os.path.dirname(svg_dir)):
        try:
            names = os.listdir(doc_dir)
        except OSError:
            continue
        for name in names:
            if not name.lower().endswith('.md'):
                continue
            try:
                with open(
                    os.path.join(doc_dir, name),
                    encoding='utf-8',
                    errors='ignore',
                ) as md_file:
                    if reference_regex.search(md_file.read()):
                        return True
            except OSError:
                continue
    return False


def _CheckSvgHasUpdatedPng(input_api, output_api):
    """Checks that changed documentation SVGs have their PNG render updated.

    Gitiles only renders PNG, JPEG, and GIF images inline in Markdown, so
    diagrams in docs are committed as an editable SVG source plus a PNG render
    with the same name in the same directory. This check catches a
    documentation SVG that is added or modified without its PNG render also
    being added or modified.

    Only SVGs identified by `_IsDocumentationSvg` are checked. SVGs inside
    Apple asset catalogs (`.xcassets`) and `ios/third_party/` are always
    exempt, so app assets are never affected.
    """
    changed_files = {
        f.LocalPath().replace('\\', '/'): f
        for f in input_api.AffectedFiles(include_deletes=False)
    }

    stale_svgs = []
    for svg_path in sorted(changed_files):
        if not svg_path.lower().endswith('.svg'):
            continue
        if '.xcassets/' in svg_path or svg_path.startswith('ios/third_party/'):
            continue
        png_path = svg_path[: -len('.svg')] + '.png'
        if png_path in changed_files:
            continue
        if not _IsDocumentationSvg(changed_files[svg_path].AbsoluteLocalPath()):
            continue
        stale_svgs.append((svg_path, png_path))

    if not stale_svgs:
        return []

    commands = [
        '  rsvg-convert --background-color=white %s | '
        'magick - -strip -depth 8 %s' % (svg_path, png_path)
        for svg_path, png_path in stale_svgs
    ]
    error_message = (
        '\n'.join(
            [
                'SVG file(s) changed without a matching change to the PNG of '
                'the same name in the same directory. Gitiles cannot render '
                'SVGs in Markdown, so docs reference the PNG render and link '
                'to the SVG as its source. Regenerate the PNG(s) by running '
                'these commands from the src/ directory:',
                '',
            ]
            + commands
            + [
                '',
                'rsvg-convert is required because ImageMagick\'s built-in SVG '
                'renderer drops arrowheads and dash patterns. Install it with '
                '`sudo apt install librsvg2-bin` (Linux) or '
                '`brew install librsvg` (macOS). The PNG is rendered at the '
                'SVG\'s native size because Gitiles has no image sizing '
                'syntax. Reference it from Markdown as '
                '`![Alt text](diagram.png)` followed by '
                '`[SVG source](diagram.svg)`.',
            ]
        )
        + '\n'
    )
    return [output_api.PresubmitError(error_message)]


def _ImportEarlGreyHeaderUtil(input_api):
    """Imports the shared `earl_grey_header_util` module."""
    try:
        import earl_grey_header_util

        return earl_grey_header_util
    except ImportError:
        pass

    import sys

    candidates = []
    if hasattr(input_api, 'PresubmitLocalPath'):
        candidates.append(
            input_api.os_path.join(
                input_api.PresubmitLocalPath(),
                'testing',
                'earl_grey_mcp',
                'scripts',
            )
        )
    if hasattr(input_api, 'change') and hasattr(
        input_api.change, 'RepositoryRoot'
    ):
        candidates.append(
            input_api.os_path.join(
                input_api.change.RepositoryRoot(),
                'ios',
                'testing',
                'earl_grey_mcp',
                'scripts',
            )
        )

    for candidate in candidates:
        if input_api.os_path.isdir(candidate) and candidate not in sys.path:
            sys.path.append(candidate)

    import earl_grey_header_util

    return earl_grey_header_util


def _CheckEarlGreyHeaderDocstrings(input_api, output_api):
    """Checks that modified EarlGrey header methods have complete docstrings.

    Verifies that newly added or modified Objective-C methods in EarlGrey
    headers document their functionality, arguments (enclosed in backticks),
    and return values (for non-void methods).
    """
    eg_util = _ImportEarlGreyHeaderUtil(input_api)
    from pathlib import Path

    mcp_domains_path = Path(
        input_api.os_path.join(
            input_api.PresubmitLocalPath(),
            'testing',
            'earl_grey_mcp',
            'mcp_domains.yaml',
        )
    )
    if (
        not mcp_domains_path.is_file()
        and hasattr(input_api, 'change')
        and hasattr(input_api.change, 'RepositoryRoot')
    ):
        mcp_domains_path = (
            Path(input_api.change.RepositoryRoot())
            / 'ios'
            / 'testing'
            / 'earl_grey_mcp'
            / 'mcp_domains.yaml'
        )
    domain_rules = eg_util.load_domain_rules(mcp_domains_path)

    errors = []
    for filename in input_api.AffectedFiles(include_deletes=False):
        local_path = filename.LocalPath()
        if not eg_util.is_earlgrey_header(local_path, rules=domain_rules):
            continue

        changed_lines = {line_num for line_num, _ in filename.ChangedContents()}
        if not changed_lines:
            continue

        lines = filename.NewContents()
        in_interface = False
        line_idx = -1

        while line_idx + 1 < len(lines):
            line_idx += 1
            line = lines[line_idx]
            stripped = line.strip()
            if stripped.startswith('@interface '):
                in_interface = True
                continue
            if stripped.startswith('@end'):
                in_interface = False
                continue

            if not in_interface:
                continue

            if not eg_util.METHOD_START_RE.match(line):
                continue

            start_line_idx = line_idx
            full_decl, line_idx = eg_util.extract_method_declaration(
                lines, start_line_idx
            )
            end_line_idx = line_idx

            if 'NS_UNAVAILABLE' in full_decl:
                continue

            comment_lines, comment_start_line_idx = (
                eg_util.extract_preceding_comments(lines, start_line_idx)
            )

            if not any(
                line_no in changed_lines
                for line_no in range(
                    comment_start_line_idx + 1, end_line_idx + 2
                )
            ):
                continue

            doc_text = eg_util.clean_comment_text(comment_lines)
            try:
                method_info = eg_util.parse_method_declaration(full_decl)
                validation_errors = eg_util.validate_method_docstrings(
                    method_info, doc_text
                )
                selector_name = method_info.selector
            except ValueError:
                selector_name = full_decl
                validation_errors = ['Malformed method declaration']

            if validation_errors:
                errors_str = '; '.join(validation_errors)
                errors.append(
                    f'{local_path}:{start_line_idx + 1} '
                    f'({selector_name}: {errors_str})'
                )

    if not errors:
        return []

    error_message = (
        'EarlGrey header methods must have complete docstrings documenting '
        'their functionality, arguments (in backticks, e.g. `paramName`), and '
        'return values so that MCP tool schemas have complete metadata.\n'
        'See docs/ios/testing.md#accessing-app-internals for header '
        'documentation requirements and examples.'
    )
    return [output_api.PresubmitError(error_message, items=errors)]


_TEST_EXPECTATIONS_FILES = ('ios/testing/test_expectations.txt',)


def _CheckRemovedTestsInExpectations(input_api, output_api):
    """Warns when deleted or renamed tests leave stale expectations behind."""
    import sys

    old_sys_path = sys.path[:]
    try:
        sys.path.append(
            input_api.os_path.join(input_api.PresubmitLocalPath(), os.pardir)
        )
        from build.ios import presubmit_support
    finally:
        sys.path = old_sys_path
    return presubmit_support.CheckRemovedTestsInExpectations(
        input_api, output_api, _TEST_EXPECTATIONS_FILES
    )


def _CheckGrandCentralDispatchUsage(input_api, output_api):
    """Warns on new raw Grand Central Dispatch calls under ios/."""
    gcd_regex = input_api.re.compile(GCD_DISPATCH_PATTERN)
    swift_gcd_regex = input_api.re.compile(SWIFT_GCD_DISPATCH_PATTERN)
    extension_path_regex = input_api.re.compile(GCD_EXTENSION_PATH_PATTERN)

    chrome_warnings = []
    other_warnings = []
    for f in input_api.AffectedFiles(include_deletes=False):
        local_path = f.LocalPath()
        if not _IsInIosPackage(input_api, local_path):
            continue
        if local_path.startswith(
            (
                'ios/third_party/',
                'ios/testing/',
                'ios/chrome/test/',
                'ios/chrome/browser/shared/public/tracing/traced_dispatch',
                'ios/chrome/common/',
                'ios/components/credential_provider_extension/',
                'ios/components/order_file/',
                'ios/web_view/shell/',
            )
        ) or extension_path_regex.search(local_path):
            continue
        if any(
            token in local_path
            for token in (
                '_unittest.',
                '_unittests.',
                '_unittest_helper.',
                '_egtest.',
                '_inttest.',
                '_app_interface.',
                '_test.',
            )
        ):
            continue

        is_swift = local_path.endswith('.swift')
        is_c_family = local_path.endswith(('.h', '.m', '.mm', '.cc'))
        if not is_swift and not is_c_family:
            continue

        pattern = swift_gcd_regex if is_swift else gcd_regex
        is_chrome_app = local_path.startswith(
            ('ios/chrome/app/', 'ios/chrome/browser/')
        )
        for line_num, line in f.ChangedContents():
            stripped = line.lstrip()
            if stripped.startswith(('//', '/*', '*')):
                continue
            code_part = line.split('//', 1)[0]
            if pattern.search(code_part):
                entry = '%s:%s' % (local_path, line_num)
                if is_chrome_app:
                    chrome_warnings.append(entry)
                else:
                    other_warnings.append(entry)

    results = []
    if chrome_warnings:
        chrome_message = (
            'Found raw Grand Central Dispatch call(s). Prefer Chromium task '
            'runners (`base::SequencedTaskRunner` / `base::ThreadPool`) so '
            'tasks use Chromium scheduling and Perfetto tracing. When GCD is '
            'required (e.g. system APIs taking `dispatch_queue_t`, '
            'pre-message-loop startup, or Swift), use the traced helpers in '
            '`ios/chrome/browser/shared/public/tracing/traced_dispatch.h` '
            '(`TracedDispatchAsync` / `TracedDispatchAfter` / '
            '`TracedDispatchSync`; add a helper rather than dropping barrier '
            'or group semantics) or '
            '`//ios/chrome/browser/shared/public/tracing:'
            'traced_dispatch_swift` '
            '(`DispatchQueue.tracedAsync` / `DispatchQueue.tracedMainAsync` / '
            '`DispatchGroup.tracedNotify`), and add a comment explaining why '
            'GCD is needed.'
        )
        results.append(
            output_api.PresubmitPromptWarning(
                chrome_message, items=chrome_warnings
            )
        )
    if other_warnings:
        other_message = (
            'Found raw Grand Central Dispatch call(s). Prefer Chromium task '
            'runners (`base::SequencedTaskRunner`, `base::ThreadPool`, or '
            '`web::GetUIThreadTaskRunner`) so tasks use Chromium scheduling '
            'and Perfetto tracing. If GCD is genuinely required, add a comment '
            'explaining why.'
        )
        results.append(
            output_api.PresubmitNotifyResult(
                other_message, items=other_warnings
            )
        )
    return results


def CheckChange(input_api, output_api):
    results = []
    results.extend(_CheckBugInToDo(input_api, output_api))
    results.extend(_CheckNullabilityAnnotations(input_api, output_api))
    results.extend(_CheckHasNoIncludeDirectives(input_api, output_api))
    results.extend(_CheckHasNoPipeInComment(input_api, output_api))
    results.extend(_CheckHasNoBoxedBOOL(input_api, output_api))
    results.extend(_CheckNoTearDownEGTest(input_api, output_api))
    results.extend(_CheckCanImproveTestUsingExpectNSEQ(input_api, output_api))
    results.extend(_CheckExpectOCMockVerify(input_api, output_api))
    results.extend(_CheckOrderedStringFile(input_api, output_api))
    results.extend(_CheckOrderedFlagsFile(input_api, output_api))
    results.extend(_CheckNotUsingNSUserDefaults(input_api, output_api))
    results.extend(_CheckNewColorIntroduction(input_api, output_api))
    results.extend(_CheckStyleESLint(input_api, output_api))
    results.extend(
        _CheckUIGraphicsBeginImageContextWithOptions(input_api, output_api)
    )
    results.extend(_CheckOmniboxTextInEgtest(input_api, output_api))
    results.extend(_CheckUmbrellaHeaderUsage(input_api, output_api))
    results.extend(_CheckNoFlakyUnitTest(input_api, output_api))
    results.extend(
        _CheckChromeCoordinatorSubclassingHeaderNotImportedInHeaders(
            input_api, output_api
        )
    )
    results.extend(_CheckUsageOfSystemColors(input_api, output_api))
    results.extend(_CheckLargeImagesets(input_api, output_api))
    results.extend(_CheckSvgHasUpdatedPng(input_api, output_api))
    results.extend(_CheckEarlGreyHeaderDocstrings(input_api, output_api))
    results.extend(_CheckRemovedTestsInExpectations(input_api, output_api))
    results.extend(_CheckGrandCentralDispatchUsage(input_api, output_api))
    results.extend(input_api.canned_checks.RunRuff(input_api, output_api))
    results.extend(
        input_api.canned_checks.CheckPatchFormatted(
            input_api,
            output_api,
            result_factory=output_api.PresubmitError,
            bypass_warnings=False,
        )
    )
    return results


def CheckChangeOnUpload(input_api, output_api):
    return CheckChange(input_api, output_api)


def CheckChangeOnCommit(input_api, output_api):
    return CheckChange(input_api, output_api)
