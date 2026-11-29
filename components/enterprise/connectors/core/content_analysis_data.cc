// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/content_analysis_data.h"

#include <string>
#include <utility>

#include "ui/base/clipboard/clipboard_format_type.h"

namespace enterprise_connectors {

ContentAnalysisData::FormattedData::FormattedData(
    ui::ClipboardFormatType format_type,
    std::string data)
    : format_type(std::move(format_type)), data(std::move(data)) {}
ContentAnalysisData::FormattedData::FormattedData(const FormattedData&) =
    default;
ContentAnalysisData::FormattedData&
ContentAnalysisData::FormattedData::operator=(const FormattedData&) = default;
ContentAnalysisData::FormattedData::FormattedData(FormattedData&&) noexcept =
    default;
ContentAnalysisData::FormattedData&
ContentAnalysisData::FormattedData::operator=(FormattedData&&) noexcept =
    default;
ContentAnalysisData::FormattedData::~FormattedData() = default;

ContentAnalysisData::ContentAnalysisData() = default;
ContentAnalysisData::ContentAnalysisData(ContentAnalysisData&& other) = default;
ContentAnalysisData& ContentAnalysisData::operator=(
    ContentAnalysisData&& other) = default;
ContentAnalysisData::~ContentAnalysisData() = default;

ui::ClipboardFormatType ContentAnalysisData::GetTextFormatType() const {
  if (text.empty()) {
    return ui::ClipboardFormatType::PlainTextType();
  }
  const ui::ClipboardFormatType& format_type = text.front().format_type;
  for (const FormattedData& entry : text) {
    if (entry.format_type != format_type) {
      return ui::ClipboardFormatType::PlainTextType();
    }
  }
  return format_type;
}

}  // namespace enterprise_connectors
