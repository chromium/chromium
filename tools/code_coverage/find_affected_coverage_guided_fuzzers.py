#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import concurrent.futures
import itertools
import json
import logging
import math
import os
import re
import subprocess
import sys
import threading
import time
from typing import Dict, List, NamedTuple, Optional, Set, Tuple
import urllib.error
import urllib.parse
import urllib.request

script_dir = os.path.dirname(os.path.realpath(__file__))
chromium_src_dir = os.path.dirname(os.path.dirname(script_dir))

# TODO: Support Centipede fuzzers too.
# https://buganizer.corp.google.com/issues/522382682

COVERAGE_API_URL = 'https://analysis.chromium.org/coverage/p/chromium/file'
COVERAGE_DIR_API_URL = 'https://analysis.chromium.org/coverage/p/chromium/dir'
MAX_FINDIT_API_RETRIES = 3
FINDIT_API_TIMEOUT = 10.0
# Cap concurrent Findit requests across all files so we don't overload it.
MAX_CONCURRENT_FINDIT_REQUESTS = 32
_findit_request_semaphore = threading.BoundedSemaphore(
  MAX_CONCURRENT_FINDIT_REQUESTS
)

# Matches a unified diff hunk header: '@@ -start,count +start,count @@' for the
# old and new file, with ',count' left out when it's 1, e.g. '@@ -12,3 +14 @@'.
HUNK_HEADER_RE = re.compile(rb'^@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@', re.M)

# Fuzz targets that depend on this launch a full browser in-process.
IN_PROCESS_FUZZER_RUNNER = '//chrome/test/fuzzing:in_process_fuzzer_runner'


class ChangedLines(NamedTuple):
  """The lines a CL changes in a file, by their line numbers before the CL."""

  # Lines the CL modifies or deletes.
  modified: Set[int]
  # For each pure insertion, the line it follows or 0 if it's at the top of the
  # file. The inserted lines aren't in any coverage report, so an insertion can
  # only be located by the lines around it.
  insertions: Set[int]


class DiffHunk(NamedTuple):
  """Lines that differ between two versions of a file, as in a unified diff's
  '@@ -old_start,old_count +new_start,new_count @@' header.
  """

  old_start: int
  # 0 for a hunk that only adds lines. old_start is then the line they follow,
  # or 0 if they're at the top of the file.
  old_count: int
  new_count: int


class FinditCoverage(NamedTuple):
  """Fuzzing coverage of a file for one fuzzer or all fuzzers combined."""

  # The commit the report was generated at.
  revision: str
  # 1-based line numbers with executable code (hit count >= 0), excluding
  # non-executable lines such as blank lines, comments, preprocessor directives,
  # and code that isn't compiled.
  executable_lines: Set[int]
  # Hit count of each line executed at least once, by 1-based line number.
  covered_lines: Dict[int, int]


def run_gn_command(args: List[str]) -> List[str]:
  """Runs a gn command and returns stdout lines as a list."""
  try:
    command = ['gn'] + args
    logging.debug('Running command: %s', ' '.join(command))
    # Explicitly pass os.environ to ensure that GN inherits crucial environment
    # variables set by swarming bots or the local environment (e.g., PATH,
    # DEPOT_TOOLS_PATH, toolchain paths, and RBE/Reclient variables). GN cannot
    # locate compilers, SDKs, or tools without these environment variables.
    result = subprocess.run(
      command,
      cwd=chromium_src_dir,
      capture_output=True,
      text=True,
      check=True,
      env=os.environ,
    )
    return [line.strip() for line in result.stdout.splitlines() if line.strip()]
  except subprocess.CalledProcessError as e:
    logging.error(
      'Error running gn command: %s\nStdout: %s\nStderr: %s',
      e,
      e.stdout,
      e.stderr,
    )
    raise
  except FileNotFoundError:
    logging.error(
      '\'gn\' command not found. Ensure depot_tools is in your PATH.'
    )
    raise


def _find_executable_reverse_deps(out_dir: str, target: str) -> List[str]:
  """Finds executable targets in out_dir that depend on target."""
  args = [
    'refs',
    out_dir,
    target,
    '--all',
    '--type=executable',
    '--as=label',
    '-q',
  ]
  return run_gn_command(args)


