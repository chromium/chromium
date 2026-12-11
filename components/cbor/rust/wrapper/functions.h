// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CBOR_RUST_WRAPPER_FUNCTIONS_H_
#define COMPONENTS_CBOR_RUST_WRAPPER_FUNCTIONS_H_

#include <stdint.h>

#include <string_view>

#include "base/compiler_specific.h"
#include "components/cbor/values.h"

namespace cbor::rust {

// Accumulates sorted `(key, value)` pairs in a flat `std::vector` and moves
// them into `cbor::Value::MapValue(base::sorted_unique, ...)` on `FinishInto`,
// avoiding redundant `Value::Less` checks and temporary `std::pair` moves on
// every insertion. (`Value::MapValue` = `base::flat_map<...>` itself has no
// Crubit bindings.)
class MapBuilder final {
 public:
  // TODO(crbug.com/454485901): Consider accepting a capacity hint to
  // `reserve()` on `entries_`, clamped to the remaining input bytes so a small
  // crafted CBOR header cannot trigger huge upfront allocations (DoS).
  MapBuilder() = default;

  cbor::Value& InsertInt(int64_t key) LIFETIME_BOUND;
  cbor::Value& InsertBytestring(std::string_view key) LIFETIME_BOUND;
  cbor::Value& InsertString(std::string_view key) LIFETIME_BOUND;
  void FinishInto(cbor::Value& out);

 private:
  cbor::Value::MapValue::container_type entries_;
};

void set_int(cbor::Value& out, int64_t val);
void set_bool(cbor::Value& out, bool val);
void set_null(cbor::Value& out);
void set_undefined(cbor::Value& out);
void set_bytestring(cbor::Value& out, std::string_view val);
void set_string(cbor::Value& out, std::string_view val);
void set_invalid_utf8(cbor::Value& out, std::string_view val);

// Unlike `MapValue` (`base::flat_map`), `cbor::Value` stores `ArrayValue`
// (`std::vector<Value>`) directly in place, so no separate builder is needed.
// Ideally `init_array` would return `Value::ArrayValue&` so Rust could mutate
// the vector directly, but `Value::ArrayValue` maps to `cc_std::std::vector`,
// whose mutating methods require `T: Unpin` (which `!Unpin` `Value` does not
// satisfy).
void init_array(cbor::Value& out);
cbor::Value& array_append(cbor::Value& array LIFETIME_BOUND);

}  // namespace cbor::rust

#endif  // COMPONENTS_CBOR_RUST_WRAPPER_FUNCTIONS_H_
