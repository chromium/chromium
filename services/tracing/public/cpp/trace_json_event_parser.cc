// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/public/cpp/trace_json_event_parser.h"

#include <optional>
#include <utility>

#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/strings/strcat.h"

namespace tracing {

TraceJsonEventParser::TraceJsonEventParser(size_t max_buffer_size)
    : max_buffer_size_(max_buffer_size) {}

TraceJsonEventParser::~TraceJsonEventParser() = default;

std::vector<base::DictValue> TraceJsonEventParser::Append(
    std::string_view fragment) {
  if (corrupted_ || fragment.empty()) {
    return {};
  }

  if (fragment.size() > max_buffer_size_ - data_.size()) {
    LOG(WARNING) << "Trace data buffer exceeded " << max_buffer_size_
                 << " bytes; dropping remaining trace data";
    MarkCorrupted();
    return {};
  }

  const size_t last_newline = fragment.rfind('\n');
  if (last_newline == std::string_view::npos) {
    data_.append(fragment);
    return {};
  }

  // Perfetto's ExportJson serializes each trace event densely on a single line
  // and separates events with ",\n". Splitting solely on '\n' avoids C++ JSON
  // lexing on untrusted bytes; the batch preceding '\n' ends with a trailing
  // comma, which is permitted only for mid-stream batches.
  const std::string json_array =
      base::StrCat({"[", data_, fragment.substr(0, last_newline), "]"});

  // Replace `data_` rather than clearing/erasing so a large incomplete event
  // does not retain peak capacity for the rest of the tracing session.
  data_ = std::string(fragment.substr(last_newline + 1));

  return ParseJsonArray(json_array, /*allow_trailing_comma=*/true);
}

std::vector<base::DictValue> TraceJsonEventParser::Flush() {
  if (corrupted_ || data_.empty()) {
    return {};
  }

  const std::string json_array = base::StrCat({"[", data_, "]"});
  data_ = std::string();

  return ParseJsonArray(json_array, /*allow_trailing_comma=*/false);
}

void TraceJsonEventParser::Reset() {
  data_ = std::string();
  corrupted_ = false;
}

std::vector<base::DictValue> TraceJsonEventParser::ParseJsonArray(
    std::string_view json_array,
    bool allow_trailing_comma) {
  int options = base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS;
  if (allow_trailing_comma) {
    options |= base::JSON_ALLOW_TRAILING_COMMAS;
  }

  std::optional<base::ListValue> parsed_events =
      base::JSONReader::ReadList(json_array, options);
  if (!parsed_events) {
    LOG(WARNING) << "Dropping malformed trace JSON chunk";
    MarkCorrupted();
    return {};
  }

  std::vector<base::DictValue> events;
  events.reserve(parsed_events->size());
  for (base::Value& item : *parsed_events) {
    if (!item.is_dict()) {
      LOG(WARNING) << "Dropping non-object entry in trace JSON chunk";
      MarkCorrupted();
      return {};
    }
    events.push_back(std::move(item).TakeDict());
  }

  return events;
}

void TraceJsonEventParser::MarkCorrupted() {
  Reset();
  corrupted_ = true;
}

}  // namespace tracing
