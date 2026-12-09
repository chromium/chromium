# Copyright (C) 2011 Google Inc. All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are
# met:
#
#    * Redistributions of source code must retain the above copyright
# notice, this list of conditions and the following disclaimer.
#    * Redistributions in binary form must reproduce the above
# copyright notice, this list of conditions and the following disclaimer
# in the documentation and/or other materials provided with the
# distribution.
#    * Neither the name of Google Inc. nor the names of its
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

from collections import defaultdict, namedtuple

from blinkpy.common.net.rpc import Build
from blinkpy.common.net.web_test_results import WebTestResults
from blinkpy.common.net.results_fetcher import TestResultsFetcher

BuilderStep = namedtuple('BuilderStep', ['build', 'step_name'])


# TODO(qyearsley): To be consistent with other fake ("mock") classes, this
# could be changed so it's not a subclass of TestResultsFetcher.
class MockTestResultsFetcher(TestResultsFetcher):
    def __init__(self, web, luci_auth):
        super().__init__(web, luci_auth)
        self._canned_results = {}
        self._exonerated_tests_by_step = defaultdict(set)
        self.fetched_builds = []

    def set_results(self, build, results, step_name=None):
        step_name = step_name or results.step_name()
        step = BuilderStep(build=build, step_name=step_name)
        self._canned_results[step] = results
        if not results.build:
            results.build = build

    def gather_results(
        self,
        build: Build,
        step_name: str,
        exclude_exonerated: bool = False,
        only_unexpected: bool = True,
    ) -> WebTestResults:
        step = BuilderStep(build=build, step_name=step_name)
        self.fetched_builds.append(step)
        empty_results = WebTestResults([], build=build, step_name=step_name)
        results = self._canned_results.get(step, empty_results)
        exonerated_tests = self._exonerated_tests_by_step[step]
        if not exclude_exonerated or not exonerated_tests:
            return results
        return WebTestResults(
            [
                result
                for result in results
                if result.test_name() not in exonerated_tests
            ],
            chromium_revision=results._chromium_revision,
            step_name=results.step_name(),
            incomplete_reason=results.incomplete_reason,
            build=results.build,
        )

    def set_exonerated_tests(self, build, step_name, tests):
        step = BuilderStep(build=build, step_name=step_name)
        self._exonerated_tests_by_step[step].update(tests)
