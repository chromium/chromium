// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_PUBLIC_PROVIDER_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_WRAPPER_API_H_
#define IOS_PUBLIC_PROVIDER_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_WRAPPER_API_H_

#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/containers/span.h"

class GURL;

namespace ios::provider {

// A `<meta name="..." content="...">` element extracted from a frame's DOM.
struct PageContextMetaTag {
  std::string name;
  std::string content;
};

// Returns true if `url` is protected and its page context must not be
// extracted.
bool IsProtectedUrl(const GURL& url);

// Returns the JavaScript snippet body that evaluates whether PageContext
// should be detached from the request for a given frame. Callers wrap this
// snippet inside a function accepting `(window, document)` (passing an empty
// object for `window` if `document.defaultView` is null), so the snippet must
// `return` a boolean.
std::u16string GetPageContextShouldDetachScript();

// Returns the lowercase `<meta>` tag names whose values should be extracted
// from a frame at `url` and passed to `IsPageContextEligible()`, or an empty
// vector when `url` requires no metadata checks. Callers should pass the
// frame's HTTP(S) URL, or its inherited security origin URL for
// `about:blank`, `about:srcdoc`, and `blob:` frames.
std::vector<std::string> GetPageContextEligibilityMetaTagNames(const GURL& url);

// Returns true if page context extraction is allowed for a frame at `url` in
// a profile signed into `account_email` (empty when signed out). Enforces
// `IsProtectedUrl(url)` in addition to metadata checks, matches tag names in
// `meta_tags` case-insensitively, and expects `url` to be the frame's HTTP(S)
// URL (or inherited security origin URL for `about:blank`, `about:srcdoc`, and
// `blob:` frames). Passing `std::nullopt` for `meta_tags` indicates that
// metadata was unavailable (e.g. failed or timed-out JS extraction, or a
// frameless page), allowing providers to fail closed on hosts requiring
// metadata; an empty span means inspection succeeded with no matching tags.
// When `account_email` is empty, frames carrying account-scoped tags are
// rejected, while frames without such tags remain allowed unless otherwise
// blocked.
bool IsPageContextEligible(
    const GURL& url,
    std::optional<base::span<const PageContextMetaTag>> meta_tags,
    std::string_view account_email);

}  // namespace ios::provider

#endif  // IOS_PUBLIC_PROVIDER_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_WRAPPER_API_H_