def find_all_fuzzer_targets(out_dir: str) -> List[str]:
  """Finds all fuzz targets which are executable that depend on
  :fuzzing_engine.
  """
  logging.info('Finding all fuzzer targets in %s...', out_dir)
  return _find_executable_reverse_deps(
    out_dir, '//testing/libfuzzer:fuzzing_engine'
  )


def find_in_process_fuzzers(out_dir: str) -> Set[str]:
  """Finds fuzz targets in out_dir that depend on IN_PROCESS_FUZZER_RUNNER."""
  logging.info('Finding in-process fuzzers in %s...', out_dir)
  # TODO(crbug.com/599857822): Also find BrowserFuzzTests such as
  # SafeXmlParserFixture. They launch a full browser too, but don't depend on
  # IN_PROCESS_FUZZER_RUNNER.
  in_process_fuzzers = set(
    _find_executable_reverse_deps(out_dir, IN_PROCESS_FUZZER_RUNNER)
  )
  if not in_process_fuzzers:
    # The runner target only exists on non-Android builds whose fuzzing engine
    # supports a custom main. On other builds, or if it's renamed, gn refs -q
    # prints nothing and doesn't fail.
    logging.warning(
      'No in-process fuzzers found in %s. Is %s missing from that build?',
      out_dir,
      IN_PROCESS_FUZZER_RUNNER,
    )
  return in_process_fuzzers


def find_reverse_deps(out_dir: str, gn_file_path: str) -> Set[str]:
  """Finds all targets that depend on the given GN file path."""
  logging.debug('Finding reverse dependencies for %s...', gn_file_path)
  args = ['refs', out_dir, '--all', '--as=label', '-q', gn_file_path]
  return set(run_gn_command(args))


def get_modified_files(revision: str) -> List[str]:
  """Detects C/C++ files modified by the given commit."""
  # Diff against the commit's own parent rather than HEAD~: bot_update
  # soft-resets the CL, with any unlanded CLs it's stacked on, onto a main
  # commit, so HEAD~ would also pick up those CLs and the last main commit.
  logging.info('Detecting files modified by %s...', revision)
  command = [
    'git',
    'diff',
    '--name-only',
    '--diff-filter=d',
    '-z',
    f'{revision}~',
    revision,
  ]
  result = subprocess.run(
    command, cwd=chromium_src_dir, capture_output=True, text=True, check=True
  )
  return [
    f
    for f in result.stdout.split('\0')
    if f.endswith(('.cc', '.cpp', '.c', '.h', '.m', '.mm'))
  ]


def get_diff_hunks(
  cl_revision: str, new_revision: str, file_path: str
) -> List[DiffHunk]:
  """Returns the hunks of file_path's diff from cl_revision's parent to
  new_revision, in file order. Raises if git fails, e.g. on a revision that
  isn't fetched, rather than returning no hunks as if the file were unchanged.
  """
  # git diff-tree, unlike git diff, ignores diff settings from git config that
  # would break the parsing, e.g. color.ui adds color codes to the '@@' lines
  # and diff.interHunkContext merges nearby hunks. With --text, git prints
  # hunks even for a file it thinks is binary, e.g. one with a NUL byte. We
  # don't decode the output since the changed lines may not be valid UTF-8.
  diff = subprocess.run(
    [
      'git',
      'diff-tree',
      '-U0',
      '--text',
      f'{cl_revision}~',
      new_revision,
      '--',
      file_path,
    ],
    cwd=chromium_src_dir,
    capture_output=True,
    check=True,
  ).stdout
  return [
    DiffHunk(
      old_start=int(match[1]),
      old_count=int(match[2] or 1),
      new_count=int(match[3] or 1),
    )
    for match in HUNK_HEADER_RE.finditer(diff)
  ]


