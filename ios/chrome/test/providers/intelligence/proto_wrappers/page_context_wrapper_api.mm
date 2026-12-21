// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"

#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/containers/span.h"
#import "base/functional/callback.h"
#import "base/no_destructor.h"
#import "ios/chrome/test/providers/intelligence/proto_wrappers/test_page_context_wrapper_api.h"
#import "url/gurl.h"

namespace {

// Test detach script snippet controlled via `window.__gCrWeb.pageContext`.
constexpr char16_t kTestShouldDetachPageContextScript[] = uR"JS(
  if (window.__gCrWeb && window.__gCrWeb.pageContext) {
    if (typeof window.__gCrWeb.pageContext.shouldDetach === 'boolean') {
      return window.__gCrWeb.pageContext.shouldDetach;
    }
    if (window.__gCrWeb.pageContext.shouldTimeout) {
      while (true) {}
    }
  }
  return false;
)JS";

// Value returned by `IsProtectedUrl()`, overridden via
// `SetProtectedUrlForTesting()`.
bool g_is_protected_url_for_testing = false;

base::RepeatingCallback<bool(const GURL&)>& ProtectedUrlCallback() {
  static base::NoDestructor<base::RepeatingCallback<bool(const GURL&)>>
      callback;
  return *callback;
}

std::vector<std::string>& EligibilityMetaTagNamesForTesting() {
  static base::NoDestructor<std::vector<std::string>> names;
  return *names;
}

base::RepeatingCallback<std::vector<std::string>(const GURL&)>&
EligibilityMetaTagNamesCallback() {
  static base::NoDestructor<
      base::RepeatingCallback<std::vector<std::string>(const GURL&)>>
      callback;
  return *callback;
}

base::RepeatingCallback<
    bool(const GURL&,
         std::optional<base::span<const ios::provider::PageContextMetaTag>>,
         std::string_view)>&
PageContextEligibilityCallback() {
  static base::NoDestructor<base::RepeatingCallback<bool(
      const GURL&,
      std::optional<base::span<const ios::provider::PageContextMetaTag>>,
      std::string_view)>>
      callback;
  return *callback;
}

}  // namespace

namespace ios::provider {

namespace test {

void SetProtectedUrlForTesting(bool is_protected) {
  g_is_protected_url_for_testing = is_protected;
  ProtectedUrlCallback().Reset();
}

void SetProtectedUrlCallbackForTesting(
    base::RepeatingCallback<bool(const GURL&)> callback) {
  g_is_protected_url_for_testing = false;
  ProtectedUrlCallback() = std::move(callback);
}

void SetPageContextEligibilityMetaTagNamesForTesting(
    std::vector<std::string> meta_tag_names) {
  EligibilityMetaTagNamesForTesting() = std::move(meta_tag_names);
  EligibilityMetaTagNamesCallback().Reset();
}

void SetPageContextEligibilityMetaTagNamesCallbackForTesting(
    base::RepeatingCallback<std::vector<std::string>(const GURL&)> callback) {
  EligibilityMetaTagNamesForTesting().clear();
  EligibilityMetaTagNamesCallback() = std::move(callback);
}

void SetPageContextEligibilityCallbackForTesting(
    base::RepeatingCallback<
        bool(const GURL&,
             std::optional<base::span<const PageContextMetaTag>>,
             std::string_view)> callback) {
  PageContextEligibilityCallback() = std::move(callback);
}

void ResetPageContextWrapperApiForTesting() {
  g_is_protected_url_for_testing = false;
  ProtectedUrlCallback().Reset();
  EligibilityMetaTagNamesForTesting().clear();
  EligibilityMetaTagNamesCallback().Reset();
  PageContextEligibilityCallback().Reset();
}

}  // namespace test

bool IsProtectedUrl(const GURL& url) {
  const auto& callback = ProtectedUrlCallback();
  if (callback) {
    return callback.Run(url);
  }
  return g_is_protected_url_for_testing;
}

std::u16string GetPageContextShouldDetachScript() {
  return kTestShouldDetachPageContextScript;
}

std::vector<std::string> GetPageContextEligibilityMetaTagNames(
    const GURL& url) {
  const auto& callback = EligibilityMetaTagNamesCallback();
  if (callback) {
    return callback.Run(url);
  }
  return EligibilityMetaTagNamesForTesting();
}

bool IsPageContextEligible(
    const GURL& url,
    std::optional<base::span<const PageContextMetaTag>> meta_tags,
    std::string_view account_email) {
  const auto& callback = PageContextEligibilityCallback();
  if (callback) {
    return callback.Run(url, meta_tags, account_email);
  }
  return !IsProtectedUrl(url);
}

}  // namespace ios::provider
