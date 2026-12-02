#!/usr/bin/env python3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Makes sure that files include headers from allowed directories.

Checks DEPS files in the source tree for rules, and applies those rules to
"#include" and "import" directives in the .cpp, .java, and .proto source files.
Any source file including something not permitted by the DEPS files will fail.

See README.md for a detailed description of the DEPS format.
"""

import concurrent.futures
import errno
import multiprocessing
import os
import optparse
import re
import sys

import proto_checker
import cpp_checker
import java_checker
import results

from builddeps import DepsBuilder, DepsBuilderError, NormalizePath
from rules import Rule, Rules  # noqa: F401

# Trees with fewer source files than this are checked in this process:
# starting worker processes would cost more than it saves. On Linux they pay
# off from about 1200 files; the higher limit allows for slower process
# creation on Windows and macOS.
_PARALLEL_FILE_THRESHOLD = 4000
# Upper bound on the number of worker processes.
_MAX_WORKERS = 32

# (DepsChecker, checkers) of a worker process, set by _InitWorker().
_WORKER_STATE = None


def _NumWorkers():
  """Returns the number of worker processes to use: one per CPU, capped."""
  return min(_MAX_WORKERS, os.cpu_count() or 1)


def _CheckDirFiles(rules_obj, file_paths, checkers, skip_tests):
  """Checks relevant source files in one directory and yields DependeeStatus."""
  for full_name in file_paths:
    if skip_tests and _IsTestFile(os.path.basename(full_name)):
      continue
    checker = checkers.get(os.path.splitext(full_name)[1])
    if checker is None:
      continue
    file_status = checker.CheckFile(rules_obj, full_name)
    if file_status.HasViolations():
      yield file_status


def _InitWorker(checker_kwargs):
  """Gives a worker process its own DepsChecker and checkers.

  A DepsChecker is cheap to create and derives the rules of each directory on
  demand.
  """
  global _WORKER_STATE
  deps_checker = DepsChecker(**checker_kwargs)
  _WORKER_STATE = (deps_checker, deps_checker._CreateCheckers())


def _CheckChunkWorker(dir_paths):
  """Checks the files directly inside each of |dir_paths|, in a worker.

  Returns [(file path, [(include path, violated Rule), ...]), ...] for the
  files with violations, in walk order. Plain tuples are returned rather than
  DependeeStatus objects because those reference the directory's Rules, which
  would drag every inherited rule into the pickled result; the parent process
  looks the Rules up again.
  """
  deps_checker, checkers = _WORKER_STATE
  violations = []
  for dir_path in dir_paths:
    rules_obj = deps_checker.GetDirectoryRules(dir_path)
    if not rules_obj:
      continue  # Handle the 'skip_child_includes' case.
    try:
      file_paths, _ = deps_checker._ScanDir(dir_path)
    except (FileNotFoundError, NotADirectoryError):
      continue  # Tracked by git, but not a directory in the working tree.
    for file_status in _CheckDirFiles(
      rules_obj, file_paths, checkers, deps_checker._skip_tests
    ):
      violations.append(
        (
          file_status.dependee_path,
          [(v.include_path, v.violated_rule) for v in file_status.violations],
        )
      )
  return violations


def _IsTestFile(filename):
  """Does a rudimentary check to try to skip test files; this could be
  improved but is good enough for now.
  """
  return re.match(r'(test|mock|dummy)_.*|.*_[a-z]*test\.(cc|mm|java)', filename)


class DepsChecker(DepsBuilder):
  """Parses include_rules from DEPS files and verifies files in the
  source tree against them.
  """

  _SOURCE_EXTENSIONS = tuple(
    cpp_checker.CppChecker.EXTENSIONS
    + java_checker.JavaChecker.EXTENSIONS
    + proto_checker.ProtoChecker.EXTENSIONS
  )

  def __init__(
    self,
    base_directory=None,
    extra_repos=[],
    verbose=False,
    being_tested=False,
    ignore_temp_rules=False,
    skip_tests=False,
    resolve_dotdot=True,
  ):
    """Creates a new DepsChecker.

    Args:
      base_directory: OS-compatible path to root of checkout, e.g. C:\\chr\\src.
      verbose: Set to true for debug output.
      being_tested: Set to true to ignore the DEPS file at
                    buildtools/checkdeps/DEPS.
      ignore_temp_rules: Ignore rules that start with Rule.TEMP_ALLOW ("!").
    """
    DepsBuilder.__init__(
      self,
      base_directory,
      extra_repos,
      verbose,
      being_tested,
      ignore_temp_rules,
    )

    self._skip_tests = skip_tests
    self._resolve_dotdot = resolve_dotdot
    self.results_formatter = results.NormalResultsFormatter(verbose)

  def Report(self):
    """Prints a report of results, and returns an exit code for the process."""
    if self.results_formatter.GetResults():
      self.results_formatter.PrintResults()
      return 1
    print('\nSUCCESS\n')
    return 0

  def _CreateCheckers(self):
    """Returns the checker to use for each source file extension."""
    java = java_checker.JavaChecker(self.base_directory, self.verbose)
    cpp = cpp_checker.CppChecker(
      self.verbose, self._resolve_dotdot, self.base_directory
    )
    proto = proto_checker.ProtoChecker(
      self.verbose, self._resolve_dotdot, self.base_directory
    )
    return dict(
      (extension, checker)
      for checker in [java, cpp, proto]
      for extension in checker.EXTENSIONS
    )

  def CheckDirectory(self, start_dir):
    """Checks all relevant source files in the specified directory and
    its subdirectories for compliance with DEPS rules throughout the
    tree (starting at |self.base_directory|).  |start_dir| must be a
    subdirectory of |self.base_directory|.

    On completion, self.results_formatter has the results of
    processing, and calling Report() will print a report of results.
    """
    start_dir = os.path.normpath(os.path.join(self.base_directory, start_dir))
    # Fail the same way with and without workers. A worker skips a tracked
    # directory that is gone from the working tree, as the serial walk never
    # lists one, but that must not turn a missing start directory into a
    # successful check of nothing.
    if not os.path.isdir(start_dir):
      raise NotADirectoryError(
        errno.ENOTDIR, 'Directory to check is not a directory', start_dir
      )

    self._EnsureGitSourceDirectories()
    start_norm = NormalizePath(start_dir)

    # Large trees are checked in worker processes, which need the git
    # directory list to split up the work. --verbose output would interleave
    # across processes, so it stays serial, as does a single-CPU machine,
    # which would only pay for the workers.
    dirs = []
    if (
      not self.verbose
      and self.is_git
      and _NumWorkers() > 1
      and start_norm in self._git_source_directories
    ):
      start_local, _ = self._git_source_directories[start_norm]
      prefix = start_norm.rstrip('/') + '/'
      # The local paths in the git directory list are below
      # self.base_directory, which is lower-cased on Windows. Spell the
      # directories like the serial walk does instead: below |start_dir| as
      # the caller wrote it.
      dirs = [
        (start_dir + dir_local[len(start_local) :], count)
        for dir_norm, (dir_local, count) in self._git_source_directories.items()
        if dir_norm == start_norm or dir_norm.startswith(prefix)
      ]

    if sum(count for _, count in dirs) < _PARALLEL_FILE_THRESHOLD:
      checkers = self._CreateCheckers()
      for rules_obj, file_paths in self.GetAllRulesAndFiles(start_dir):
        for file_status in _CheckDirFiles(
          rules_obj, file_paths, checkers, self._skip_tests
        ):
          self.results_formatter.AddError(file_status)
      return

    self._CheckDirectoriesParallel(dirs)

  def _CheckDirectoriesParallel(self, dirs):
    """Checks the files directly inside each of |dirs| in worker processes.

    |dirs| are (local path, number of source files) tuples of git-tracked
    directories. Violations are reported in the order in which the serial
    walk would find them.
    """
    # Comparing path components (rather than whole strings, where '-' sorts
    # before '/') gives the order of the serial walk: a directory comes before
    # its subdirectories, and siblings are ordered by name.
    dirs.sort(key=lambda entry: entry[0].split(os.sep))

    # Split the list into consecutive chunks of about equal weight, roughly
    # four per worker so that chunks which take longer than their weight
    # suggests even out. A directory weighs its number of source files, plus
    # one for listing it.
    num_workers = _NumWorkers()
    total_weight = sum(count + 1 for _, count in dirs)
    chunk_weight = total_weight // (num_workers * 4) + 1
    chunks = [[]]
    weight = 0
    for dir_path, count in dirs:
      if weight >= chunk_weight:
        chunks.append([])
        weight = 0
      chunks[-1].append(dir_path)
      weight += count + 1

    # Each worker creates a DepsChecker configured like this one.
    checker_kwargs = dict(
      base_directory=self.base_directory,
      extra_repos=self.extra_repos,
      being_tested=self._under_test,
      ignore_temp_rules=self._ignore_temp_rules,
      skip_tests=self._skip_tests,
      resolve_dotdot=self._resolve_dotdot,
    )
    # Callers such as PRESUBMIT.py import checkdeps by temporarily adding its
    # directory to sys.path and restoring sys.path right after. Put the
    # directory back while spawning workers so they can import checkdeps too.
    checkdeps_dir = os.path.dirname(os.path.abspath(__file__))
    restore_sys_path = checkdeps_dir not in sys.path
    if restore_sys_path:
      sys.path.insert(0, checkdeps_dir)
    # Workers inherit stdout and stderr. Flush first so that nothing printed
    # so far is reordered after their output.
    sys.stdout.flush()
    sys.stderr.flush()
    try:
      with concurrent.futures.ProcessPoolExecutor(
        max_workers=min(num_workers, len(chunks)),
        # Spawn rather than fork on every platform: fork does not exist on
        # Windows and is unsafe on macOS, and on Linux it saves little.
        mp_context=multiprocessing.get_context('spawn'),
        initializer=_InitWorker,
        initargs=(checker_kwargs,),
      ) as pool:
        # map() yields the results in chunk order, whichever worker finishes
        # first, so the output order does not depend on timing.
        for violations in pool.map(_CheckChunkWorker, chunks):
          for file_path, file_violations in violations:
            rules_obj = self.GetDirectoryRules(os.path.dirname(file_path))
            file_status = results.DependeeStatus(file_path)
            for include_path, violated_rule in file_violations:
              file_status.AddViolation(
                results.DependencyViolation(
                  include_path, violated_rule, rules_obj
                )
              )
            self.results_formatter.AddError(file_status)
    finally:
      if restore_sys_path:
        sys.path.remove(checkdeps_dir)

  def CheckIncludesAndImports(self, added_lines, checker):
    """Check new import/#include statements added in the change
    being presubmit checked.

    Args:
      added_lines: ((file_path, (changed_line, changed_line, ...), ...)
      checker: CppChecker/JavaChecker/ProtoChecker checker instance

    Return:
      A list of tuples, (bad_file_path, rule_type, rule_description)
      where rule_type is one of Rule.DISALLOW or Rule.TEMP_ALLOW and
      rule_description is human-readable. Empty if no problems.
    """
    problems = []
    for file_path, changed_lines in added_lines:
      if not checker.ShouldCheck(file_path):
        continue
      rules_for_file = self.GetDirectoryRules(os.path.dirname(file_path))
      if not rules_for_file:
        continue
      for line in changed_lines:
        is_include, violation = checker.CheckLine(
          rules_for_file, line, file_path, True
        )
        if not violation:
          continue
        rule_type = violation.violated_rule.allow
        if rule_type == Rule.ALLOW:
          continue
        violation_text = results.NormalResultsFormatter.FormatViolation(
          violation, self.verbose
        )
        problems.append((file_path, rule_type, violation_text))
    return problems

  def CheckAddedCppIncludes(self, added_includes):
    """This is used from PRESUBMIT.py to check new #include statements added in
    the change being presubmit checked.

    Args:
      added_includes: ((file_path, (include_line, include_line, ...), ...)

    Return:
      A list of tuples, (bad_file_path, rule_type, rule_description)
      where rule_type is one of Rule.DISALLOW or Rule.TEMP_ALLOW and
      rule_description is human-readable. Empty if no problems.
    """
    return self.CheckIncludesAndImports(
      added_includes,
      cpp_checker.CppChecker(
        self.verbose, self._resolve_dotdot, self.base_directory
      ),
    )

  def CheckAddedJavaImports(
    self, added_imports, allow_multiple_definitions=None
  ):
    """This is used from PRESUBMIT.py to check new import statements added in
    the change being presubmit checked.

    Args:
      added_imports: ((file_path, (import_line, import_line, ...), ...)
      allow_multiple_definitions: [file_name, file_name, ...]. List of java
                                  file names allowing multiple definitions in
                                  presubmit check.

    Return:
      A list of tuples, (bad_file_path, rule_type, rule_description)
      where rule_type is one of Rule.DISALLOW or Rule.TEMP_ALLOW and
      rule_description is human-readable. Empty if no problems.
    """
    return self.CheckIncludesAndImports(
      added_imports,
      java_checker.JavaChecker(
        self.base_directory,
        self.verbose,
        added_imports,
        allow_multiple_definitions,
      ),
    )

  def CheckAddedProtoImports(self, added_imports):
    """This is used from PRESUBMIT.py to check new #import statements added in
    the change being presubmit checked.

    Args:
      added_imports : ((file_path, (import_line, import_line, ...), ...)

    Return:
      A list of tuples, (bad_file_path, rule_type, rule_description)
      where rule_type is one of Rule.DISALLOW or Rule.TEMP_ALLOW and
      rule_description is human-readable. Empty if no problems.
    """
    return self.CheckIncludesAndImports(
      added_imports,
      proto_checker.ProtoChecker(
        self.verbose, self._resolve_dotdot, self.base_directory
      ),
    )


def PrintUsage():
  print("""Usage: python checkdeps.py [--root <root>] [tocheck]

  --root ROOT Specifies the repository root. This defaults to "../../.."
              relative to the script file. This will be correct given the
              normal location of the script in "<root>/buildtools/checkdeps".

  --(others)  There are a few lesser-used options; run with --help to show them.

  tocheck  Specifies the directory, relative to root, to check. This defaults
           to "." so it checks everything.

Examples:
  python checkdeps.py
  python checkdeps.py --root c:\\source chrome""")


def main():
  option_parser = optparse.OptionParser()
  option_parser.add_option(
    '',
    '--root',
    default='',
    dest='base_directory',
    help='Specifies the repository root. This defaults '
    'to "../../.." relative to the script file, which '
    'will normally be the repository root.',
  )
  option_parser.add_option(
    '',
    '--extra-repos',
    action='append',
    dest='extra_repos',
    default=[],
    help='Specifies extra repositories relative to root repository.',
  )
  option_parser.add_option(
    '',
    '--ignore-temp-rules',
    action='store_true',
    dest='ignore_temp_rules',
    default=False,
    help='Ignore !-prefixed (temporary) rules.',
  )
  option_parser.add_option(
    '',
    '--generate-temp-rules',
    action='store_true',
    dest='generate_temp_rules',
    default=False,
    help='Print rules to temporarily allow files that fail '
    'dependency checking.',
  )
  option_parser.add_option(
    '',
    '--count-violations',
    action='store_true',
    dest='count_violations',
    default=False,
    help='Count #includes in violation of intended rules.',
  )
  option_parser.add_option(
    '',
    '--skip-tests',
    action='store_true',
    dest='skip_tests',
    default=False,
    help='Skip checking test files (best effort).',
  )
  option_parser.add_option(
    '-s',
    '--suppress-syntax-warnings',
    action='store_true',
    dest='suppress_syntax_warnings',
    default=False,
    help='Deprecated no-op; SyntaxWarnings are now treated as errors.',
  )
  option_parser.add_option(
    '-v',
    '--verbose',
    action='store_true',
    default=False,
    help='Print debug logging',
  )
  option_parser.add_option('', '--json', help='Path to JSON output file')
  option_parser.add_option(
    '',
    '--no-resolve-dotdot',
    action='store_false',
    dest='resolve_dotdot',
    default=True,
    help='resolve leading ../ in include directive paths relative '
    'to the file perfoming the inclusion.',
  )

  options, args = option_parser.parse_args()

  try:
    deps_checker = DepsChecker(
      options.base_directory,
      extra_repos=options.extra_repos,
      verbose=options.verbose,
      ignore_temp_rules=options.ignore_temp_rules,
      skip_tests=options.skip_tests,
      resolve_dotdot=options.resolve_dotdot,
    )
  except DepsBuilderError as e:
    # The root DEPS file is read here, the others in CheckDirectory() below.
    print('Error:', e)
    return 1
  base_directory = deps_checker.base_directory  # Default if needed, normalized

  # Figure out which directory we have to check.
  start_dir = base_directory
  if len(args) == 1:
    # Directory specified. Start here. It's supposed to be relative to the
    # base directory.
    start_dir = os.path.abspath(os.path.join(base_directory, args[0]))
  elif len(args) >= 2 or (
    options.generate_temp_rules and options.count_violations
  ):
    # More than one argument, or incompatible flags, we don't handle this.
    PrintUsage()
    return 1

  if not start_dir.startswith(deps_checker.base_directory):
    print('Directory to check must be a subdirectory of the base directory,')
    print('but %s is not a subdirectory of %s' % (start_dir, base_directory))
    return 1

  if not os.path.isdir(start_dir):
    print('Directory to check does not exist or is not a directory:', start_dir)
    return 1

  print('Using base directory:', base_directory)
  print('Checking:', start_dir)

  if options.generate_temp_rules:
    deps_checker.results_formatter = results.TemporaryRulesFormatter()
  elif options.count_violations:
    deps_checker.results_formatter = results.CountViolationsFormatter()

  if options.json:
    deps_checker.results_formatter = results.JSONResultsFormatter(
      options.json, deps_checker.results_formatter
    )

  try:
    deps_checker.CheckDirectory(start_dir)
  except DepsBuilderError as e:
    # Raised by whichever process hit the DEPS file; report it once here.
    print('Error:', e)
    return 1
  return deps_checker.Report()


if '__main__' == __name__:
  sys.exit(main())
