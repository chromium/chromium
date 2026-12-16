// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use crate::csv_password_parser_rust::field_parser::*;
use rust_gtest_interop::prelude::*;

// Tests that well-formed rows are split into the expected fields, with
// enclosing quotes stripped and quoted separators and line breaks kept as part
// of the field. Port of the `CSVFieldParser.Positive` C++ test.
#[gtest(CSVPasswordParserRustTest, FieldParserPositive)]
fn test_field_parser_positive() {
    struct TestCase<'a> {
        name: &'a str,
        input: &'a [u8],
        expected_fields: &'a [&'a [u8]],
    }
    let just_enough_fields = [b','; MAX_FIELDS - 1];
    let test_cases = [
        TestCase { name: "empty CSV", input: b"", expected_fields: &[b""] },
        TestCase { name: "single field", input: b"foo", expected_fields: &[b"foo"] },
        TestCase { name: "two fields", input: b"foo,bar", expected_fields: &[b"foo", b"bar"] },
        TestCase {
            name: "empty string",
            input: b"foo,,bar",
            expected_fields: &[b"foo", b"", b"bar"],
        },
        TestCase {
            name: "extra spaces",
            input: b" alpha  beta ,  ",
            expected_fields: &[b" alpha  beta ", b"  "],
        },
        TestCase {
            name: "no ASCII printable",
            input: b"\x07\t\x0B\x1F,$\xc2\xa2\xe2\x98\x83\xf0\xa4\xad\xa2",
            expected_fields: &[b"\x07\t\x0B\x1F", b"$\xc2\xa2\xe2\x98\x83\xf0\xa4\xad\xa2"],
        },
        TestCase { name: "escaping", input: b"\"A\",\"B\"", expected_fields: &[b"A", b"B"] },
        TestCase {
            name: "escaped separators",
            input: b"\"A\rB\",\"B\nC\",\"C\r\nD\",\"D\n\",\",\",\",,\",\"\"\"\"",
            expected_fields: &[b"A\rB", b"B\nC", b"C\r\nD", b"D\n", b",", b",,", b"\"\""],
        },
        TestCase {
            name: "quoted field before trailing comma",
            input: b"\"a\",",
            expected_fields: &[b"a", b""],
        },
        TestCase {
            name: "escaped quote before separator",
            input: b"\"a\"\"\",b",
            expected_fields: &[b"a\"\"", b"b"],
        },
        TestCase {
            name: "empty fields",
            input: b",,gamma",
            expected_fields: &[b"", b"", b"gamma"],
        },
        TestCase {
            name: "just enough fields",
            input: &just_enough_fields,
            expected_fields: &[b"".as_slice(); MAX_FIELDS],
        },
    ];
    for test_case in &test_cases {
        let mut parser = CsvFieldParser::new(test_case.input);
        for expected in test_case.expected_fields {
            expect_eq!(parser.next(), Some(Ok(*expected)), "test case: {}", test_case.name);
        }
        expect_eq!(parser.next(), None, "test case: {}", test_case.name);
    }
}

// Tests that malformed rows yield valid fields up to the first malformed one,
// then a `SyntaxError`, and then end the iteration. Port of the
// `CSVFieldParser.Negative` C++ test.
#[gtest(CSVPasswordParserRustTest, FieldParserNegative)]
fn test_field_parser_negative() {
    let too_many_fields = [b','; MAX_FIELDS];
    let test_cases: &[(&str, &[u8], usize)] = &[
        ("unmatched quote, no text", b"\"", 0),
        ("unmatched quote, comma", b"j,\",", 1),
        ("unmatched quotes", b"\"alpha\",\"unmatched", 1),
        ("wrong quotes", b"\"a\"b\"c\",right", 0),
        ("text after closing quote", b"\"a\" ,b", 0),
        ("too many fields", &too_many_fields, MAX_FIELDS),
    ];
    for (name, input, index_of_first_failure) in test_cases {
        let mut parser = CsvFieldParser::new(input);
        for _ in 0..*index_of_first_failure {
            expect_true!(matches!(parser.next(), Some(Ok(_))), "test case: {}", name);
        }
        expect_eq!(parser.next(), Some(Err(SyntaxError)), "test case: {}", name);
        expect_eq!(parser.next(), None, "test case: {}", name);
    }
}

// Tests that `unescape_csv_field` replaces each pair of double quotes with a
// single one, scanning left to right without overlapping pairs.
#[gtest(CSVPasswordParserRustTest, UnescapeCsvField)]
fn test_unescape_csv_field() {
    let test_cases: &[(&[u8], &[u8])] = &[
        (b"", b""),
        (b"abc", b"abc"),
        (b"\"\"", b"\""),
        (b"a\"\"b", b"a\"b"),
        (b"\"\"\"\"", b"\"\""),
        // An odd number of quotes keeps the unpaired one.
        (b"\"", b"\""),
        (b"\"\"\"", b"\"\""),
        (b"a\"b", b"a\"b"),
    ];
    for (input, expected) in test_cases {
        expect_eq!(unescape_csv_field(input), *expected, "input: {}", input.escape_ascii());
    }
}
