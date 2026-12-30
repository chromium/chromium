// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TTC_CORE_TOOL_SERIALIZATION_H_
#define COMPONENTS_TTC_CORE_TOOL_SERIALIZATION_H_

namespace base {
class DictValue;
}  // namespace base

namespace ttc {

class ToolResponse;

// Encodes `response` as the JSON object the server expects: successful calls
// report {"status": "ok"} alongside any tool-specific values, unless the tool
// reports a "status" of its own, and failures report
// {"error": {"message": <message>, "code": <numeric actor error code>}}, where
// each of `message` and `code` is present only if set on the error.
// Buffer data such as `VisualContent` is not serialized.
base::DictValue SerializeToolResponseTextOnly(ToolResponse response);

}  // namespace ttc

#endif  // COMPONENTS_TTC_CORE_TOOL_SERIALIZATION_H_
