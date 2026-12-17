// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_APC_NODE_RESOLVER_H_
#define CHROME_BROWSER_TTC_CORE_APC_NODE_RESOLVER_H_

#include <optional>
#include <string_view>

#include "base/compiler_specific.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"

namespace optimization_guide::proto {
class AnnotatedPageContent;
class ContentNode;
}  // namespace optimization_guide::proto

namespace ttc {

// Result of looking up a target DOM node in an `AnnotatedPageContent` tree.
// `node` borrows from the source `AnnotatedPageContent`, which must outlive
// this struct without mutation.
struct ResolvedApcNode {
  raw_ref<const optimization_guide::proto::ContentNode> node;
  // True if an ancestor `<iframe>` carries an inheritable interaction-disabled
  // reason (`pointer-events: none`, `aria-hidden`, or `aria-disabled`).
  bool in_disabled_subtree = false;
  // Nearest same-document ancestor search container (`<search>` or
  // `role="search"`), or null if none. Resets when crossing an `<iframe>`
  // boundary. Borrows from the source `AnnotatedPageContent`.
  raw_ptr<const optimization_guide::proto::ContentNode> search_container =
      nullptr;
};

// Looks up `(document_identifier, dom_node_id)` in an actionable `apc`
// snapshot, enforcing an exact `document_identifier` match (including for
// `popup_window` entries), refusing to descend into redacted or unidentified
// `<iframe>` subtrees, and propagating inheritable disabled `<iframe>` states.
// Returns `std::nullopt` if `apc.mode()` is not
// `ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS`, `document_identifier` is
// empty, `dom_node_id <= 0`, or no matching node exists.
std::optional<ResolvedApcNode> FindTargetNodeInApc(
    const optimization_guide::proto::AnnotatedPageContent& apc LIFETIME_BOUND,
    std::string_view document_identifier,
    int dom_node_id);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_APC_NODE_RESOLVER_H_
