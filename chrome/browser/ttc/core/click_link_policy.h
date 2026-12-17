// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_CLICK_LINK_POLICY_H_
#define CHROME_BROWSER_TTC_CORE_CLICK_LINK_POLICY_H_

#include <string_view>

#include "base/types/expected.h"
#include "url/gurl.h"

namespace ttc {

struct ResolvedApcNode;

// Reason a target node from an actionable `AnnotatedPageContent` snapshot is
// not eligible for autonomous safe-link navigation.
enum class LinkDisqualificationReason {
  kNotAnchor,
  kInteractionDisabled,
  kInteractiveAriaRole,
  kMissingOrInvalidUrl,
  kDisallowedScheme,
};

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
