// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/click_link_policy.h"

#include <algorithm>
#include <optional>
#include <string_view>

#include "base/memory/raw_ref.h"
#include "base/types/expected.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "url/gurl.h"

namespace ttc {

namespace {

using optimization_guide::proto::AnnotatedPageContent;
using optimization_guide::proto::ContentAttributes;
using optimization_guide::proto::ContentNode;

bool HasInheritableIframeDisabledReason(const ContentAttributes& attrs) {
  return std::ranges::any_of(
      attrs.interaction_info().interaction_disabled_reasons(), [](int reason) {
        switch (reason) {
          case optimization_guide::proto::
              INTERACTION_DISABLED_REASON_POINTER_EVENTS_NONE:
          case optimization_guide::proto::
              INTERACTION_DISABLED_REASON_ARIA_HIDDEN:
          case optimization_guide::proto::
              INTERACTION_DISABLED_REASON_ARIA_DISABLED:
            return true;
          default:
            return false;
        }
      });
}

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

std::optional<ResolvedApcNode> FindTargetNodeRecursive(
    const ContentNode& current_node,
    std::string_view current_doc_id,
    std::string_view target_document_identifier,
    int target_dom_node_id,
    bool in_disabled_subtree) {
  const ContentAttributes& attrs = current_node.content_attributes();

  if (attrs.common_ancestor_dom_node_id() == target_dom_node_id &&
      current_doc_id == target_document_identifier) {
    return ResolvedApcNode{
        .node = raw_ref(current_node),
        .in_disabled_subtree = in_disabled_subtree,
    };
  }

  bool child_in_disabled_subtree = in_disabled_subtree;
  if (attrs.attribute_type() ==
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
    current_doc_id = attrs.iframe_data()
                         .frame_data()
                         .document_identifier()
                         .serialized_token();
    if (current_doc_id.empty()) {
      // Never recurse into a redacted or unidentified iframe subtree under the
      // parent's document identifier.
      return std::nullopt;
    }
    child_in_disabled_subtree =
        in_disabled_subtree || HasInheritableIframeDisabledReason(attrs);
  }

  for (const ContentNode& child : current_node.children_nodes()) {
    if (std::optional<ResolvedApcNode> found = FindTargetNodeRecursive(
            child, current_doc_id, target_document_identifier,
            target_dom_node_id, child_in_disabled_subtree)) {
      return found;
    }
  }
  return std::nullopt;
}

}  // namespace

std::optional<ResolvedApcNode> FindTargetNodeInApc(
    const AnnotatedPageContent& apc,
    std::string_view document_identifier,
    int dom_node_id) {
  if (apc.mode() != optimization_guide::proto::
                        ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS ||
      document_identifier.empty() || dom_node_id <= 0) {
    return std::nullopt;
  }

  // Only inspect popup content when its opener document matches the caller's
  // `document_identifier`. `optimization_guide::FindNodeWithID()` passes
  // `opener_document_id()` as `target_document_identifier`, ignoring the
  // caller's `document_identifier` on popup lookups. Both Blink and the browser
  // APC converter omit `popup_window` when `kAIPageContentIncludePopupWindows`
  // is disabled.
  // TODO(b/560191163): Upstream popup document-ID enforcement, unidentified
  // iframe pruning, and disabled-iframe tracking to
  // `optimization_guide::FindNodeWithID()`.
  if (apc.popup_window().opener_document_id().serialized_token() ==
      document_identifier) {
    if (std::optional<ResolvedApcNode> found = FindTargetNodeRecursive(
            apc.popup_window().root_node(), document_identifier,
            document_identifier, dom_node_id, /*in_disabled_subtree=*/false)) {
      return found;
    }
  }

  const std::string_view main_doc_id =
      apc.main_frame_data().document_identifier().serialized_token();
  if (main_doc_id.empty()) {
    return std::nullopt;
  }
  return FindTargetNodeRecursive(apc.root_node(), main_doc_id,
                                 document_identifier, dom_node_id,
                                 /*in_disabled_subtree=*/false);
}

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