def get_parent_lines_changed_by_cl(
  cl_revision: str, file_path: str
) -> ChangedLines:
  """Returns the lines of file_path that cl_revision changes, with the line
  numbers the file had before cl_revision.
  """
  changes = ChangedLines(modified=set(), insertions=set())
  for hunk in get_diff_hunks(cl_revision, cl_revision, file_path):
    if hunk.old_count == 0:
      changes.insertions.add(hunk.old_start)
    else:
      changes.modified.update(
        range(hunk.old_start, hunk.old_start + hunk.old_count)
      )
  return changes


def map_old_line_to_new(hunks: List[DiffHunk], line: int) -> Optional[int]:
  """Finds where a line of a diff's old version is in its new version.

  Args:
    hunks: The diff's hunks from get_diff_hunks(), e.g. from the CL's parent
      to a coverage report's commit.
    line: The line's number in the old version, counting from 1.

  Returns:
    Its number in the new version, or None if the diff modifies or deletes
    it, e.g. because another CL changed it between the two commits.
  """
  offset = 0
  for hunk in hunks:
    if hunk.old_start <= line < hunk.old_start + hunk.old_count:
      return None
    if hunk.old_start >= line:
      # This hunk and the ones after it are below the line.
      break
    # A hunk above the line shifts it by the lines it adds or removes.
    offset += hunk.new_count - hunk.old_count
  return line + offset


def map_changed_lines_to_report_lines(
  changed_lines: ChangedLines,
  cl_revision: str,
  coverage_report: FinditCoverage,
  file_path: str,
) -> Set[int]:
  """Maps the CL's changed lines to line numbers in the coverage report.

  Modified lines map directly to their line numbers in the report (lines that
  also changed between the report and the CL's parent are skipped).

  Pure insertions have no lines of their own in the report, so we search upward
  and downward from each insertion for the nearest executable line in each
  direction, skipping non-executable lines (such as blank lines, comments,
  preprocessor directives, and code that isn't compiled) and lines changed since
  the report.

  The search also walks out of uncompiled '#if' blocks, so an insertion inside
  one can match the code around it (possibly in a neighboring function) and run
  extra fuzzers. We accept that over missing the fuzzers for an insertion
  between two such blocks.

  Args:
    changed_lines: Changed lines in the CL's parent.
    cl_revision: The CL's commit.
    coverage_report: The coverage report to map the lines to.
    file_path: Repo-relative path of the file.

  Returns:
    1-based line numbers to look up in the coverage report.

  Raises:
    subprocess.CalledProcessError: If git fails (for example, when the
      checkout is missing the coverage report's commit).
  """
  hunks = get_diff_hunks(cl_revision, coverage_report.revision, file_path)
  report_lines = {
    map_old_line_to_new(hunks, line) for line in changed_lines.modified
  }
  report_lines.discard(None)
  if not coverage_report.executable_lines:
    # The report has no executable lines for insertions to map to.
    return report_lines
  last_executable_line = max(coverage_report.executable_lines)

  def find_executable_line_above(start_line: int) -> Optional[int]:
    for cl_parent_line in range(start_line, 0, -1):
      report_line = map_old_line_to_new(hunks, cl_parent_line)
      if report_line is None:
        continue
      if report_line in coverage_report.executable_lines:
        return report_line
    return None

  def find_executable_line_below(start_line: int) -> Optional[int]:
    for cl_parent_line in itertools.count(start_line):
      report_line = map_old_line_to_new(hunks, cl_parent_line)
      if report_line is None:
        continue
      if report_line in coverage_report.executable_lines:
        return report_line
      if report_line > last_executable_line:
        # No executable lines remain below this point.
        return None
    return None

  for insertion in changed_lines.insertions:
    above = find_executable_line_above(insertion)
    below = find_executable_line_below(insertion + 1)
    if above is not None:
      report_lines.add(above)
    if below is not None:
      report_lines.add(below)
  return report_lines


def findit_fuzzer_name(fuzzer: Optional[str]) -> str:
  """Returns the Findit coverage name for a fuzzer's GN label.

  Findit looks up coverage by executable name. That is the target name after
  ':', with any trailing '__generate' stripped for FUZZ_TEST wrappers (see
  //testing/test.gni). For None, returns 'any', Findit's name for the coverage
  of all fuzzers combined.
  """
  if fuzzer is None:
    return 'any'
  return fuzzer.rsplit(':', 1)[-1].removesuffix('__generate')


