// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_LOADER_FETCH_AD_TAGGING_UTILS_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_LOADER_FETCH_AD_TAGGING_UTILS_H_

#include <optional>
#include <variant>

#include "components/subresource_filter/core/common/scoped_rule.h"
#include "third_party/blink/renderer/platform/bindings/callback_script_ancestry.h"

namespace blink {

struct NoProvenance {};

// Represents the reason why a resource (e.g., a script or image) is classified
// as an ad. It can be one of:
// - NoProvenance: The resource has neither an ancestor nor a rule match.
// - subresource_filter::ScopedRule: The resource URL (or a previous URL in its
//   redirect chain) is flagged by the subresource filter.
// - V8ScriptId: The resource itself is not flagged, but another ad script (the
//   "ancestor") exists in its creation stack.
using AdProvenance =
    std::variant<NoProvenance, subresource_filter::ScopedRule, V8ScriptId>;

// If a stack scanner (such as the AdTracker) detects something interesting
// about the resource request, it can provide an annotation here.
struct ResourceAnnotations {
  std::optional<AdProvenance> ad_provenance;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_LOADER_FETCH_AD_TAGGING_UTILS_H_
