// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Smoke tests checking that the Crubit-generated C++ bindings of the Rust CSV
// password parser compile, link and can be called from C++. The parsing logic
// itself is covered by the Rust unit tests in
// `rust/csv_password_parser_rust_unittests.rs`.

#include <stdint.h>

#include <string_view>

#include "base/containers/span.h"
#include "base/strings/string_view_util.h"
#include "components/password_manager/core/browser/import/csv_password_parser_rust.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace password_manager {
namespace {

std::string_view ToStringView(rs::SliceRef<const uint8_t> slice) {
  return base::as_string_view(slice.to_span());
}

std::string_view ToStringView(const rs::Vec<uint8_t>& vec) {
  return vec.empty() ? std::string_view()
                     : base::as_string_view(base::span(vec));
}

// Tests that `consume_csv_line` splits off the first line at the first `\r\n`
// outside quotes, keeping the quoted line break as part of the line and
// returning the remaining data in `rest`.
TEST(CSVPasswordParserRustBindingsTest, ConsumeCsvLine) {
  constexpr std::string_view kCsv = "a,\"b\nc\"\r\nd,e";

  csv_rust::LineSplit split =
      csv_rust::consume_csv_line(base::as_byte_span(kCsv));

  EXPECT_EQ(ToStringView(split.line), "a,\"b\nc\"");
  EXPECT_EQ(ToStringView(split.rest), "d,e");
}

// Tests that `seek_to_next_valid_row` skips lines that are empty or only
// contain whitespace, and returns the first non-empty row along with the data
// following it.
TEST(CSVPasswordParserRustBindingsTest, SeekToNextValidRow) {
  constexpr std::string_view kCsv = "\r\n \t\nab\ncd";

  csv_rust::LineSplit split =
      csv_rust::seek_to_next_valid_row(base::as_byte_span(kCsv));

  EXPECT_EQ(ToStringView(split.line), "ab");
  EXPECT_EQ(ToStringView(split.rest), "cd");
}

// Tests that `seek_to_next_valid_row` returns an empty `line` and `rest` when
// the remaining data only contains empty lines, signaling the end of the data.
TEST(CSVPasswordParserRustBindingsTest, SeekToNextValidRowAtEnd) {
  constexpr std::string_view kCsv = "\n\r\n";

  csv_rust::LineSplit split =
      csv_rust::seek_to_next_valid_row(base::as_byte_span(kCsv));

  EXPECT_TRUE(ToStringView(split.line).empty());
  EXPECT_TRUE(ToStringView(split.rest).empty());
}

// Tests that `parse_csv_header` returns the column indices, including the
// optional note column, and the data following the header row.
TEST(CSVPasswordParserRustBindingsTest, ParseCsvHeader) {
  constexpr std::string_view kCsv = "Name,URL,Login,Password,Notes\nrow";

  csv_rust::header_parser::HeaderParseResult result =
      csv_rust::header_parser::parse_csv_header(base::as_byte_span(kCsv));

  EXPECT_TRUE(result.status ==
              csv_rust::header_parser::ParseStatus::Ok::Make());
  EXPECT_EQ(result.columns.origin, 1u);
  EXPECT_EQ(result.columns.username, 2u);
  EXPECT_EQ(result.columns.password, 3u);
  ASSERT_TRUE(result.columns.note.has_value());
  EXPECT_EQ(*result.columns.note, 4u);
  EXPECT_EQ(ToStringView(result.data_rows), "row");
}

// Tests that `parse_csv_header` reports no note column when none is present.
TEST(CSVPasswordParserRustBindingsTest, ParseCsvHeaderWithoutNote) {
  constexpr std::string_view kCsv = "url,username,password";

  csv_rust::header_parser::HeaderParseResult result =
      csv_rust::header_parser::parse_csv_header(base::as_byte_span(kCsv));

  EXPECT_TRUE(result.status ==
              csv_rust::header_parser::ParseStatus::Ok::Make());
  EXPECT_FALSE(result.columns.note.has_value());
}

// Tests that `parse_csv_header` reports syntax and semantic errors.
TEST(CSVPasswordParserRustBindingsTest, ParseCsvHeaderErrors) {
  EXPECT_TRUE(csv_rust::header_parser::parse_csv_header(
                  base::as_byte_span(std::string_view()))
                  .status ==
              csv_rust::header_parser::ParseStatus::SyntaxError::Make());
  EXPECT_TRUE(csv_rust::header_parser::parse_csv_header(
                  base::as_byte_span(std::string_view("url,user")))
                  .status ==
              csv_rust::header_parser::ParseStatus::SemanticError::Make());
}

// Tests that `parse_csv_row` returns the unescaped credential fields of a row,
// using the column indices returned by `parse_csv_header`.
TEST(CSVPasswordParserRustBindingsTest, ParseCsvRow) {
  constexpr std::string_view kCsv =
      "url,username,password,note\n\"http://a.com\",\"u\"\"ser\",pwd,note";
  csv_rust::header_parser::HeaderParseResult header =
      csv_rust::header_parser::parse_csv_header(base::as_byte_span(kCsv));
  ASSERT_TRUE(header.status ==
              csv_rust::header_parser::ParseStatus::Ok::Make());

  csv_rust::row_parser::ParsedCsvPassword password =
      csv_rust::row_parser::parse_csv_row(header.data_rows, header.columns);

  EXPECT_TRUE(password.status ==
              csv_rust::header_parser::ParseStatus::Ok::Make());
  EXPECT_EQ(ToStringView(password.url_raw), "http://a.com");
  EXPECT_EQ(ToStringView(password.url_unescaped), "http://a.com");
  EXPECT_EQ(ToStringView(password.username), "u\"ser");
  EXPECT_EQ(ToStringView(password.password), "pwd");
  EXPECT_EQ(ToStringView(password.note), "note");
}

// Tests that `parse_csv_row` reports syntax errors and keeps the fields located
// before the malformed one.
TEST(CSVPasswordParserRustBindingsTest, ParseCsvRowSyntaxError) {
  constexpr std::string_view kCsv =
      "url,username,password\nhttp://a.com,\"user";
  csv_rust::header_parser::HeaderParseResult header =
      csv_rust::header_parser::parse_csv_header(base::as_byte_span(kCsv));
  ASSERT_TRUE(header.status ==
              csv_rust::header_parser::ParseStatus::Ok::Make());

  csv_rust::row_parser::ParsedCsvPassword password =
      csv_rust::row_parser::parse_csv_row(header.data_rows, header.columns);

  EXPECT_TRUE(password.status ==
              csv_rust::header_parser::ParseStatus::SyntaxError::Make());
  EXPECT_EQ(ToStringView(password.url_raw), "http://a.com");
  EXPECT_TRUE(password.username.empty());
}

}  // namespace
}  // namespace password_manager
