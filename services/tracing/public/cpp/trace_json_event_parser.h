// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_TRACING_PUBLIC_CPP_TRACE_JSON_EVENT_PARSER_H_
#define SERVICES_TRACING_PUBLIC_CPP_TRACE_JSON_EVENT_PARSER_H_

#include <stddef.h>

#include <string>
#include <string_view>
#include <vector>

#include "base/component_export.h"
#include "base/values.h"

namespace tracing {

// Incrementally frames and parses a legacy "traceEvents" JSON stream (a
// sequence of dense, single-line JSON objects separated by ",\n" as emitted by
// Perfetto's `ExportJson`, arriving across arbitrary chunk boundaries) into
// validated `base::DictValue` trace events.
//
// Treats incoming bytes as untrusted (e.g. streamed from the sandboxed
// `mojom::TraceJsonExporter` service):
// - Splits chunks solely on '\n' in C++ (no C++ JSON lexing) and enforces a
//   bounded buffer size for incomplete lines.
// - Validates every batch with the memory-safe Rust `base::JSONReader` and
//   verifies every entry is a JSON object.
// - On malformed input or buffer overflow, drops remaining bytes cleanly until
//   `Reset()` is called rather than crashing.
class COMPONENT_EXPORT(TRACING_CPP) TraceJsonEventParser {
 public:
  static constexpr size_t kDefaultMaxBufferSize = 16 * 1024 * 1024;  // 16 MB

  explicit TraceJsonEventParser(size_t max_buffer_size = kDefaultMaxBufferSize);
  TraceJsonEventParser(const TraceJsonEventParser&) = delete;
  TraceJsonEventParser& operator=(const TraceJsonEventParser&) = delete;
  ~TraceJsonEventParser();

  // Appends the next raw stream fragment and returns any newly completed,
  // validated trace event objects (all events preceding the last '\n'). Returns
  // an empty vector if no newline was seen yet or if the stream became
  // malformed.
  std::vector<base::DictValue> Append(std::string_view fragment);

  // Parses any remaining buffered event(s) at end-of-stream (since Perfetto's
  // `ExportJson` does not emit a trailing '\n' after the final event) and
  // clears the pending buffer. Returns an empty vector if nothing is buffered
  // or if the stream is (or becomes) malformed.
  std::vector<base::DictValue> Flush();

  // Resets all internal buffering and corruption state for a new trace session.
  void Reset();

 private:
  // Parses a bracketed JSON array (`[...]`) with the Rust `base::JSONReader`
  // and extracts validated `base::DictValue` entries. Marks the stream
  // corrupted on syntax error or non-object entries.
  std::vector<base::DictValue> ParseJsonArray(std::string_view json_array,
                                              bool allow_trailing_comma);

  void MarkCorrupted();

  const size_t max_buffer_size_;
  std::string data_;
  bool corrupted_ = false;
};

}  // namespace tracing

#endif  // SERVICES_TRACING_PUBLIC_CPP_TRACE_JSON_EVENT_PARSER_H_
