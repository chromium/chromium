// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/content_analysis_data.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard_format_type.h"

namespace enterprise_connectors {

TEST(ContentAnalysisDataTest, GetTextFormatTypeEmpty) {
  ContentAnalysisData data;
  EXPECT_EQ(data.GetTextFormatType(), ui::ClipboardFormatType::PlainTextType());
}

TEST(ContentAnalysisDataTest, GetTextFormatTypeSingleFormat) {
  ContentAnalysisData data;
  data.text.emplace_back(ui::ClipboardFormatType::HtmlType(), "<b>foo</b>");
  data.text.emplace_back(ui::ClipboardFormatType::HtmlType(), "<i>bar</i>");
  EXPECT_EQ(data.GetTextFormatType(), ui::ClipboardFormatType::HtmlType());
}

TEST(ContentAnalysisDataTest, GetTextFormatTypeMixedFormats) {
  ContentAnalysisData data;
  data.text.emplace_back(ui::ClipboardFormatType::HtmlType(), "<b>foo</b>");
  data.text.emplace_back(ui::ClipboardFormatType::RtfType(), "{\\rtf1 bar}");
  EXPECT_EQ(data.GetTextFormatType(), ui::ClipboardFormatType::PlainTextType());
}

}  // namespace enterprise_connectors
