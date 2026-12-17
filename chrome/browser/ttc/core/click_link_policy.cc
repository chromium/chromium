// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/click_link_policy.h"

#include <algorithm>
#include <string_view>

#include "base/types/expected.h"
#include "chrome/browser/ttc/core/apc_node_resolver.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "url/gurl.h"

namespace ttc {

namespace {

using optimization_guide::proto::ContentAttributes;

// `CLICKABILITY_REASON_CLICK_HANDLER` and `CLICKABILITY_REASON_MOUSE_CLICK` are
// intentionally allowed because many standard navigation links attach analytics
// or router click handlers.
bool IsDisallowedInteractiveWidgetClickabilityReason(int reason) {
  switch (reason) {
    case optimization_guide::proto::CLICKABILITY_REASON_ARIA_HAS_POPUP:
    case optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_TRUE:
    case optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_FALSE:
    case optimization_guide::proto::CLICKABILITY_REASON_ARIA_TOGGLE:
    case optimization_guide::proto::CLICKABILITY_REASON_ARIA_SELECTABLE:
    case optimization_guide::proto::CLICKABILITY_REASON_EDITABLE:
      return true;
    default:
      return false;
  }
}

}  // namespace

base::expected<GURL, LinkDisqualificationReason> QualifySafeLink(
    const ResolvedApcNode& resolved_node) {
  const ContentAttributes& attrs = resolved_node.node->content_attributes();
  if (attrs.attribute_type() !=
          optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR ||
      !attrs.has_anchor_data()) {
    return base::unexpected(LinkDisqualificationReason::kNotAnchor);
  }

  if (resolved_node.in_disabled_subtree ||
      !attrs.interaction_info().interaction_disabled_reasons().empty()) {
    return base::unexpected(LinkDisqualificationReason::kInteractionDisabled);
  }

  // Blink only populates `aria_role` when an explicit `role="..."` attribute is
  // present. Use a strict allowlist so disguised widget anchors such as
  // `role="button"`, `role="menuitem"`, `role="checkbox"`, or `role="treeitem"`
  // are all disqualified.
  if (attrs.has_aria_role() &&
      attrs.aria_role() != optimization_guide::proto::AX_ROLE_LINK) {
    return base::unexpected(LinkDisqualificationReason::kInteractiveAriaRole);
  }

  if (std::ranges::any_of(attrs.interaction_info().clickability_reasons(),
                          &IsDisallowedInteractiveWidgetClickabilityReason)) {
    return base::unexpected(LinkDisqualificationReason::kInteractiveAriaRole);
  }

  GURL target_url(attrs.anchor_data().url());
  if (!target_url.is_valid() || target_url.has_username() ||
      target_url.has_password()) {
    return base::unexpected(LinkDisqualificationReason::kMissingOrInvalidUrl);
  }
  if (!target_url.SchemeIsHTTPOrHTTPS()) {
    return base::unexpected(LinkDisqualificationReason::kDisallowedScheme);
  }

  return target_url;
}

std::string_view ToStringView(LinkDisqualificationReason reason) {
  switch (reason) {
    case LinkDisqualificationReason::kNotAnchor:
      return "not_anchor";
    case LinkDisqualificationReason::kInteractionDisabled:
      return "interaction_disabled";
    case LinkDisqualificationReason::kInteractiveAriaRole:
      return "interactive_aria_role";
    case LinkDisqualificationReason::kMissingOrInvalidUrl:
      return "missing_or_invalid_url";
    case LinkDisqualificationReason::kDisallowedScheme:
      return "disallowed_scheme";
  }
}

}  // namespace ttc
