// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

chromium::import! {
    "//components/password_manager/core/browser/import:csv_password_parser_rust";
}

use csv_password_parser_rust::header_parser::{
    parse_csv_header, ColumnIndices, HeaderParseResult, ParseStatus,
};
use rust_gtest_interop::prelude::*;

// Builds the expected result of successfully parsing a header.
fn ok(columns: ColumnIndices, data_rows: &[u8]) -> HeaderParseResult<'_> {
    HeaderParseResult { status: ParseStatus::Ok, columns, data_rows }
}

// Builds the expected result of failing to parse a header with `status`.
fn error(status: ParseStatus) -> HeaderParseResult<'static> {
    HeaderParseResult { status, ..Default::default() }
}

// Builds column indices without a note column.
fn columns(origin: usize, username: usize, password: usize) -> ColumnIndices {
    ColumnIndices { origin, username, password, note: None }
}

// Builds column indices with a note column.
fn columns_with_note(
    origin: usize,
    username: usize,
    password: usize,
    note: usize,
) -> ColumnIndices {
    ColumnIndices { origin, username, password, note: Some(note) }
}

struct TestCase<'a> {
    name: &'a str,
    input: &'a [u8],
    expected: HeaderParseResult<'a>,
}

fn run_test_cases(test_cases: &[TestCase]) {
    for test_case in test_cases {
        expect_eq!(
            parse_csv_header(test_case.input),
            test_case.expected,
            "test case: {}",
            test_case.name
        );
    }
}

// Tests that valid headers are mapped to the right column indices, and that
// the data following the header row is returned.
#[gtest(CSVPasswordParserRustTest, ParseCsvHeaderValid)]
fn test_parse_csv_header_valid() {
    run_test_cases(&[
        TestCase {
            name: "minimal header",
            input: b"url,username,password",
            expected: ok(columns(0, 1, 2), b""),
        },
        TestCase {
            name: "data rows",
            input: b"url,username,password\na,b,c\r\nd,e,f",
            expected: ok(columns(0, 1, 2), b"a,b,c\r\nd,e,f"),
        },
        TestCase {
            name: "CRLF after header",
            input: b"url,username,password\r\na,b,c",
            expected: ok(columns(0, 1, 2), b"a,b,c"),
        },
        TestCase {
            name: "unrecognized and empty columns are ignored",
            input: b"Display Name,,Login,Secret Question,Password,URL,Timestamp",
            expected: ok(columns(5, 2, 4), b""),
        },
        TestCase {
            name: "names are case-insensitive",
            input: b"Url,USERNAME,PassWord",
            expected: ok(columns(0, 1, 2), b""),
        },
        TestCase {
            name: "names are trimmed",
            input: b" url\t, username ,\r\x0c password\x0b",
            expected: ok(columns(0, 1, 2), b""),
        },
        TestCase {
            name: "quoted names",
            input: b"\"url\",\"username\",\"password\"",
            expected: ok(columns(0, 1, 2), b""),
        },
        TestCase {
            name: "quoted line break in an ignored column",
            input: b"url,\"a\nb\",username,password\nrow",
            expected: ok(columns(0, 2, 3), b"row"),
        },
    ]);
}

// Tests that every recognized alias of the origin, username and password
// columns is accepted.
#[gtest(CSVPasswordParserRustTest, ParseCsvHeaderAliases)]
fn test_parse_csv_header_aliases() {
    run_test_cases(&[
        TestCase {
            name: "website",
            input: b"website,user,login_password",
            expected: ok(columns(0, 1, 2), b""),
        },
        TestCase {
            name: "origin",
            input: b"origin,login,password",
            expected: ok(columns(0, 1, 2), b""),
        },
        TestCase {
            name: "hostname",
            input: b"hostname,account,password",
            expected: ok(columns(0, 1, 2), b""),
        },
        TestCase {
            name: "login_uri",
            input: b"login_uri,login_username,password",
            expected: ok(columns(0, 1, 2), b""),
        },
    ]);
}

