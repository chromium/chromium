// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_TEST_PROVIDERS_INTELLIGENCE_PROTO_WRAPPERS_TEST_PAGE_CONTEXT_WRAPPER_API_H_
#define IOS_CHROME_TEST_PROVIDERS_INTELLIGENCE_PROTO_WRAPPERS_TEST_PAGE_CONTEXT_WRAPPER_API_H_

#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/containers/span.h"
#import "base/functional/callback_forward.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"

class GURL;

namespace ios::provider::test {

// Overrides the return value of `ios::provider::IsProtectedUrl()` in tests.
void SetProtectedUrlForTesting(bool is_protected);

// Overrides `ios::provider::IsProtectedUrl()` with a per-URL predicate in
// tests. Pass a null callback to clear.
void SetProtectedUrlCallbackForTesting(
    base::RepeatingCallback<bool(const GURL&)> callback);

// Overrides `ios::provider::GetPageContextEligibilityMetaTagNames()` in tests.
// Clears any callback set via
// `SetPageContextEligibilityMetaTagNamesCallbackForTesting()`. Pass an empty
// vector to clear.
void SetPageContextEligibilityMetaTagNamesForTesting(
    std::vector<std::string> meta_tag_names);

// Overrides `ios::provider::GetPageContextEligibilityMetaTagNames()` with a
// per-URL callback in tests. Clears any list set via
// `SetPageContextEligibilityMetaTagNamesForTesting()`. Pass a null callback
// to clear.
void SetPageContextEligibilityMetaTagNamesCallbackForTesting(
    base::RepeatingCallback<std::vector<std::string>(const GURL&)> callback);

// Overrides `ios::provider::IsPageContextEligible()` in tests. Pass a null
// callback to clear (default returns `!IsProtectedUrl(url)`).
void SetPageContextEligibilityCallbackForTesting(
    base::RepeatingCallback<
        bool(const GURL&,
             std::optional<base::span<const PageContextMetaTag>>,
             std::string_view)> callback);

// Resets all `PageContextWrapper` provider test overrides (protected URL
// flags/callbacks, eligibility meta tag names/callbacks, and eligibility
// callback).
void ResetPageContextWrapperApiForTesting();

}  // namespace ios::provider::test

#endif  // IOS_CHROME_TEST_PROVIDERS_INTELLIGENCE_PROTO_WRAPPERS_TEST_PAGE_CONTEXT_WRAPPER_API_H_
