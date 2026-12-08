// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OMNIBOX_BROWSER_SUGGEST_TEMPLATE_INFO_MOJO_UTILS_H_
#define COMPONENTS_OMNIBOX_BROWSER_SUGGEST_TEMPLATE_INFO_MOJO_UTILS_H_

#include "components/omnibox/browser/suggest_template_info.mojom.h"

struct AutocompleteMatch;

namespace omnibox {
class SuggestTemplateInfo;
}  // namespace omnibox

namespace suggest_template_info {

// Creates a `SuggestTemplateInfo` Mojom object directly from a server-provided
// `proto` without match-level normalization (such as resolving
// `swap_contents_and_description` or filtering images). Callers that have an
// `AutocompleteMatch` should use the `AutocompleteMatch` overload below.
mojom::SuggestTemplateInfoPtr CreateSuggestTemplateInfo(
    const omnibox::SuggestTemplateInfo& proto);

// Creates the `SuggestTemplateInfo` Mojom object to render `match` with,
// normalizing text, placement, and image fields from `match`.
mojom::SuggestTemplateInfoPtr CreateSuggestTemplateInfo(
    const AutocompleteMatch& match);

}  // namespace suggest_template_info

#endif  // COMPONENTS_OMNIBOX_BROWSER_SUGGEST_TEMPLATE_INFO_MOJO_UTILS_H_
