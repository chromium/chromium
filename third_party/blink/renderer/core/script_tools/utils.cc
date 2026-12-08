// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/utils.h"

#include <utility>

#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

std::optional<OriginList> ParseScriptToolOriginList(
    const Vector<String>& origins) {
  OriginList result;
  for (const String& origin_string : origins) {
    scoped_refptr<const SecurityOrigin> origin =
        SecurityOrigin::CreateFromString(origin_string);
    if (!origin->IsPotentiallyTrustworthy()) {
      return std::nullopt;
    }
    result.push_back(std::move(origin));
  }
  return result;
}

}  // namespace blink
