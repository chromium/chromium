#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
'''Unit tests for add_exceptions.py.'''

import contextlib
import dataclasses
import io
import os
import pathlib
import subprocess
import sys
import tempfile
import textwrap
import unittest
from unittest import mock

sys.path.insert(0, os.path.abspath(os.path.dirname(__file__)))

import add_exceptions

_PRIVATE_DEP_ERROR = textwrap.dedent('''\
    ERROR at //pkg/pub.h:1:11: Public headers cannot include private dependencies.
    #include "dep/priv.h"
              ^---------
    The public header:
      //pkg/pub.h
    is including a header from private dependency:
      //dep:priv
    Either move the dependency to public_deps, or make this header private.
    Suggestion: Add public_deps = [ "//dep:priv" ] to :tgt (defined at //pkg/BUILD.gn:1)
      (`gn edit "add public_deps //dep:priv" //pkg:tgt`)
    ''')


class ParseErrorBlockTest(unittest.TestCase):
    def test_private_dependency(self):
        self.assertEqual(
            add_exceptions.parse_error_block(_PRIVATE_DEP_ERROR),
            ('//pkg:tgt', '//dep:priv'),
        )

    def test_transitive_dependency(self):
        self.assertEqual(
            add_exceptions.parse_error_block(
                textwrap.dedent('''\
                    ERROR at //m/m.cc:1:1: Can't include this header from here.
                    #include "n/dep.h"
                              ^------
                    The target:
                      //m:inc
                    is including a file from the target:
                      //n:dep

                    It's usually best to depend directly on the destination target.
                    In some cases, the destination target is considered a subcomponent
                    of an intermediate target. In this case, the intermediate target
                    should depend publicly on the destination to forward the ability
                    to include headers.

                    Dependency chain (there may also be others):
                      //m:inc -->
                      //mid:mid --[private]-->
                      //n:dep

                    Suggestion: Add deps = [ "//n:dep" ] to :inc (defined at //m/BUILD.gn:1)
                      (`gn edit "add deps //n:dep" //m:inc`)
                    ''')
            ),
            ('//m:inc', '//n:dep'),
        )

    def test_private_dependency_conditional(self):
        self.assertEqual(
            add_exceptions.parse_error_block(
                textwrap.dedent('''\
                    ERROR at //pkg/cond_pub.h:1:11: Public headers cannot include private dependencies.
                    #include "dep/priv.h"
                              ^---------
                    The public header:
                      //pkg/cond_pub.h
                    is including a header from private dependency:
                      //dep:priv
                    Either move the dependency to public_deps, or make this header private.
                    Suggestion: Under if (enable_cond), add public_deps = [ "//dep:priv" ] to :cond_tgt (defined at //pkg/BUILD.gn:8)
                    ''')
            ),
            ('//pkg:cond_tgt', '//dep:priv'),
        )

    def test_private_header_skips_move_suggestion(self):
        self.assertEqual(
            add_exceptions.parse_error_block(
                textwrap.dedent('''\
                    ERROR at //b/b.cc:1:11: Including a private header.
                    #include "a/foo.h"
                              ^------
                    This file is private to the target //a:included
                    Warning: "//a/foo.h" is in the private API of //a:included
                    Suggestion: Move "foo.h" from `sources` to `public` in :included (defined at //a/BUILD.gn:1)
                      (`gn edit "move sources public foo.h" //a:included`)
                    Suggestion: Add deps = [ "//a:included" ] to :includer (defined at //b/BUILD.gn:1)
                      (`gn edit "add deps //a:included" //b:includer`)
                    ''')
            ),
            ('//b:includer', '//a:included'),
        )

    def test_private_header_conditional_multi_candidate(self):
        self.assertEqual(
            add_exceptions.parse_error_block(
                textwrap.dedent('''\
                    ERROR at //b/sub/b.cc:1:11: Including a private header.
                    #include "a/add_widget.h"
                              ^-------------
                    This file is private to the target //a:hidden
                    Warning: "//a/add_widget.h" is in the private API of //a:hidden
                    Suggestion: Move "add_widget.h" from `sources` to `public` in :hidden (defined at //a/BUILD.gn:6)
                      (`gn edit "move sources public add_widget.h" //a:hidden`)
                    Warning: //a:hidden is exposed via multiple targets
                    Suggestion: Clean up the visibility so that only one of the below targets is visible to //b/sub:includer
                    Warning: //:all depends on //b/sub:includer, so adding this dependency will create a dependency loop:
                      //b/sub:includer ->
                      //:all ->
                      //b/sub:includer
                    Suggestion: Find the part of the dependency chain where there is no #include and remove that dependency.
                    Suggestion: Under if (enable_cond), add one of the following to deps in :includer (defined at //b/sub/BUILD.gn:1):
                    * //:all
                    * //a:pub_alpha
                    * //a:pub_beta
                    ''')
            ),
            ('//b/sub:includer', '//a:hidden'),
        )

    def test_intra_target(self):
        self.assertEqual(
            add_exceptions.parse_error_block(
                textwrap.dedent('''\
                    ERROR at //pkg/intra_pub.h:1:11: Public headers cannot include private headers of the same target.
                    #include "pkg/intra_priv.h"
                              ^---------------
                    The public header:
                      //pkg/intra_pub.h
                    is including a private header of the same target:
                      //pkg/intra_priv.h
                    Either make the included header public, make the includer private,
                    or make a source_set containing public = [private_headers] and add it to public_deps.
                    Warning: "//pkg/intra_priv.h" is in the private API of //pkg:intra
                    Suggestion: Choose one of the following to resolve the intra-target include:
                    * Create a new source_set for "intra_priv.h" and add it to public_deps in //pkg:intra (preferred)
                    * Move "intra_priv.h" from `sources` to `public` in :intra (defined at //pkg/BUILD.gn:17)
                      (`gn edit "move sources public intra_priv.h" //pkg:intra`)
                    * Move "intra_pub.h" from `public` to `sources` in :intra (defined at //pkg/BUILD.gn:17)
                      (`gn edit "move public sources intra_pub.h" //pkg:intra`)
                    ''')
            ),
            ('//pkg:intra', '//pkg:intra'),
        )


