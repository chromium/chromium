// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_CLICK_LINK_POLICY_H_
#define CHROME_BROWSER_TTC_CORE_CLICK_LINK_POLICY_H_

#include <optional>
#include <string_view>

#include "base/compiler_specific.h"
#include "base/memory/raw_ref.h"
#include "base/types/expected.h"
#include "url/gurl.h"

namespace optimization_guide::proto {
class AnnotatedPageContent;
class ContentNode;
}  // namespace optimization_guide::proto

namespace ttc {

// Reason a target node from an actionable `AnnotatedPageContent` snapshot is
// not eligible for autonomous safe-link navigation.
enum class LinkDisqualificationReason {
  kNotAnchor,
  kInteractionDisabled,
  kInteractiveAriaRole,
  kMissingOrInvalidUrl,
  kDisallowedScheme,
};

// Result of looking up a target DOM node in an `AnnotatedPageContent` tree.
// `node` borrows from the source `AnnotatedPageContent`, which must outlive
// this struct without mutation.
struct ResolvedApcNode {
  raw_ref<const optimization_guide::proto::ContentNode> node;
  // True if an ancestor `<iframe>` carries an inheritable interaction-disabled
  // reason (`pointer-events: none`, `aria-hidden`, or `aria-disabled`).
  bool in_disabled_subtree = false;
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

// Deterministically evaluates whether `resolved_node` from an actionable
// `AnnotatedPageContent` snapshot is an enabled HTTP/HTTPS `<a>` link eligible
// for autonomous navigation without HOTL confirmation (b/560191399).
//
// Returns the resolved destination `GURL` on success, or the first reason the
// target is disqualified. Rejects target URLs that are invalid, use embedded
// credentials, or use non-HTTP(S) schemes.
//
// Visibility and occlusion checks are intentionally out of scope for APC-based
// policy evaluation (b/539927478). Same-document and fragment-link filtering
// (such as bare `#` or `#/` hash routes) and SPA `history.pushState()` links
// are also deferred pending security review. Other known blind spots:
// `<a download>` (crbug.com/382119737), `<a ping>`,
// `Content-Disposition: attachment`, and delegated ancestor `click` listeners.
// `<svg><a>` and `<area>` do not emit `CONTENT_ATTRIBUTE_ANCHOR` (returning
// `kNotAnchor`).
base::expected<GURL, LinkDisqualificationReason> QualifySafeLink(
    const ResolvedApcNode& resolved_node);

// Returns a stable snake_case identifier for journaling `reason`.
std::string_view ToStringView(LinkDisqualificationReason reason);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_CLICK_LINK_POLICY_H_
