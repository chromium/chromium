// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

mod field_parser_unittest;
mod header_parser_unittest;
mod row_parser_unittest;

chromium::import! {
    "//components/password_manager/core/browser/import:csv_password_parser_rust";
}

use csv_password_parser_rust::*;
use rust_gtest_interop::prelude::*;

// Shorthand for building an expected `LineSplit`.
fn split<'a>(line: &'a [u8], rest: &'a [u8]) -> LineSplit<'a> {
    LineSplit { line, rest }
}

// Tests that `consume_csv_line` splits the input at the first LF or CRLF
// outside quotes, keeps standalone CRs and quoted line breaks as part of the
// line, and treats input without a line break as a single line.
#[gtest(CSVPasswordParserRustTest, ConsumeCsvLine)]
fn test_consume_csv_line() {
    let test_cases: &[(&[u8], LineSplit)] = &[
        (b"", split(b"", b"")),
        (b"abcd", split(b"abcd", b"")),
        (b"ab\ncd", split(b"ab", b"cd")),
        (b"ab\r\ncd", split(b"ab", b"cd")),
        (b"\n", split(b"", b"")),
        (b"\r\n", split(b"", b"")),
        (b"\n\nab", split(b"", b"\nab")),
        // A standalone CR does not terminate the line.
        (b"\r", split(b"\r", b"")),
        (b"a\rb\nc", split(b"a\rb", b"c")),
        (b"a\r\r\nb", split(b"a\r", b"b")),
        // Line breaks inside quotes are part of the line.
        (b"a\"\n\"b", split(b"a\"\n\"b", b"")),
        (b"\"a\r\nb\"\nc", split(b"\"a\r\nb\"", b"c")),
        // Escaped quotes toggle the quoted state twice.
        (b"\"a\"\"\nb\"\nc", split(b"\"a\"\"\nb\"", b"c")),
        // An unclosed quote consumes the rest of the input.
        (b"\"ab\ncd\nef", split(b"\"ab\ncd\nef", b"")),
    ];
    for (input, expected) in test_cases {
        expect_eq!(consume_csv_line(input), *expected, "input: {}", input.escape_ascii());
    }
}

// Tests that `seek_to_next_valid_row` skips empty and whitespace-only lines,
// trims only leading CR, space and tab characters from the returned row, and
// returns an empty `line` and `rest` when no row is left.
#[gtest(CSVPasswordParserRustTest, SeekToNextValidRow)]
fn test_seek_to_next_valid_row() {
    let test_cases: &[(&[u8], LineSplit)] = &[
        (b"", split(b"", b"")),
        (b"\n\r\n \t\r\n", split(b"", b"")),
        (b"ab", split(b"ab", b"")),
        (b"ab\ncd", split(b"ab", b"cd")),
        (b"\n\nab\ncd", split(b"ab", b"cd")),
        (b" \t\r\n\r\nab\r\ncd", split(b"ab", b"cd")),
        // Only leading whitespace is trimmed.
        (b" \t\rab \t\r\ncd", split(b"ab \t", b"cd")),
        // Other ASCII whitespace characters are not trimmed.
        (b"\x0bab", split(b"\x0bab", b"")),
        (b"\x0cab", split(b"\x0cab", b"")),
        // Quoted line breaks are kept.
        (b"\n\"a\nb\"\nc", split(b"\"a\nb\"", b"c")),
        // Whitespace inside a quoted block is not trimmed.
        (b"\" a\"", split(b"\" a\"", b"")),
    ];
    for (input, expected) in test_cases {
        expect_eq!(seek_to_next_valid_row(input), *expected, "input: {}", input.escape_ascii());
    }
}

// Tests that the empty slices returned at the end of the data point to the end
// of the input instead of an unrelated empty slice, so that Rust callers can
// compute offsets into the input buffer.
#[gtest(CSVPasswordParserRustTest, EmptySlicesPointToEndOfInput)]
fn test_empty_slices_point_to_end_of_input() {
    let input: &[u8] = b"ab";
    let split = consume_csv_line(input);
    expect_eq!(split.rest.as_ptr(), input.as_ptr_range().end);

    let input: &[u8] = b"\n \t\r\n";
    let split = seek_to_next_valid_row(input);
    expect_eq!(split.line.as_ptr(), input.as_ptr_range().end);
    expect_eq!(split.rest.as_ptr(), input.as_ptr_range().end);

    let input: &[u8] = b"";
    let split = seek_to_next_valid_row(input);
    expect_eq!(split.line.as_ptr(), input.as_ptr());
    expect_eq!(split.rest.as_ptr(), input.as_ptr());
}

// Tests that repeatedly calling `seek_to_next_valid_row` on the returned
// `rest` yields every non-empty row of a multi-line CSV in order, and then
// signals the end of the data.
#[gtest(CSVPasswordParserRustTest, SeekToNextValidRowIteratesAllRows)]
fn test_seek_to_next_valid_row_iterates_all_rows() {
    let mut rest: &[u8] = b"a,b\r\n\r\n  \nc,d\n\"e\nf\",g\r\n\t";
    let mut rows: Vec<&[u8]> = Vec::new();
    loop {
        let split = seek_to_next_valid_row(rest);
        if split.line.is_empty() {
            expect_true!(split.rest.is_empty());
            break;
        }
        rows.push(split.line);
        rest = split.rest;
    }
    expect_eq!(rows, [b"a,b".as_slice(), b"c,d".as_slice(), b"\"e\nf\",g".as_slice()]);
}
