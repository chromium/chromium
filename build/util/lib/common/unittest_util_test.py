#!/usr/bin/env python3
# Copyright 2015 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.


import logging
import unittest
import unittest_util


def _StripPre(test):
    return test.replace("PRE_", "")


class FilterTestNamesTest(unittest.TestCase):
    possible_list = [
        "Foo.One",
        "Foo.Two",
        "Foo.Three",
        "Bar.One",
        "Bar.Two",
        "Bar.Three",
        "Quux.One",
        "Quux.Two",
        "Quux.Three",
    ]

    def testMatchAll(self):
        x = unittest_util.FilterTestNames(self.possible_list, "*")
        self.assertEquals(x, self.possible_list)

    def testMatchPartial(self):
        x = unittest_util.FilterTestNames(self.possible_list, "Foo.*")
        self.assertEquals(x, ["Foo.One", "Foo.Two", "Foo.Three"])

    def testMatchFull(self):
        x = unittest_util.FilterTestNames(self.possible_list, "Foo.Two")
        self.assertEquals(x, ["Foo.Two"])

    def testMatchTwo(self):
        x = unittest_util.FilterTestNames(self.possible_list, "Bar.*:Foo.*")
        self.assertEquals(
            x,
            [
                "Bar.One",
                "Bar.Two",
                "Bar.Three",
                "Foo.One",
                "Foo.Two",
                "Foo.Three",
            ],
        )

    def testMatchWithNegative(self):
        x = unittest_util.FilterTestNames(
            self.possible_list, "Bar.*:Foo.*-*.Three"
        )
        self.assertEquals(x, ["Bar.One", "Bar.Two", "Foo.One", "Foo.Two"])

    def testMatchOverlapping(self):
        x = unittest_util.FilterTestNames(self.possible_list, "Bar.*:*.Two")
        self.assertEquals(
            x, ["Bar.One", "Bar.Two", "Bar.Three", "Foo.Two", "Quux.Two"]
        )

    def testMatchWithStrippedName(self):
        possible_list = ["Suite.Test", "Suite.PRE_Test", "Other.Test"]

        x = unittest_util.FilterTestNames(
            possible_list, "Suite.Test", test_name_stripped_func=_StripPre
        )
        self.assertEquals(x, ["Suite.Test", "Suite.PRE_Test"])

        x = unittest_util.FilterTestNames(
            possible_list, "Suite.*", test_name_stripped_func=_StripPre
        )
        self.assertEquals(x, ["Suite.Test", "Suite.PRE_Test"])

        x = unittest_util.FilterTestNames(
            possible_list,
            "-Suite.Test",
            test_name_stripped_func=_StripPre,
        )
        self.assertEquals(x, ["Other.Test"])

    def testMatchWithStrippedNameExplicitPreTest(self):
        possible_list = ["Suite.Test", "Suite.PRE_Test", "Other.Test"]

        x = unittest_util.FilterTestNames(
            possible_list,
            "Suite.PRE_Test",
            test_name_stripped_func=_StripPre,
        )
        self.assertEquals(x, ["Suite.PRE_Test"])

    def testMatchWildcardQuestionAndCharClass(self):
        possible_list = [
            "Foo.Test1",
            "Foo.Test2",
            "Foo.Test3",
            "Foo.Test10",
            "Foo.PRE_Test2",
        ]

        self.assertEqual(
            unittest_util.FilterTestNames(possible_list, "Foo.Test?"),
            ["Foo.Test1", "Foo.Test2", "Foo.Test3"],
        )
        self.assertEqual(
            unittest_util.FilterTestNames(
                possible_list,
                "Foo.Test[12]",
                test_name_stripped_func=_StripPre,
            ),
            ["Foo.Test1", "Foo.Test2", "Foo.PRE_Test2"],
        )

    def testMatchMixedExactAndWildcardNegativeWithStripped(self):
        possible_list = [
            "Suite.PRE_One",
            "Suite.One",
            "Suite.Two",
            "Suite.PRE_Three",
            "Suite.Four",
            "Other.Two",
        ]

        x = unittest_util.FilterTestNames(
            possible_list,
            "Suite.One:Suite.*-Suite.Four:*.Two:Suite.PRE_Three",
            test_name_stripped_func=_StripPre,
        )
        self.assertEqual(x, ["Suite.PRE_One", "Suite.One"])

        y = unittest_util.FilterTestNames(
            possible_list,
            "Suite.One-Suite.One",
            test_name_stripped_func=_StripPre,
        )
        self.assertEqual(y, [])

    def testMatchEdgeCases(self):
        self.assertEqual(
            unittest_util.FilterTestNames(self.possible_list, ""),
            self.possible_list,
        )
        self.assertEqual(
            unittest_util.FilterTestNames(self.possible_list, "-*.Two:*.Three"),
            ["Foo.One", "Bar.One", "Quux.One"],
        )
        self.assertEqual(
            unittest_util.FilterTestNames(
                self.possible_list, "Foo.One-Foo.One"
            ),
            [],
        )
        self.assertEqual(
            unittest_util.FilterTestNames(
                self.possible_list, "Missing.Test:Foo.Two:Foo.One:Foo.Two"
            ),
            ["Foo.Two", "Foo.One"],
        )
        self.assertEqual(
            unittest_util.FilterTestNames(["A.1", "A.1", "A.2"], "A.1:A.*"),
            ["A.1", "A.1", "A.2"],
        )
        self.assertEqual(
            unittest_util.FilterTestNames([], "Foo.*"),
            [],
        )


if __name__ == '__main__':
    logging.getLogger().setLevel(logging.DEBUG)
    unittest.main(verbosity=2)
