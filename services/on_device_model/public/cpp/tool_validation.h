// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_ON_DEVICE_MODEL_PUBLIC_CPP_TOOL_VALIDATION_H_
#define SERVICES_ON_DEVICE_MODEL_PUBLIC_CPP_TOOL_VALIDATION_H_

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

#include "base/component_export.h"
#include "base/containers/flat_set.h"
#include "base/types/expected.h"
#include "base/values.h"

namespace on_device_model {

// Limits for tool declarations accepted across the on-device model boundary.
inline constexpr size_t kMaxToolCount = 128;
inline constexpr size_t kMaxToolNameLength = 64;
inline constexpr size_t kMaxToolDescriptionLength = 1024;
inline constexpr size_t kMaxToolPropertyNameLength = 64;
// Maximum raw JSON nesting depth measured from the root `input_schema` (= 0).
inline constexpr size_t kMaxToolSchemaDepth = 10;
// Maximum number of entries per `properties` object (and per `required` array).
inline constexpr size_t kMaxToolSchemaPropertiesPerObject = 100;
// Per-session accumulated property budget across all declared tools.
inline constexpr size_t kMaxToolSchemaTotalProperties = 512;
// Maximum number of entries per `enum` array.
inline constexpr size_t kMaxToolSchemaEnumValues = 1000;
// Maximum UTF-8 byte length of a string entry in an `enum` array.
inline constexpr size_t kMaxToolSchemaEnumStringLength = 256;
// Maximum UTF-8 byte length of schema string values and non-`properties` keys.
inline constexpr size_t kMaxToolSchemaStringLength = 1024;
// Per-session accumulated UTF-8 byte budget for all schema keys and string
// values across all declared tools.
inline constexpr size_t kMaxToolSchemaTotalStringBytes = 64 * 1024;
// Maximum number of branches for `oneOf`, `one_of`, `anyOf`, and `any_of`.
inline constexpr size_t kMaxToolSchemaUnionBranches = 16;
// Maximum number of entries in a `type` array.
inline constexpr size_t kMaxToolSchemaTypeArrayLength = 8;
// Maximum number of JSON values visited per tool schema, including the root.
inline constexpr size_t kMaxToolSchemaTotalNodes = 2048;

// Returns true if `name` is non-empty, at most `kMaxToolNameLength` bytes, and
// consists solely of ASCII characters matching `^[a-zA-Z_][a-zA-Z0-9_.-]*$`
// (the `ID` token accepted by `AntlrFcLexer.g4`; also blocks control tokens and
// `SanitizeJsonStrings` space collisions).
COMPONENT_EXPORT(ON_DEVICE_MODEL_CPP)
bool IsValidToolName(std::string_view name);

// Incrementally validates a session's tool declarations against structural,
// identifier, uniqueness, and resource-budget limits.
class COMPONENT_EXPORT(ON_DEVICE_MODEL_CPP) ToolDeclarationValidator {
 public:
  ToolDeclarationValidator();
  ToolDeclarationValidator(const ToolDeclarationValidator&) = delete;
  ToolDeclarationValidator& operator=(const ToolDeclarationValidator&) = delete;
  ToolDeclarationValidator(ToolDeclarationValidator&&);
  ToolDeclarationValidator& operator=(ToolDeclarationValidator&&);
  ~ToolDeclarationValidator();

  // Validates a tool declaration and, on success, records its name, property
  // count, and schema string byte budget. Atomic on failure: leaves validator
  // state unchanged when returning an error describing the first violated
  // limit.
  base::expected<void, std::string> Add(std::string_view name,
                                        std::string_view description,
                                        const base::DictValue& input_schema);

 private:
  size_t tool_count_ = 0;
  size_t total_properties_ = 0;
  size_t total_schema_string_bytes_ = 0;
  // Stores owned `std::string` values (not `std::string_view`) because callers
  // such as Blink may pass temporary UTF-8 buffers.
  base::flat_set<std::string, std::less<>> seen_names_;
};

}  // namespace on_device_model

#endif  // SERVICES_ON_DEVICE_MODEL_PUBLIC_CPP_TOOL_VALIDATION_H_
