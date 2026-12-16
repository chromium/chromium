// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Splitting of a single CSV row into fields.
//!
//! Port of `CSVFieldParser` in
//! `//components/password_manager/core/browser/import/csv_field_parser.cc`.

use alloc::vec::Vec;

/// Maximum number of fields accepted in a single row.
// LINT.IfChange(MaxFields)
pub const MAX_FIELDS: usize = 100;
// LINT.ThenChange(../csv_field_parser.h:MaxFields)

/// Error returned when a field is malformed, or when a row has more than
/// `MAX_FIELDS` fields.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SyntaxError;

/// Iterates over the comma-separated fields of a single CSV row.
///
/// Each yielded field excludes the comma separator and, for quoted fields, the
/// enclosing double quotes. Escaped double quotes inside quoted fields are
/// returned as is; use `unescape_csv_field` to unescape them. After a
/// `SyntaxError` is yielded, the iteration ends.
#[derive(Debug, Clone)]
pub struct CsvFieldParser<'a> {
    /// The unparsed part of the row, or `None` once the iteration has ended.
    rest: Option<&'a [u8]>,
    /// The number of fields yielded so far, including a field that failed to
    /// parse.
    fields_returned: usize,
}

impl<'a> CsvFieldParser<'a> {
    /// Creates a parser over the fields of `row`.
    pub fn new(row: &'a [u8]) -> Self {
        Self { rest: Some(row), fields_returned: 0 }
    }
}

// LINT.IfChange(NextField)
impl<'a> Iterator for CsvFieldParser<'a> {
    type Item = Result<&'a [u8], SyntaxError>;

    fn next(&mut self) -> Option<Self::Item> {
        let row = self.rest.take()?;

        if self.fields_returned >= MAX_FIELDS {
            return Some(Err(SyntaxError));
        }
        self.fields_returned += 1;

        let Some(quoted) = row.strip_prefix(b"\"") else {
            // Unquoted field: everything up to the next comma.
            return Some(Ok(match row.iter().position(|&c| c == b',') {
                Some(comma) => {
                    self.rest = Some(&row[comma + 1..]);
                    &row[..comma]
                }
                None => row,
            }));
        };

        // Quoted field: a quote inside the field toggles the quoted state, so
        // escaped quotes (`""`) leave it unchanged. Outside the quoted state,
        // only a comma (ending the field) or a quote is allowed.
        let mut in_quotes = true;
        let mut field = quoted;
        for (i, &c) in quoted.iter().enumerate() {
            if in_quotes {
                if c == b'"' {
                    in_quotes = false;
                }
            } else if c == b',' {
                self.rest = Some(&quoted[i + 1..]);
                field = &quoted[..i];
                break;
            } else if c == b'"' {
                in_quotes = true;
            } else {
                return Some(Err(SyntaxError));
            }
        }

        if in_quotes {
            return Some(Err(SyntaxError));
        }
        // Strip the closing quote, which is always present since the field
        // ends outside the quoted state.
        Some(Ok(field.strip_suffix(b"\"").unwrap_or(field)))
    }
}
// LINT.ThenChange(../csv_field_parser.cc:NextField)

// `rest` is `None` once the iteration has ended, so `next` keeps returning
// `None`.
impl core::iter::FusedIterator for CsvFieldParser<'_> {}

// LINT.IfChange(UnescapeField)
/// Returns a copy of `field` with each pair of double quotes replaced by a
/// single double quote. `field` is expected to exclude the enclosing quotes,
/// if originally present.
pub fn unescape_csv_field(field: &[u8]) -> Vec<u8> {
    let mut result = Vec::with_capacity(field.len());
    let mut i = 0;
    while i < field.len() {
        result.push(field[i]);
        i += if field[i..].starts_with(b"\"\"") { 2 } else { 1 };
    }
    result
}
// LINT.ThenChange(../csv_password_sequence.cc:UnescapeField)
