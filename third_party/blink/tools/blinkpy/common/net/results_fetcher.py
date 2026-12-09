# Copyright (c) 2009, Google Inc. All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are
# met:
#
#     * Redistributions of source code must retain the above copyright
# notice, this list of conditions and the following disclaimer.
#     * Redistributions in binary form must reproduce the above
# copyright notice, this list of conditions and the following disclaimer
# in the documentation and/or other materials provided with the
# distribution.
#     * Neither the name of Google Inc. nor the names of its
# contributors may be used to endorse or promote products derived from
# this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
# LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
# A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
# OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
# LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
# OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

import collections
import logging
import re
from typing import Sequence

from blinkpy.common.memoized import memoized
from blinkpy.common.net.luci_auth import LuciAuth
from blinkpy.common.net.rpc import Build, ResultDBClient
from blinkpy.common.net.web_test_results import WebTestResults
from blinkpy.common.system.filesystem import FileSystem  # noqa: F401
from blinkpy.web_tests.builder_list import BuilderList  # noqa: F401

_log = logging.getLogger(__name__)


class TestResultsFetcher:
    """This class represents an interface to test results for particular builds.

    Web test results and artifacts are fetched from ResultDB.
    """

    # Matches either:
    # ://\:blink_web_tests!webtest::accessibility#option-removed-from-shadow-dom-crash.html
    # ninja://:blink_web_tests/accessibility/option-removed-from-shadow-dom-crash.html
    _test_id_pattern = re.compile(
        r'(ninja)?://\S+_(web_tests|wpt(|_\w+))(/|\S+::)(?P<name>\S+)'
    )

    def __init__(self, web, luci_auth):
        self.web = web
        self._resultdb_client = ResultDBClient(web, luci_auth)

    @classmethod
    def from_host(cls, host):
        return cls(host.web, LuciAuth(host))

    @memoized
    def gather_results(
        self,
        build: Build,
        suite: str,
        exclude_exonerated: bool = False,
        only_unexpected: bool = True,
    ) -> WebTestResults:
        """Gather all web test results on a given build step from ResultDB."""
        assert build.build_id, f'{build} must set a build ID'
        assert not suite.endswith('(with patch)'), suite
        test_result_predicate = {
            # TODO(crbug.com/1428727): Using `read_mask` with
            # `VARIANTS_WITH_ONLY_UNEXPECTED_RESULTS` throws an internal server
            # error. Use `VARIANTS_WITH_UNEXPECTED_RESULTS` for now and filter
            # results client-side.
            'expectancy': 'VARIANTS_WITH_UNEXPECTED_RESULTS',
            'excludeExonerated': exclude_exonerated,
            'variant': {
                'contains': {
                    'def': {
                        'test_suite': suite,
                    },
                },
            },
        }
        read_mask = ['name', 'testId', 'tags', 'status', 'expected']
        test_results = self._resultdb_client.query_test_results(
            [build.build_id], test_result_predicate, read_mask
        )
        test_results_by_name = self._group_test_results_by_test_name(
            test_results
        )
        # TODO(crbug.com/1428727): Once the bug is fixed, use `expectancy` to
        # filter results server-side instead.
        if only_unexpected:
            test_results_by_name = {
                test: raw_results
                for test, raw_results in test_results_by_name.items()
                if not any(result.get('expected') for result in raw_results)
            }
        artifacts = self._resultdb_client.query_artifacts(
            [build.build_id],
            {
                'testResultPredicate': test_result_predicate,
                'artifactIdRegexp': 'actual_.*',
            },
        )
        artifacts_by_run = self._group_artifacts_by_test_run(artifacts)
        return WebTestResults.from_rdb_responses(
            test_results_by_name, artifacts_by_run, step_name=suite, build=build
        )

    def _group_test_results_by_test_name(self, test_results):
        test_results_by_name = collections.defaultdict(list)
        for test_result in test_results:
            test_id_match = self._test_id_pattern.fullmatch(
                test_result['testId']
            )
            if not test_id_match:
                continue
            test_results_by_name[
                test_id_match['name'].replace('#', '/')
            ].append(test_result)
        return test_results_by_name

    def _group_artifacts_by_test_run(self, artifacts):
        test_run_pattern = re.compile(
            r'invocations/[^/\s]+/tests/[^/\s]+/results/[^/\s]+'
        )
        artifacts_by_run = collections.defaultdict(list)
        for artifact in artifacts:
            test_run_match = test_run_pattern.match(artifact['name'])
            if not test_run_match:
                continue
            artifacts_by_run[test_run_match[0]].append(artifact)
        return artifacts_by_run

    def fetch_wpt_report_urls(self, *build_ids):
        """Get a list of URLs pointing to a given build's wptreport artifacts.

        wptreports are a wptrunner log format used to store test results.

        The URLs look like:
            https://results.usercontent.cr.dev/invocations/ \
                task-chromium-swarm.appspot.com-58590ed6228fd611/ \
                artifacts/wpt_reports.json?token=AXsiX2kiOiIxNjQx...

        Arguments:
            build_ids: Build IDs retrieved from Buildbucket.

        Returns:
            A list of URLs. Note that the URLs contain a time-sensitive `token`
            query parameter required for access.
        """
        return self._fetch_artifact_urls(build_ids, r'wpt_reports\.json')

    def fetch_wpt_screenshot_urls(self, *build_ids: str) -> list[str]:
        """Fetch a list of wptscreenshot artifacts.

        See `fetch_wpt_report_urls()` for usage.
        """
        return self._fetch_artifact_urls(build_ids, r'wpt_screenshots\.txt')

    def _fetch_artifact_urls(
        self, build_ids: Sequence[str], id_pattern: str
    ) -> list[str]:
        if not build_ids:
            return []
        artifacts = self._resultdb_client.query_artifacts(
            list(build_ids),
            {
                'followEdges': {
                    'includedInvocations': True,
                },
                'artifactIdRegexp': id_pattern,
            },
        )
        artifacts.sort(key=lambda artifact: artifact['artifactId'])
        return [artifact['fetchUrl'] for artifact in artifacts]


def filter_latest_builds(builds):
    """Filters Build objects to include only the latest for each builder.

    Args:
        builds: A collection of Build objects.

    Returns:
        A list of Build objects; only one Build object per builder name. If
        there are only Builds with no build number, then one is kept; if there
        are Builds with build numbers, then the one with the highest build
        number is kept.
    """
    latest_builds = {}
    for build in builds:
        builder = build.builder_name
        if builder not in latest_builds or (
            build.build_number
            and build.build_number > latest_builds[builder].build_number
        ):
            latest_builds[builder] = build
    return sorted(latest_builds.values())