def find_affected_fuzzers_for_file(
  file_path: str, out_dir: str, eligible_fuzzers: Set[str], revision: str
) -> Tuple[str, Dict[str, Set[int]]]:
  """Finds fuzzers whose Findit coverage report covers at least one line
  changed by revision in file_path.

  Starts from the fuzzers in eligible_fuzzers that depend on file_path. Drops
  all of them if Findit's aggregated report has no data for the file (e.g. a
  new file) or shows no changed line executed; otherwise keeps each fuzzer whose
  own report at the same commit covers a changed line.

  Args:
    file_path: Repo-relative path of the modified source file.
    out_dir: Build directory to query GN reverse dependencies from.
    eligible_fuzzers: GN labels of the fuzzer executables in out_dir that may
      be picked.
    revision: The CL's commit.

  Returns:
    A (gn_path, fuzzers) pair. gn_path is file_path as a source-absolute path
    (e.g. '//base/foo.cc'). fuzzers maps the GN label of each fuzzer that
    covers a changed line to the changed lines it covers, as line numbers in
    the coverage report.

  Raises:
    subprocess.CalledProcessError: If git fails (for example, when the
      checkout is missing the coverage report's commit).
  """
  rel_path = file_path.replace(os.sep, '/')
  # Prefix with '//' so the file path is formatted as a GN label, which is what
  # both the reverse-dep query and the fuzzing coverage API expect.
  gn_path = f'//{rel_path}'

  try:
    reverse_deps = find_reverse_deps(out_dir, gn_path)
  except subprocess.CalledProcessError as e:
    logging.warning(
      'Failed to find reverse deps for %s: %s. '
      'Fuzzing coverage for this file will be missing.',
      gn_path,
      e,
    )
    return gn_path, {}

  candidate_fuzzers = reverse_deps & eligible_fuzzers
  if not candidate_fuzzers:
    return gn_path, {}

  # TODO: Include newly added fuzzers as it will not have Findit Fuzzing
  # Coverage API hits.
  # https://buganizer.corp.google.com/issues/561529566

  changed_lines = get_parent_lines_changed_by_cl(revision, rel_path)

  coverage_report = get_findit_coverage(gn_path)
  if coverage_report is None:
    logging.info('No coverage data for %s, dropping its fuzzers.', gn_path)
    return gn_path, {}

  report_lines = map_changed_lines_to_report_lines(
    changed_lines, revision, coverage_report, rel_path
  )
  logging.debug(
    '%s: looking up lines %s of the coverage report at %s.',
    gn_path,
    sorted(report_lines),
    coverage_report.revision,
  )
  if not any(line in coverage_report.covered_lines for line in report_lines):
    logging.info(
      'No fuzzer covers the lines of %s changed by %s.', gn_path, revision
    )
    return gn_path, {}

  def covered_changed_lines(fuzzer: str) -> Set[int]:
    # Request the same revision as the aggregated report so report_lines line
    # numbers match.
    fuzzer_coverage_report = get_findit_coverage(
      gn_path, fuzzer, coverage_report.revision
    )
    if fuzzer_coverage_report is None:
      return set()
    return report_lines & fuzzer_coverage_report.covered_lines.keys()

  logging.info(
    'Fetching Findit coverage of %s for %d candidate fuzzers...',
    gn_path,
    len(candidate_fuzzers),
  )

  start_time = time.monotonic()
  with concurrent.futures.ThreadPoolExecutor(
    max_workers=MAX_CONCURRENT_FINDIT_REQUESTS
  ) as executor:
    futures = {
      fuzzer: executor.submit(covered_changed_lines, fuzzer)
      for fuzzer in candidate_fuzzers
    }
  covering_fuzzers = {
    fuzzer: lines
    for fuzzer, future in futures.items()
    if (lines := future.result())
  }

  logging.info(
    'Fetched Findit coverage of %s for %d candidate fuzzers in %.1fs.',
    gn_path,
    len(candidate_fuzzers),
    time.monotonic() - start_time,
  )

  return gn_path, covering_fuzzers


