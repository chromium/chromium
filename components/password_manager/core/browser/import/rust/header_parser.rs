// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Parsing of the CSV header row, which describes the meaning of each column.
//!
//! Port of `CSVPasswordSequence::Create` in
//! `//components/password_manager/core/browser/import/csv_password_sequence.
//! cc`.

use crate::consume_csv_line;
use crate::field_parser::CsvFieldParser;

/// Status of parsing the CSV header or a data row.
///
/// Mirrors `CSVPassword::Status` in C++.
///
/// The default is `SyntaxError` so that a default-constructed result (e.g. a
/// C++ caller default-initializing a `HeaderParseResult`) never reads as a
/// success.
// LINT.IfChange(ParseStatus)
#[repr(i32)]
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum ParseStatus {
    Ok = 0,
    /// The data is not valid CSV, e.g. it contains an unclosed quote.
    #[default]
    SyntaxError = 1,
    /// The data is valid CSV, but does not describe credentials, e.g. the
    /// header lacks a required column.
    SemanticError = 2,
}
// LINT.ThenChange(../csv_password.h:Status)

/// Indices of the columns that hold credential data.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct ColumnIndices {
    /// Index of the column holding the origin URL.
    pub origin: usize,
    /// Index of the column holding the username.
    pub username: usize,
    /// Index of the column holding the password.
    pub password: usize,
    /// Index of the column holding the note, if any.
    pub note: Option<usize>,
}

/// The result of parsing the header row of CSV data.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct HeaderParseResult<'a> {
    /// `ParseStatus::Ok` if the header was parsed successfully. Otherwise,
    /// `columns` and `data_rows` are left empty.
    pub status: ParseStatus,
    /// The columns holding credential data.
    pub columns: ColumnIndices,
    /// The data following the header row.
    ///
    /// On success, this borrows from the input passed to `parse_csv_header`,
    /// so C++ callers must keep that buffer alive while they use it. On error,
    /// it is an empty slice that does not point into the input. As with
    /// `LineSplit`, C++ callers must not compute offsets from an empty slice,
    /// because Crubit's `rs::SliceRef::data()` returns null for it.
    pub data_rows: &'a [u8],
}

/// The credential field described by a recognized column name.
#[derive(Clone, Copy)]
enum Label {
    Origin,
    Username,
    Password,
}

// LINT.IfChange(ColumnNames)
/// Lowercase column names recognized for each label.
const LABEL_NAMES: [(Label, &[&[u8]]); 3] = [
    (Label::Origin, &[b"url", b"website", b"origin", b"hostname", b"login_uri"]),
    (Label::Username, &[b"username", b"user", b"login", b"account", b"login_username"]),
    (Label::Password, &[b"password", b"login_password"]),
];

/// Lowercase column names recognized for the note, by decreasing priority.
const NOTE_NAMES: &[&[u8]] = &[b"note", b"notes", b"comment", b"comments"];
// LINT.ThenChange(../csv_password_sequence.cc:ColumnNames)

/// Returns the position of the first entry of `names` that matches `name`,
/// ignoring ASCII case.
fn find_name(names: &[&[u8]], name: &[u8]) -> Option<usize> {
    names.iter().position(|candidate| name.eq_ignore_ascii_case(candidate))
}

/// Returns the label matching the column `name`, ignoring ASCII case.
fn name_to_label(name: &[u8]) -> Option<Label> {
    LABEL_NAMES.iter().find(|(_, names)| find_name(names, name).is_some()).map(|&(label, _)| label)
}

/// Returns the priority of the column `name` if it is a recognized note
/// column name, ignoring ASCII case. Lower values mean higher priority.
fn note_priority(name: &[u8]) -> Option<usize> {
    find_name(NOTE_NAMES, name)
}

// LINT.IfChange(HeaderParsing)
/// Returns whether `c` is ASCII whitespace as defined by Chromium's
/// `kWhitespaceASCII`. Unlike `u8::is_ascii_whitespace`, this includes the
/// vertical tab (0x0B).
fn is_chromium_ascii_whitespace(c: u8) -> bool {
    matches!(c, b'\t' | b'\n' | 0x0B | 0x0C | b'\r' | b' ')
}

/// Trims leading and trailing Chromium ASCII whitespace from `name`.
fn trim_whitespace(name: &[u8]) -> &[u8] {
    let start = name.iter().position(|&c| !is_chromium_ascii_whitespace(c));
    let end = name.iter().rposition(|&c| !is_chromium_ascii_whitespace(c));
    match (start, end) {
        (Some(start), Some(end)) => &name[start..=end],
        _ => &[],
    }
}

/// Parses the header row of `raw_csv`, which maps column names to credential
/// fields, and returns the column indices and the remaining data rows.
///
/// Column names are matched after trimming whitespace, ignoring ASCII case. If
/// several note columns are present, the one with the highest priority (note,
/// notes, comment, comments) is used.
///
/// Returns `ParseStatus::SyntaxError` if `raw_csv` is empty or the header row
/// is malformed, and `ParseStatus::SemanticError` if the origin, username or
/// password column is missing or appears more than once.
pub fn parse_csv_header(raw_csv: &[u8]) -> HeaderParseResult<'_> {
    let error = |status| HeaderParseResult { status, ..Default::default() };

    if raw_csv.is_empty() {
        return error(ParseStatus::SyntaxError);
    }

    let split = consume_csv_line(raw_csv);

    let mut origin = None;
    let mut username = None;
    let mut password = None;
    let mut note = None;
    let mut note_column_priority = usize::MAX;
    let mut has_duplicate_label = false;

    for (col_index, raw_name) in CsvFieldParser::new(split.line).enumerate() {
        let Ok(raw_name) = raw_name else {
            return error(ParseStatus::SyntaxError);
        };
        let name = trim_whitespace(raw_name);

        if let Some(label) = name_to_label(name) {
            let slot = match label {
                Label::Origin => &mut origin,
                Label::Username => &mut username,
                Label::Password => &mut password,
            };
            if slot.replace(col_index).is_some() {
                has_duplicate_label = true;
            }
        } else if let Some(priority) = note_priority(name) {
            // If several columns match a note column name, the one with the
            // highest priority (lowest value) wins.
            if priority < note_column_priority {
                note = Some(col_index);
                note_column_priority = priority;
            }
        }
    }

    // Each of the required labels must be uniquely assigned to a column.
    let (Some(origin), Some(username), Some(password)) = (origin, username, password) else {
        return error(ParseStatus::SemanticError);
    };
    if has_duplicate_label {
        return error(ParseStatus::SemanticError);
    }

    HeaderParseResult {
        status: ParseStatus::Ok,
        columns: ColumnIndices { origin, username, password, note },
        data_rows: split.rest,
    }
}
// LINT.ThenChange(../csv_password_sequence.cc:HeaderParsing)
