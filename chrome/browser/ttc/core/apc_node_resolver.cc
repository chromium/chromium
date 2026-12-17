// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/apc_node_resolver.h"

#include <algorithm>
#include <optional>
#include <string_view>

#include "base/memory/raw_ref.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"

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

std::optional<ResolvedApcNode> FindTargetNodeRecursive(
    const ContentNode& current_node,
    std::string_view current_doc_id,
    std::string_view target_document_identifier,
    int target_dom_node_id,
    bool in_disabled_subtree,
    const ContentNode* enclosing_search_container) {
  const ContentAttributes& attrs = current_node.content_attributes();

  if (attrs.common_ancestor_dom_node_id() == target_dom_node_id &&
      current_doc_id == target_document_identifier) {
    return ResolvedApcNode{
        .node = raw_ref(current_node),
        .in_disabled_subtree = in_disabled_subtree,
        .search_container = enclosing_search_container,
    };
  }

  bool child_in_disabled_subtree = in_disabled_subtree;
  const ContentNode* child_search_container =
      std::ranges::contains(attrs.annotated_roles(),
                            optimization_guide::proto::ANNOTATED_ROLE_SEARCH)
          ? &current_node
          : enclosing_search_container;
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
    child_search_container = nullptr;
  }

  for (const ContentNode& child : current_node.children_nodes()) {
    if (std::optional<ResolvedApcNode> found = FindTargetNodeRecursive(
            child, current_doc_id, target_document_identifier,
            target_dom_node_id, child_in_disabled_subtree,
            child_search_container)) {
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
            document_identifier, dom_node_id, /*in_disabled_subtree=*/false,
            /*enclosing_search_container=*/nullptr)) {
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
                                 /*in_disabled_subtree=*/false,
                                 /*enclosing_search_container=*/nullptr);
}

}  // namespace ttc