def get_affected_fuzzers(
  modified_files: List[str],
  out_dir: str,
  eligible_fuzzers: Set[str],
  revision: str,
) -> Dict[str, Set[Tuple[str, int]]]:
  """Maps each fuzzer to the changed lines it covers, as (gn_path,
  report line) pairs.
  """
  affected_map: Dict[str, Set[Tuple[str, int]]] = {}

  with concurrent.futures.ThreadPoolExecutor(max_workers=10) as executor:
    futures = [
      executor.submit(
        find_affected_fuzzers_for_file, f, out_dir, eligible_fuzzers, revision
      )
      for f in modified_files
    ]
    for future in concurrent.futures.as_completed(futures):
      gn_path, affected_fuzzers = future.result()
      logging.info(
        'File "%s" affects %d fuzzers.', gn_path, len(affected_fuzzers)
      )
      for fuzzer, lines in affected_fuzzers.items():
        affected_map.setdefault(fuzzer, set()).update(
          (gn_path, line) for line in lines
        )

  return affected_map


def pick_fuzzers(
  fuzzer_to_changed_lines_map: Dict[str, Set[Tuple[str, int]]],
  fuzzer_to_line_count_map: Dict[str, Optional[int]],
  total_fuzzed_lines: Optional[int],
  max_fuzzers: int,
) -> List[str]:
  """Picks up to `max_fuzzers` fuzzers that best cover the changed lines.

  Picks one fuzzer at a time by TF-IDF: (uncovered changed lines it hits) *
  ln(lines any fuzzer covers / lines this fuzzer covers). The log weight favors
  narrow fuzzers over broad ones (0 if either count is missing).

  Fuzzers with no new lines left lose to any fuzzer that still has some. Once
  the picked fuzzers cover every line the remaining fuzzers cover, we start a
  new round in which those lines count as uncovered again.

  Args:
    fuzzer_to_changed_lines_map: Maps the GN label of each affected fuzzer to
      the changed lines it covers, as (gn_path, report line) pairs.
    fuzzer_to_line_count_map: Maps the GN label of each affected fuzzer to the
      number of lines it covers in Findit's latest report, or None if unknown.
    total_fuzzed_lines: The number of lines all fuzzers combined cover in
      Findit's latest report, or None if unknown.
    max_fuzzers: The maximum number of fuzzers to pick.

  Returns:
    The GN labels of the picked fuzzers, in pick order.
  """
  weights: Dict[str, float] = {}
  for fuzzer in fuzzer_to_changed_lines_map:
    count = fuzzer_to_line_count_map[fuzzer]
    # count and total_fuzzed_lines come from separate Findit reports that can
    # be from different commits, so count can exceed total_fuzzed_lines. Cap it
    # at total_fuzzed_lines so the weight is 0, as for a fuzzer covering every
    # fuzzed line. Otherwise the weight would be negative and rank the fuzzer
    # below fuzzers that cover no new lines.
    weights[fuzzer] = (
      math.log(total_fuzzed_lines / min(count, total_fuzzed_lines))
      if total_fuzzed_lines and count
      else 0.0
    )

  remaining_fuzzers = set(fuzzer_to_changed_lines_map)
  lines_to_cover = set().union(*fuzzer_to_changed_lines_map.values())
  picked_fuzzers: List[str] = []

  def rank(fuzzer: str) -> Tuple[float, int, str]:
    newly_covered_count = len(
      fuzzer_to_changed_lines_map[fuzzer] & lines_to_cover
    )
    return -newly_covered_count * weights[fuzzer], -newly_covered_count, fuzzer

  while remaining_fuzzers and len(picked_fuzzers) < max_fuzzers:
    fuzzer = min(remaining_fuzzers, key=rank)
    remaining_fuzzers.remove(fuzzer)
    newly_covered_lines = fuzzer_to_changed_lines_map[fuzzer] & lines_to_cover
    logging.info(
      'Picked %s, covering %d more changed lines (weight %.2f).',
      fuzzer,
      len(newly_covered_lines),
      weights[fuzzer],
    )
    picked_fuzzers.append(fuzzer)
    lines_to_cover -= newly_covered_lines
    if not lines_to_cover:
      # The picked fuzzers cover every line the remaining fuzzers cover, so
      # start a new round.
      lines_to_cover = set().union(
        *(fuzzer_to_changed_lines_map[f] for f in remaining_fuzzers)
      )
  return picked_fuzzers


