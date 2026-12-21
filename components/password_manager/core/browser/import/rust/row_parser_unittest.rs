// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

chromium::import! {
    "//components/password_manager/core/browser/import:csv_password_parser_rust";
}

use csv_password_parser_rust::header_parser::{ColumnIndices, ParseStatus};
use csv_password_parser_rust::row_parser::{parse_csv_row, ParsedCsvPassword};
use rust_gtest_interop::prelude::*;

// Column indices of the common `url,username,password` header.
const URL_USERNAME_PASSWORD: ColumnIndices =
    ColumnIndices { origin: 0, username: 1, password: 2, note: None };

// Column indices of the common `url,username,password,note` header.
const URL_USERNAME_PASSWORD_NOTE: ColumnIndices =
    ColumnIndices { origin: 0, username: 1, password: 2, note: Some(3) };

// Builds an expected successfully parsed row whose URL contains no escaped
// quotes, so that its raw and unescaped values are equal.
fn parsed<'a>(
    url: &'a [u8],
    username: &[u8],
    password: &[u8],
    note: &[u8],
) -> ParsedCsvPassword<'a> {
    ParsedCsvPassword {
        status: ParseStatus::Ok,
        url_raw: url,
        url_unescaped: url.to_vec(),
        username: username.to_vec(),
        password: password.to_vec(),
        note: note.to_vec(),
    }
}

// Returns `password` with its status set to `ParseStatus::SyntaxError`.
fn with_syntax_error(password: ParsedCsvPassword<'_>) -> ParsedCsvPassword<'_> {
    ParsedCsvPassword { status: ParseStatus::SyntaxError, ..password }
}

struct TestCase<'a> {
    name: &'a str,
    row: &'a [u8],
    columns: ColumnIndices,
    expected: ParsedCsvPassword<'a>,
}

fn run_test_cases(test_cases: &[TestCase]) {
    for test_case in test_cases {
        expect_eq!(
            parse_csv_row(test_case.row, test_case.columns),
            test_case.expected,
            "test case: {}",
            test_case.name
        );
    }
}

// Tests that the fields of well-formed rows are assigned to the credential
// fields described by the column indices, unescaped, and that other columns
// are ignored.
#[gtest(CSVPasswordParserRustTest, ParseCsvRowValid)]
fn test_parse_csv_row_valid() {
    run_test_cases(&[
        TestCase {
            name: "plain fields",
            row: b"http://a.com,user,pwd",
            columns: URL_USERNAME_PASSWORD,
            expected: parsed(b"http://a.com", b"user", b"pwd", b""),
        },
        TestCase {
            name: "note",
            row: b"http://a.com,user,pwd,my note",
            columns: URL_USERNAME_PASSWORD_NOTE,
            expected: parsed(b"http://a.com", b"user", b"pwd", b"my note"),
        },
        TestCase {
            name: "note column ignored when not in the header",
            row: b"http://a.com,user,pwd,my note",
            columns: URL_USERNAME_PASSWORD,
            expected: parsed(b"http://a.com", b"user", b"pwd", b""),
        },
        TestCase {
            name: "quoted fields are unescaped",
            row: b"\"http://a.com\",\"u\"\"ser\",\"p,wd\",\"multi\nline\"",
            columns: URL_USERNAME_PASSWORD_NOTE,
            expected: parsed(b"http://a.com", b"u\"ser", b"p,wd", b"multi\nline"),
        },
        TestCase {
            name: "URL is returned both raw and unescaped",
            row: b"\"a\"\"b\",user,pwd",
            columns: URL_USERNAME_PASSWORD,
            expected: ParsedCsvPassword {
                url_raw: b"a\"\"b",
                url_unescaped: b"a\"b".to_vec(),
                ..parsed(b"", b"user", b"pwd", b"")
            },
        },
        TestCase {
            name: "whitespace is kept",
            row: b" http://a.com , user ,\tpwd\t",
            columns: URL_USERNAME_PASSWORD,
            expected: parsed(b" http://a.com ", b" user ", b"\tpwd\t", b""),
        },
        TestCase {
            name: "empty fields",
            row: b",,,",
            columns: URL_USERNAME_PASSWORD_NOTE,
            expected: parsed(b"", b"", b"", b""),
        },
        TestCase {
            name: "missing columns are left empty",
            row: b"http://a.com",
            columns: URL_USERNAME_PASSWORD_NOTE,
            expected: parsed(b"http://a.com", b"", b"", b""),
        },
        TestCase {
            name: "columns past the header count are ignored",
            row: b"http://a.com,user,pwd,ignored,ignored",
            columns: URL_USERNAME_PASSWORD,
            expected: parsed(b"http://a.com", b"user", b"pwd", b""),
        },
        TestCase {
            name: "columns in a different order",
            row: b"DN,value,user,?,pwd,http://example.com,123,\"Note\nwith two lines\"",
            columns: ColumnIndices { origin: 5, username: 2, password: 4, note: Some(7) },
            expected: parsed(b"http://example.com", b"user", b"pwd", b"Note\nwith two lines"),
        },
    ]);
}

// Tests that malformed rows report `ParseStatus::SyntaxError`, while keeping
// the fields located before the malformed one.
#[gtest(CSVPasswordParserRustTest, ParseCsvRowSyntaxError)]
fn test_parse_csv_row_syntax_error() {
    let mut too_many_fields = b"http://a.com,user,pwd".to_vec();
    too_many_fields.resize(too_many_fields.len() + 98, b',');
    run_test_cases(&[
        TestCase {
            name: "unclosed quote keeps previous fields",
            row: b"http://a.com,user,\"pwd",
            columns: URL_USERNAME_PASSWORD,
            expected: with_syntax_error(parsed(b"http://a.com", b"user", b"", b"")),
        },
        TestCase {
            name: "error in the first field",
            row: b"\"http://a.com\"x,user,pwd",
            columns: URL_USERNAME_PASSWORD,
            expected: with_syntax_error(parsed(b"", b"", b"", b"")),
        },
        TestCase {
            name: "fields after the error are not parsed",
            row: b"user,\"pwd\"x,http://a.com",
            columns: ColumnIndices { origin: 2, username: 0, password: 1, note: None },
            expected: with_syntax_error(parsed(b"", b"user", b"", b"")),
        },
        TestCase {
            name: "too many fields",
            row: &too_many_fields,
            columns: URL_USERNAME_PASSWORD,
            expected: with_syntax_error(parsed(b"http://a.com", b"user", b"pwd", b"")),
        },
    ]);
}