@dataclasses.dataclass
class RunResult:
    returncode: int
    stdout: str
    output: str


class MainReadWriteTest(unittest.TestCase):
    def setUp(self):
        td = tempfile.TemporaryDirectory()
        self.addCleanup(td.cleanup)
        self.td = pathlib.Path(td.name)
        self.output_path = self.td / 'strict_deps_failures.gni'
        self.initial_output = textwrap.dedent('''\
            check_includes_strict_exceptions = [
              {
                includer = "//base/*"
              },
              {
                includer = "//z:last"
                included = "//z:dep"
              }
            ]
            ''')
        self.output_path.write_text(self.initial_output)

    def _run_main(self, argv, gn_stdout=''):
        proc = subprocess.CompletedProcess(
            args=['gn'],
            returncode=1 if gn_stdout else 0,
            stdout=gn_stdout,
        )
        stdout = io.StringIO()
        with (
            mock.patch.object(subprocess, 'run', return_value=proc),
            contextlib.redirect_stdout(stdout),
        ):
            rc = add_exceptions.main(argv, self.output_path)
        return RunResult(
            returncode=rc,
            stdout=stdout.getvalue(),
            output=self.output_path.read_text(),
        )

    def test_appends_and_sorts_entries(self):
        res = self._run_main(['-C', 'out/linux-x64'], _PRIVATE_DEP_ERROR)
        self.assertEqual(res.returncode, 2)
        self.assertEqual(
            res.output,
            textwrap.dedent('''\
                check_includes_strict_exceptions = [
                  {
                    includer = "//base/*"
                  },
                  {
                    # Triggered by linux-x64
                    includer = "//pkg:tgt"
                    included = "//dep:priv"
                  },
                  {
                    includer = "//z:last"
                    included = "//z:dep"
                  },
                ]
                '''),
        )

    def test_returns_zero_when_all_checks_pass(self):
        res = self._run_main(['-C', 'out/linux-x64'])
        self.assertEqual(res.returncode, 0)
        self.assertEqual(res.output, self.initial_output)

    def test_dryrun_prints_without_modifying_file(self):
        res = self._run_main(
            ['-C', 'out/linux-x64', '--dryrun'], _PRIVATE_DEP_ERROR
        )
        self.assertEqual(res.returncode, 2)
        self.assertEqual(
            res.stdout,
            'out/linux-x64: Got failures.\n//pkg:tgt => //dep:priv\n',
        )
        self.assertEqual(res.output, self.initial_output)


if __name__ == '__main__':
    unittest.main()