def get_findit_covered_line_count(
  fuzzer: Optional[str] = None,
) -> Optional[int]:
  """Returns how many lines a fuzzer covers in Findit's latest report.

  Args:
    fuzzer: GN label of the fuzzer, or None for all fuzzers combined.

  Returns:
    The number of lines, or None if the request fails or the response is
    malformed.
  """
  response = _fetch_findit_json(
    COVERAGE_DIR_API_URL, '//', fuzzer, revision=None
  )
  if response is None:
    return None
  try:
    summaries = response['data']['metadata']['summaries']
    return {s['name']: s['covered'] for s in summaries}['line']
  except (KeyError, TypeError) as e:
    logging.warning(
      'Malformed %s line count response: %r', findit_fuzzer_name(fuzzer), e
    )
    return None


def get_findit_coverage(
  file_path: str,
  fuzzer: Optional[str] = None,
  revision: Optional[str] = None,
) -> Optional[FinditCoverage]:
  """Fetches fuzzing coverage data for a file from the Findit Coverage API.

  Args:
    file_path: Path of the source file.
    fuzzer: GN label of the fuzzer (e.g. '//base:base_json_reader_fuzzer'), or
      None for coverage aggregated across all LibFuzzer/FUZZ_TEST fuzzers.
    revision: Commit of the coverage run to fetch, or None for the latest.

  Returns:
    The file's fuzzing coverage from the requested run. Its covered_lines maps
    only lines executed at least once to their hit counts (unexecuted and
    non-executable lines are omitted, so it is empty when the fuzzer doesn't
    cover the file). None if the coverage can't be fetched, e.g. because
    Findit has no report for the fuzzer, the report doesn't have the file, or
    the request keeps failing.

  Raises:
    AssertionError: if file_path is empty.
  """
  assert file_path, 'file_path must be a non-empty path.'

  gn_path = (
    file_path if file_path.startswith('//') else f'//{file_path.lstrip("/")}'
  )
  response = _fetch_findit_json(COVERAGE_API_URL, gn_path, fuzzer, revision)
  if response is None:
    return None
  try:
    return parse_findit_response(response, gn_path)
  except (KeyError, TypeError, ValueError) as e:
    logging.warning(
      'Malformed %s coverage response for %s: %r',
      findit_fuzzer_name(fuzzer),
      gn_path,
      e,
    )
    return None