// Tests that the note column is optional, that all of its aliases are
// accepted, and that the alias with the highest priority wins (note > notes >
// comment > comments).
#[gtest(CSVPasswordParserRustTest, ParseCsvHeaderNote)]
fn test_parse_csv_header_note() {
    run_test_cases(&[
        TestCase {
            name: "note",
            input: b"url,login,password,note",
            expected: ok(columns_with_note(0, 1, 2, 3), b""),
        },
        TestCase {
            name: "notes",
            input: b"url,login,password,notes",
            expected: ok(columns_with_note(0, 1, 2, 3), b""),
        },
        TestCase {
            name: "comment",
            input: b"url,login,password,comment",
            expected: ok(columns_with_note(0, 1, 2, 3), b""),
        },
        TestCase {
            name: "comments",
            input: b"url,login,password,Comments",
            expected: ok(columns_with_note(0, 1, 2, 3), b""),
        },
        TestCase {
            name: "highest priority wins",
            input: b"url,login,password,comment,note,notes",
            expected: ok(columns_with_note(0, 1, 2, 4), b""),
        },
        TestCase {
            name: "first of duplicate note columns wins",
            input: b"url,login,password,note,note",
            expected: ok(columns_with_note(0, 1, 2, 3), b""),
        },
    ]);
}

// Tests that malformed or empty input yields `ParseStatus::SyntaxError`, and
// that headers which are valid CSV but do not uniquely identify the required
// columns yield `ParseStatus::SemanticError`.
#[gtest(CSVPasswordParserRustTest, ParseCsvHeaderErrors)]
fn test_parse_csv_header_errors() {
    let mut too_many_fields = b"url,username,password".to_vec();
    too_many_fields.resize(too_many_fields.len() + 98, b',');
    run_test_cases(&[
        TestCase { name: "empty input", input: b"", expected: error(ParseStatus::SyntaxError) },
        TestCase {
            name: "unclosed quote",
            input: b"url,\"username,password",
            expected: error(ParseStatus::SyntaxError),
        },
        TestCase {
            name: "text after closing quote",
            input: b"url,\"username\"x,password",
            expected: error(ParseStatus::SyntaxError),
        },
        TestCase {
            name: "too many fields",
            input: &too_many_fields,
            expected: error(ParseStatus::SyntaxError),
        },
        TestCase {
            name: "syntax error takes precedence over duplicate column",
            input: b"url,url,\"username",
            expected: error(ParseStatus::SyntaxError),
        },
        TestCase {
            name: "empty header row",
            input: b"\nurl,username,password",
            expected: error(ParseStatus::SemanticError),
        },
        TestCase {
            name: "missing origin",
            input: b"username,password",
            expected: error(ParseStatus::SemanticError),
        },
        TestCase {
            name: "missing username",
            input: b"url,password",
            expected: error(ParseStatus::SemanticError),
        },
        TestCase {
            name: "missing password",
            input: b"url,username",
            expected: error(ParseStatus::SemanticError),
        },
        TestCase {
            name: "duplicate origin",
            input: b"url,website,username,password",
            expected: error(ParseStatus::SemanticError),
        },
        TestCase {
            name: "duplicate username",
            input: b"url,user,login,password",
            expected: error(ParseStatus::SemanticError),
        },
        TestCase {
            name: "duplicate password",
            input: b"url,username,password,Password",
            expected: error(ParseStatus::SemanticError),
        },
        TestCase {
            name: "escaped quotes in names are not unescaped",
            input: b"\"u\"\"rl\",username,password",
            expected: error(ParseStatus::SemanticError),
        },
        TestCase {
            name: "inner whitespace is not trimmed",
            input: b"u rl,username,password",
            expected: error(ParseStatus::SemanticError),
        },
    ]);
}

// Tests that column names are matched ignoring ASCII case, including the
// longest alias, and that names extending an alias are not recognized.
#[gtest(CSVPasswordParserRustTest, ParseCsvHeaderCaseAndLength)]
fn test_parse_csv_header_case_and_length() {
    run_test_cases(&[
        TestCase {
            name: "mixed case",
            input: b"URL,Login_Username,PASSWORD",
            expected: ok(columns(0, 1, 2), b""),
        },
        TestCase {
            name: "alias with suffix",
            input: b"url,login_username_2,password",
            expected: error(ParseStatus::SemanticError),
        },
    ]);
}

// Tests that a default-constructed result does not read as a success.
#[gtest(CSVPasswordParserRustTest, DefaultHeaderParseResultIsError)]
fn test_default_header_parse_result_is_error() {
    expect_eq!(HeaderParseResult::default().status, ParseStatus::SyntaxError);
}
