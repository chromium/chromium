// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cbor/rust/wrapper/functions.h"

#include <stdint.h>

#include <string_view>
#include <utility>

#include "base/containers/flat_tree.h"
#include "base/strings/string_view_util.h"
#include "components/cbor/values.h"

namespace cbor::rust {

Value& MapBuilder::InsertInt(int64_t key) {
  return entries_.emplace_back(key, Value::null).second;
}

Value& MapBuilder::InsertBytestring(std::string_view key) {
  return entries_.emplace_back(base::as_byte_span(key), Value::null).second;
}

Value& MapBuilder::InsertString(std::string_view key) {
  return entries_.emplace_back(key, Value::null).second;
}

void MapBuilder::FinishInto(Value& out) {
  out = Value(Value::MapValue(base::sorted_unique, std::move(entries_)));
}

void set_int(Value& out, int64_t val) {
  out = Value(val);
}

void set_bool(Value& out, bool val) {
  out = Value(val);
}

void set_null(Value& out) {
  out = Value(Value::null);
}

void set_undefined(Value& out) {
  out = Value(Value::undefined);
}

void set_bytestring(Value& out, std::string_view val) {
  out = Value(base::as_byte_span(val));
}

void set_string(Value& out, std::string_view val) {
  out = Value(val);
}

void set_invalid_utf8(Value& out, std::string_view val) {
  out = Value(Value::invalid_utf8, base::as_byte_span(val));
}

void init_array(Value& out) {
  out = Value(Value::ArrayValue());
}

Value& array_append(Value& array) {
  return array.GetArray().emplace_back(Value::null);
}

}  // namespace cbor::rust