def _fetch_findit_json(
  endpoint: str,
  gn_path: str,
  fuzzer: Optional[str],
  revision: Optional[str],
) -> Optional[Dict]:
  """Fetches a JSON response from the Findit Coverage API.

  Args:
    endpoint: COVERAGE_API_URL for a file's line coverage, or
      COVERAGE_DIR_API_URL for a directory's coverage summary.
    gn_path: Source-absolute path of the file or directory, e.g.
      '//base/json/json_reader.cc' or '//'.
    fuzzer: GN label of the fuzzer, or None for the coverage aggregated across
      all LibFuzzer/FUZZ_TEST fuzzers.
    revision: Commit of the coverage run to fetch, or None for the latest.

  Returns:
    The decoded response, or None if the request fails or the response isn't
    JSON.
  """
  fuzzer_name = findit_fuzzer_name(fuzzer)
  # Findit coverage API uses 'fuzz' for Libfuzzer and FUZZ_TEST coverage.
  params_dict = {
    'path': gn_path,
    'platform': 'fuzz',
    'test_suite_type': fuzzer_name,
    'raw': 'true',
  }
  if revision:
    params_dict['revision'] = revision
  params = urllib.parse.urlencode(params_dict)
  url = f'{endpoint}?{params}'

  req = urllib.request.Request(
    url, headers={'User-Agent': 'Chromium-FindAffectedFuzzers/1.0'}
  )

  for attempt in range(MAX_FINDIT_API_RETRIES):
    log_level = logging.WARNING
    try:
      with _findit_request_semaphore:
        with urllib.request.urlopen(req, timeout=FINDIT_API_TIMEOUT) as resp:
          response = json.loads(resp.read().decode('utf-8'))
      return response
    except urllib.error.HTTPError as e:
      # Retry on 429 (rate limit) and on 500, 502, 503 and 504 (transient
      # server errors), except on a 500 for a single fuzzer: Findit answers
      # 500 when it has no report for the fuzzer, which retrying won't fix.
      # TODO(b/571233495): Retry those 500s too once Findit is redeployed and
      # returns 404 for a missing report instead.
      no_report = e.code == 500 and fuzzer_name != 'any'
      should_retry = e.code in (429, 500, 502, 503, 504) and not no_report
      if no_report:
        # Fuzzers sometimes have no reports e.g. for newly added fuzzers
        # or fuzzers tagged no_clusterfuzz.
        log_level = logging.INFO
      error_msg = 'HTTP error %s fetching %s coverage for %s: %s'
      error_args = (e.code, fuzzer_name, gn_path, e.reason)
    except (urllib.error.URLError, TimeoutError) as e:
      should_retry = True
      error_msg = 'Network error fetching %s coverage for %s: %s'
      error_args = (fuzzer_name, gn_path, e)
    except json.JSONDecodeError as e:
      # The request succeeded but the response isn't JSON, e.g. because the API
      # changed and retrying won't help.
      should_retry = False
      error_msg = 'Malformed %s coverage response for %s: %r'
      error_args = (fuzzer_name, gn_path, e)
    except Exception as e:
      should_retry = False
      error_msg = 'Unexpected error fetching %s coverage for %s: %s'
      error_args = (fuzzer_name, gn_path, e)

    if should_retry and attempt < MAX_FINDIT_API_RETRIES - 1:
      time.sleep(1.0 * (attempt + 1))
      continue

    logging.log(log_level, error_msg, *error_args)
    break

  return None


def parse_findit_response(
  response: Dict, file_path: str
) -> Optional[FinditCoverage]:
  """Extracts the coverage of a file from a raw Findit Coverage API response.

  'gitiles_commit.revision' is the commit the report was generated at.
  'data.line_to_data' is a list of [line_number, {'line': str, 'count': int,
  ...}] pairs with each line of the file at the report's revision and its hit
  count.

  Args:
    response: The response to a request for the coverage of file_path.
    file_path: Source-absolute path of the file, e.g.
      '//base/json/json_reader.cc'.

  Returns:
    The coverage or None. If the report doesn't contain the file, Findit
    returns the summary of the root directory, and we return None in this
    case. We also return None if Findit couldn't load the file's content.

  Raises:
    KeyError, TypeError, ValueError: if the response doesn't have the expected
      format.
  """
  if response['path'] != file_path:
    # TODO(crbug.com/578475336): This is a temporary check. We should expect a
    # 404 once Findit returns 404 for files that aren't in the report.
    logging.debug('No coverage for %s: %s', file_path, response['warning'])
    return None

  line_to_data = response['data']['line_to_data']
  if line_to_data is None:
    # Findit couldn't load the file's content from GCS or Gitiles.
    # TODO(crbug.com/578476159): Expect an error instead once Findit returns an
    # error code instead of None line_to_data.
    logging.warning('Findit has no content for %s', file_path)
    return None

  executable_lines: Set[int] = set()
  covered_lines: Dict[int, int] = {}
  for line_number, line_data in line_to_data:
    # The count is -1 for non-executable lines (e.g. comments) and 0 for
    # executable lines that weren't executed.
    if line_data['count'] >= 0:
      executable_lines.add(line_number)
    if line_data['count'] > 0:
      covered_lines[line_number] = line_data['count']

  return FinditCoverage(
    revision=response['gitiles_commit']['revision'],
    executable_lines=executable_lines,
    covered_lines=covered_lines,
  )


