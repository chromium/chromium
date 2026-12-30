// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/ttc/core/tool_serialization.h"

#include <utility>

#include "base/check.h"
#include "base/values.h"
#include "components/ttc/app/public/tool_types.h"

namespace ttc {

base::DictValue SerializeToolResponseTextOnly(ToolResponse response) {
  // TODO(b/601778074): Regularize the sent back format rather than including
  // different keys depending on the response state.
  if (!response.Ok()) {
    const ToolError& error = response.error();
    CHECK(error.message || error.code);

    base::DictValue error_dict;
    if (error.message) {
      error_dict.Set("message", *error.message);
    }
    if (error.code) {
      error_dict.Set("code", static_cast<int>(*error.code));
    }

    base::DictValue dict;
    dict.Set("error", std::move(error_dict));
    return dict;
  }

  base::DictValue dict = std::move(response).TakeResult();
  // A tool's own status says more than "ok", e.g. get_pointer's
  // "no_active_pointer". The server tells failures by the "error" key.
  CHECK(!dict.contains("error"));
  if (!dict.contains("status")) {
    dict.Set("status", "ok");
  }
  return dict;
}

}  // namespace ttc
