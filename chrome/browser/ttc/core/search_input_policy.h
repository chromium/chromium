// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SEARCH_INPUT_POLICY_H_
#define CHROME_BROWSER_TTC_CORE_SEARCH_INPUT_POLICY_H_

namespace ttc {

struct ResolvedApcNode;

// Returns whether `resolved_node` from an actionable `AnnotatedPageContent`
// snapshot is an enabled, editable text field that identifies itself as a
// search box:
// - a `FORM_CONTROL_TYPE_INPUT_SEARCH` control (`<input type="search">` or
//   an ARIA `role="searchbox"` widget), or
// - a `FORM_CONTROL_TYPE_INPUT_TEXT` or `FORM_CONTROL_TYPE_TEXT_AREA`
//   control with `aria_role == AX_ROLE_SEARCHBOX` or inside a same-document
//   search container (`<search>` or `role="search"`) that contains a single
//   same-document text field.
//
// Submitting such a field is equivalent to navigating to the site's own
// search results, so callers can safely pass `follow_by_enter` on the
// resulting `TypeToolRequest`.
bool IsQualifyingSearchInput(const ResolvedApcNode& resolved_node);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SEARCH_INPUT_POLICY_H_