def main():
  parser = argparse.ArgumentParser(
    description='Discover affected fuzzer targets.'
  )
  parser.add_argument(
    '-v', '--verbose', action='store_true', help='Verbose logging.'
  )
  parser.add_argument(
    '--out-dir',
    required=True,
    help='Build directory already generated with a fuzzing engine and '
    'sanitizer, e.g. by `tools/mb/mb.py gen -m tryserver.chromium.fuzz '
    '-b linux-x64-libfuzzer-asan-rel-tests <dir>`.',
  )
  parser.add_argument(
    '--revision',
    required=True,
    help='The CL\'s commit. Only files it changes relative to its parent are '
    'considered.',
  )
  parser.add_argument(
    '--max-fuzzers',
    type=int,
    required=True,
    help='Return at most this number of fuzzers to --output-json.',
  )
  parser.add_argument(
    '--output-json',
    required=True,
    help='File to write the GN labels of at most --max-fuzzers '
    'fuzzers to, as {"fuzzers": [label, ...]}. Written whenever the script '
    'exits 0, with {"fuzzers": []} if no fuzzers are found. Always excludes '
    'in-process fuzzers, even when no other fuzzer covers the change.',
  )

  args = parser.parse_args()
  if args.max_fuzzers < 1:
    parser.error('--max-fuzzers must be at least 1.')

  # The fuzz_cq recipe generates --out-dir, passes it to this script and then
  # builds and runs the fuzzers in it. The recipe picks the GN args because they
  # set the fuzzing engine and sanitizer that the fuzzers are built and run
  # with. The GN args also decide which fuzzers exist and which files they
  # depend on, so this script runs gn refs on the same --out-dir to find the
  # relevant fuzzers.
  args_gn = os.path.join(chromium_src_dir, args.out_dir, 'args.gn')
  if not os.path.isfile(args_gn):
    parser.error(f'{args.out_dir} has no args.gn. Generate it first.')
  logging.basicConfig(
    level=logging.DEBUG if args.verbose else logging.INFO,
    format='%(levelname)s: %(message)s',
    stream=sys.stderr,
  )

  # Detect modified files
  modified_files = get_modified_files(args.revision)
  if not modified_files:
    logging.info('No relevant source files modified by %s.', args.revision)
    with open(args.output_json, 'w') as f:
      json.dump({'fuzzers': []}, f, indent=2)
    return 0

  # Get all possible fuzzer targets
  all_fuzzers = find_all_fuzzer_targets(args.out_dir)
  if not all_fuzzers:
    logging.warning(
      'No fuzzer targets found in %s. Was it generated with a fuzzing engine, '
      'e.g. use_libfuzzer = true?',
      args.out_dir,
    )
    return 1

  # Skip in-process fuzzers. Each one launches a full browser, is slow to
  # compile, and needs about 4 GB of memory. Usually the only changed lines it
  # hits run without fuzz input (at browser startup or in harness setup), so it
  # rarely fuzzes the change.
  in_process_fuzzers = find_in_process_fuzzers(args.out_dir)
  logging.info('Skipping %d in-process fuzzers.', len(in_process_fuzzers))
  eligible_fuzzers = set(all_fuzzers) - in_process_fuzzers

  affected_fuzzers_map = get_affected_fuzzers(
    modified_files, args.out_dir, eligible_fuzzers, args.revision
  )

  if len(affected_fuzzers_map) <= args.max_fuzzers:
    # Sort so the output doesn't depend on which file's thread finished first.
    fuzzers = sorted(affected_fuzzers_map)
  else:
    with concurrent.futures.ThreadPoolExecutor(
      max_workers=MAX_CONCURRENT_FINDIT_REQUESTS
    ) as executor:
      total_fuzzed_lines_future = executor.submit(get_findit_covered_line_count)
      fuzzer_to_line_count_map = dict(
        zip(
          affected_fuzzers_map,
          executor.map(get_findit_covered_line_count, affected_fuzzers_map),
        )
      )
    fuzzers = pick_fuzzers(
      affected_fuzzers_map,
      fuzzer_to_line_count_map,
      total_fuzzed_lines_future.result(),
      args.max_fuzzers,
    )
  with open(args.output_json, 'w') as f:
    json.dump({'fuzzers': fuzzers}, f, indent=2)
  return 0


if __name__ == '__main__':
  sys.exit(main())
