// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_UTILS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_UTILS_H_

#include <optional>

#include "base/memory/scoped_refptr.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class SecurityOrigin;

using OriginList = Vector<scoped_refptr<const SecurityOrigin>>;

// Parses a list of origins. Returns nullopt if any origin isn't potentially
// trustworthy.
std::optional<OriginList> ParseScriptToolOriginList(
    const Vector<String>& origins);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_UTILS_H_
