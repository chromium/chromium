// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Parsing of a CSV data row into credential fields.
//!
//! Port of `CSVPasswordSequence::NextPassword` in
//! `//components/password_manager/core/browser/import/csv_password_sequence.
//! cc`.

use alloc::vec::Vec;

use crate::field_parser::{unescape_csv_field, CsvFieldParser};
use crate::header_parser::{ColumnIndices, ParseStatus};

/// The credential fields parsed from a single CSV data row.
///
/// Fields whose column is missing from the row are left empty.
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct ParsedCsvPassword<'a> {
    /// `ParseStatus::SyntaxError` if the row is malformed. In that case, the
    /// fields located before the malformed one are still filled in.
    pub status: ParseStatus,
    /// The origin field as it appears in the row, excluding the enclosing
    /// quotes but without unescaping. This is the value to parse as a URL.
    pub url_raw: &'a [u8],
    /// The origin field after unescaping. This is the value to report when
    /// `url_raw` is not a valid URL.
    pub url_unescaped: Vec<u8>,
    /// The unescaped username field.
    pub username: Vec<u8>,
    /// The unescaped password field.
    pub password: Vec<u8>,
    /// The unescaped note field.
    pub note: Vec<u8>,
}

// LINT.IfChange(RowParsing)
/// Parses the credential fields of the data `row`, using the column indices
/// from `parse_csv_header`.
///
/// `row` is expected to be a single line, as returned by
/// `seek_to_next_valid_row`. Columns other than the ones in `columns` are
/// ignored.
pub fn parse_csv_row(row: &[u8], columns: ColumnIndices) -> ParsedCsvPassword<'_> {
    let mut result = ParsedCsvPassword { status: ParseStatus::Ok, ..Default::default() };

    for (field_index, field) in CsvFieldParser::new(row).enumerate() {
        let Ok(field) = field else {
            result.status = ParseStatus::SyntaxError;
            break;
        };
        if field_index == columns.origin {
            result.url_raw = field;
            result.url_unescaped = unescape_csv_field(field);
        } else if field_index == columns.username {
            result.username = unescape_csv_field(field);
        } else if field_index == columns.password {
            result.password = unescape_csv_field(field);
        } else if Some(field_index) == columns.note {
            result.note = unescape_csv_field(field);
        }
    }

    result
}
// LINT.ThenChange(../csv_password_sequence.cc:RowParsing)
