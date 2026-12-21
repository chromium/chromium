// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Memory-safe parser for CSV files containing exported passwords.
//!
//! This crate is a port of the C++ parser in
//! `//components/password_manager/core/browser/import/csv_password_sequence.cc`
//! and `csv_field_parser.cc`. It is exposed to C++ via Crubit
//! (`cpp_api_from_rust`) so that untrusted CSV data can be parsed in the
//! browser process without violating the Rule of 2.
//!
//! The parser operates on raw bytes rather than `str` because the input is
//! not guaranteed to be valid UTF-8.

#![no_std]
#![forbid(unsafe_code)]

extern crate alloc;

pub mod field_parser;
pub mod header_parser;
pub mod row_parser;

/// The result of splitting one line off the front of some CSV data.
///
/// Both slices borrow from the input passed to the function that returned
/// them, so C++ callers must keep that buffer alive while they use them.
///
/// In Rust, empty slices still point into the input (at its end). In C++,
/// Crubit's `rs::SliceRef::data()` returns null for empty slices, so C++
/// callers must not compute offsets from an empty slice.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct LineSplit<'a> {
    /// The extracted line, excluding the line terminator.
    pub line: &'a [u8],
    /// The remaining data after the line terminator.
    pub rest: &'a [u8],
}

// LINT.IfChange(ConsumeCsvLine)
/// Splits `input` into its first line and the remaining data.
///
/// The line ends at the first LF or CRLF line break (excluded from both `line`
/// and `rest`) that is outside a quoted block, or at the end of `input`. Each
/// double quote character toggles whether the current position is inside a
/// quoted block. A standalone CR that is not followed by LF is kept as part of
/// the line.
pub fn consume_csv_line(input: &[u8]) -> LineSplit<'_> {
    let mut inside_quotes = false;
    for (i, &c) in input.iter().enumerate() {
        match c {
            b'\n' if !inside_quotes => {
                let line = &input[..i];
                return LineSplit {
                    line: line.strip_suffix(b"\r").unwrap_or(line),
                    rest: &input[i + 1..],
                };
            }
            b'"' => inside_quotes = !inside_quotes,
            _ => {}
        }
    }
    // The whole `input` is one line. `rest` is empty but still points into
    // `input`.
    LineSplit { line: input, rest: &input[input.len()..] }
}
// LINT.ThenChange(../csv_password_sequence.cc:ConsumeCsvLine)

// LINT.IfChange(SkipEmptyRows)
/// Returns the next non-empty row of `csv_rest` and the data following it.
///
/// Leading CR, space and tab characters are trimmed from each line, and lines
/// that are empty after trimming are skipped. When no non-empty row remains,
/// both `line` and `rest` are empty and point to the end of `csv_rest`.
pub fn seek_to_next_valid_row(csv_rest: &[u8]) -> LineSplit<'_> {
    let mut rest = csv_rest;
    while !rest.is_empty() {
        let split = consume_csv_line(rest);
        rest = split.rest;
        let line = trim_leading_row_whitespace(split.line);
        if !line.is_empty() {
            return LineSplit { line, rest };
        }
    }
    // `rest` is now the empty slice at the end of `csv_rest`.
    LineSplit { line: rest, rest }
}

/// Trims the leading characters that are ignored at the start of a data row.
fn trim_leading_row_whitespace(line: &[u8]) -> &[u8] {
    let start = line.iter().position(|c| !matches!(c, b'\r' | b' ' | b'\t')).unwrap_or(line.len());
    &line[start..]
}
// LINT.ThenChange(../csv_password_sequence.cc:SkipEmptyRows)
