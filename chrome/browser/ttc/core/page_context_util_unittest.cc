// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/page_context_util.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/ttc/app/public/page_context_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "url/gurl.h"

namespace ttc {
namespace {

class PageContextUtilTest : public testing::Test {
 protected:
  void TearDown() override {
    // `SafetyListManager` is a process-wide singleton; clear any test
    // overrides.
    actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                    "{}");
  }

  std::optional<PageRestrictionReason> GetRestriction(
      const GURL& url,
      const actor::EnterprisePolicyChecker* enterprise_policy_checker =
          nullptr) {
    return GetRestrictionWithMetadata(url, /*page_metadata=*/nullptr,
                                      enterprise_policy_checker);
  }

  std::optional<PageRestrictionReason> GetRestrictionWithMetadata(
      const GURL& url,
      blink::mojom::PageMetadataPtr page_metadata,
      const actor::EnterprisePolicyChecker* enterprise_policy_checker =
          nullptr) {
    base::test::TestFuture<std::optional<PageRestrictionReason>> restriction;
    GetPageRestrictionForUrl(url, enterprise_policy_checker,
                             std::move(page_metadata),
                             restriction.GetCallback());
    return restriction.Get();
  }

 private:
  base::test::TaskEnvironment task_environment_;
  ScopedTestPageContextEligibility test_eligibility_;
};

// HTTP(S) pages and the New Tab Page are supported.
class SupportedUrlTest : public PageContextUtilTest,
                         public testing::WithParamInterface<std::string_view> {
};

TEST_P(SupportedUrlTest, IsSupported) {
  const GURL url(GetParam());
  EXPECT_EQ(GetPageRestrictionForUrlSync(url, nullptr), std::nullopt);
  EXPECT_EQ(GetRestriction(url), std::nullopt);
}

INSTANTIATE_TEST_SUITE_P(All,
                         SupportedUrlTest,
                         testing::Values("http://example.com/",
                                         "https://example.com/path?q=1#ref",
                                         "http://127.0.0.1:8080/",
                                         "chrome://newtab/",
                                         "chrome://new-tab-page/",
                                         "chrome://new-tab-page-third-party/"));

// All other schemes, including non-NTP chrome:// pages, are unsupported.
class UnsupportedUrlTest
    : public PageContextUtilTest,
      public testing::WithParamInterface<std::string_view> {};

TEST_P(UnsupportedUrlTest, IsNotSupported) {
  const GURL url(GetParam());
  EXPECT_EQ(GetPageRestrictionForUrlSync(url, nullptr),
            PageRestrictionReason::kUnsupportedScheme);
  EXPECT_EQ(GetRestriction(url), PageRestrictionReason::kUnsupportedScheme);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    UnsupportedUrlTest,
    testing::Values(
        "chrome://settings/",
        "chrome://version/",
        "chrome://newtab-not-really/",
        "chrome-untrusted://new-tab-page/",
        "file:///tmp/index.html",
        "javascript:alert(1)",
        "about:blank",
        "data:text/html,hello",
        "blob:https://example.com/0b1c2d3e-4f50-6172-8394-a5b6c7d8e9f0",
        "chrome-extension://abcdefghijklmnopabcdefghijklmnop/page.html",
        "ftp://example.com/",
        "",
        "not a url"));

// HTTP(S) URLs for which the actor safety lists block a navigation from the URL
// to itself are unsupported.
TEST_F(PageContextUtilTest, SafetyLists) {
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  R"json(
    {
      "navigation_allowed": [
        { "from": "*", "to": "[*.]allowed.blocked.com" }
      ],
      "navigation_blocked": [
        { "from": "*", "to": "[*.]blocked.com" },
        { "from": "[*.]other.com", "to": "[*.]cross-origin-only.com" }
      ]
    }
  )json");

  EXPECT_EQ(
      GetPageRestrictionForUrlSync(GURL("https://blocked.com/path"), nullptr),
      std::nullopt);
  EXPECT_EQ(GetRestriction(GURL("https://blocked.com/path")),
            PageRestrictionReason::kSafetyPolicy);
  EXPECT_EQ(GetRestriction(GURL("https://allowed.blocked.com/path")),
            std::nullopt);
  EXPECT_EQ(GetRestriction(GURL("https://cross-origin-only.com/path")),
            std::nullopt);
  EXPECT_EQ(GetRestriction(GURL("https://unlisted.com/path")), std::nullopt);
}

// URLs for which enterprise policy explicitly blocks actuation are unsupported.
TEST_F(PageContextUtilTest, EnterprisePolicy) {
  const GURL allowed_url("https://allowed.example.com/path");
  const GURL blocked_url("https://blocked.example.com/path");

  actor::MockPolicyChecker policy_checker(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);

  EXPECT_EQ(GetPageRestrictionForUrlSync(blocked_url, &policy_checker),
            PageRestrictionReason::kEnterprisePolicy);
  EXPECT_EQ(GetRestriction(blocked_url, &policy_checker),
            PageRestrictionReason::kEnterprisePolicy);

  policy_checker.set_reason(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);
  EXPECT_EQ(GetPageRestrictionForUrlSync(allowed_url, &policy_checker),
            std::nullopt);
  EXPECT_EQ(GetRestriction(allowed_url, &policy_checker), std::nullopt);

  policy_checker.set_reason(
      actor::EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
  EXPECT_EQ(GetRestriction(allowed_url, &policy_checker), std::nullopt);

  // Unsupported schemes remain unsupported even if enterprise policy allows
  // them.
  EXPECT_EQ(GetRestriction(GURL("chrome://settings/"), &policy_checker),
            PageRestrictionReason::kUnsupportedScheme);
}

// Enterprise policy takes precedence over safety lists.
TEST_F(PageContextUtilTest, EnterprisePolicyAndSafetyListInteraction) {
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  R"json(
    {
      "navigation_blocked": [
        { "from": "*", "to": "[*.]safetylist-blocked.com" }
      ]
    }
  )json");

  const GURL safety_blocked_url("https://safetylist-blocked.com/path");
  const GURL safety_allowed_url("https://safetylist-allowed.com/path");

  actor::MockPolicyChecker policy_checker(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);

  // Enterprise policy block overrides safety list allow.
  EXPECT_EQ(GetRestriction(safety_allowed_url, &policy_checker),
            PageRestrictionReason::kEnterprisePolicy);

  // Enterprise policy block also blocks safety list blocked URLs.
  EXPECT_EQ(GetRestriction(safety_blocked_url, &policy_checker),
            PageRestrictionReason::kEnterprisePolicy);

  // When enterprise policy does not block, safety list blocks still apply.
  policy_checker.set_reason(
      actor::EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
  EXPECT_EQ(GetRestriction(safety_blocked_url, &policy_checker),
            PageRestrictionReason::kSafetyPolicy);
  EXPECT_EQ(GetRestriction(safety_allowed_url, &policy_checker), std::nullopt);
  EXPECT_EQ(GetRestriction(GURL("chrome://settings/"), &policy_checker),
            PageRestrictionReason::kUnsupportedScheme);

  // Enterprise policy allowlist overrides safety list blocks.
  policy_checker.set_reason(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);
  EXPECT_EQ(GetRestriction(safety_blocked_url, &policy_checker), std::nullopt);
  EXPECT_EQ(GetRestriction(GURL("chrome://settings/"), &policy_checker),
            PageRestrictionReason::kUnsupportedScheme);
}

// `GetPageRestrictionForNavigation()` checks pair-scoped `from -> to` safety
// list rules and invokes `callback` asynchronously even on sync decisions.
TEST_F(PageContextUtilTest, SafetyListsPairScoped) {
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  R"json(
    {
      "navigation_allowed": [
        { "from": "[*.]trusted.com", "to": "[*.]wildcard-blocked.com" }
      ],
      "navigation_blocked": [
        { "from": "[*.]source.com", "to": "[*.]target.com" },
        { "from": "*", "to": "[*.]wildcard-blocked.com" }
      ]
    }
  )json");

  auto get_pair = [](const GURL& source, const GURL& dest,
                     const actor::EnterprisePolicyChecker* policy_checker =
                         nullptr) {
    base::test::TestFuture<std::optional<PageRestrictionReason>> restriction;
    GetPageRestrictionForNavigation(source, dest, policy_checker,
                                    restriction.GetCallback());
    EXPECT_FALSE(restriction.IsReady());
    return restriction.Get();
  };

  EXPECT_EQ(get_pair(GURL("https://source.com/a"), GURL("https://target.com/")),
            PageRestrictionReason::kSafetyPolicy);
  EXPECT_EQ(get_pair(GURL("https://other.com/a"), GURL("https://target.com/")),
            std::nullopt);
  EXPECT_EQ(get_pair(GURL("https://trusted.com/a"),
                     GURL("https://wildcard-blocked.com/")),
            std::nullopt);
  EXPECT_EQ(get_pair(GURL("https://untrusted.com/a"),
                     GURL("https://wildcard-blocked.com/")),
            PageRestrictionReason::kSafetyPolicy);
  EXPECT_EQ(get_pair(GURL("https://source.com/a"), GURL("chrome://settings/")),
            PageRestrictionReason::kUnsupportedScheme);

  actor::MockPolicyChecker allow_checker(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);
  EXPECT_EQ(get_pair(GURL("https://source.com/a"), GURL("https://target.com/"),
                     &allow_checker),
            std::nullopt);
  EXPECT_EQ(get_pair(GURL("https://source.com/a"), GURL("chrome://settings/"),
                     &allow_checker),
            PageRestrictionReason::kUnsupportedScheme);

  actor::MockPolicyChecker block_checker(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);
  EXPECT_EQ(get_pair(GURL("https://trusted.com/a"),
                     GURL("https://wildcard-blocked.com/"), &block_checker),
            PageRestrictionReason::kEnterprisePolicy);
}

// `GetPageRestrictionForUrl()` checks `PageContextEligibility` for both
// null-metadata (`CheckPageEligibility()`) and extracted-metadata
// (`IsPageContextEligible()`) calls, failing open on `kConditionalOnMetaTags`
// and deferring to enterprise policy precedence.
class PageContextEligibilityUrlAndPolicyTest
    : public PageContextUtilTest,
      public testing::WithParamInterface<bool> {
 protected:
  blink::mojom::PageMetadataPtr MakeMetadata() const {
    return GetParam() ? blink::mojom::PageMetadata::New() : nullptr;
  }
};

TEST_P(PageContextEligibilityUrlAndPolicyTest,
       ChecksEligibilityAndRespectsEnterprisePolicy) {
  const GURL allowed_url("https://allowed.com/page");
  const GURL conditional_url("https://conditional.com/page");
  const GURL ineligible_url("https://ineligible.com/page");
  const GURL ineligible_path_url("https://allowed.com/ineligible-path");

  EXPECT_EQ(GetPageRestrictionForUrlSync(ineligible_url, nullptr),
            std::nullopt);
  EXPECT_EQ(GetRestrictionWithMetadata(allowed_url, MakeMetadata()),
            std::nullopt);
  EXPECT_EQ(GetRestrictionWithMetadata(conditional_url, MakeMetadata()),
            std::nullopt);
  EXPECT_EQ(GetRestrictionWithMetadata(ineligible_url, MakeMetadata()),
            PageRestrictionReason::kSafetyPolicy);
  EXPECT_EQ(GetRestrictionWithMetadata(ineligible_path_url, MakeMetadata()),
            PageRestrictionReason::kSafetyPolicy);

  actor::MockPolicyChecker policy_checker(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);
  EXPECT_EQ(GetRestrictionWithMetadata(ineligible_url, MakeMetadata(),
                                       &policy_checker),
            PageRestrictionReason::kEnterprisePolicy);

  // Enterprise policy allowlist overrides actor safety lists, not
  // `PageContextEligibility`.
  policy_checker.set_reason(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);
  EXPECT_EQ(GetRestrictionWithMetadata(ineligible_url, MakeMetadata(),
                                       &policy_checker),
            PageRestrictionReason::kSafetyPolicy);
  EXPECT_EQ(GetRestrictionWithMetadata(ineligible_path_url, MakeMetadata(),
                                       &policy_checker),
            PageRestrictionReason::kSafetyPolicy);
}

INSTANTIATE_TEST_SUITE_P(All,
                         PageContextEligibilityUrlAndPolicyTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "WithMetadata" : "NullMetadata";
                         });

// Passing extracted `PageMetadata` blocks an otherwise allowed main frame when
// it contains an ineligible subframe.
TEST_F(PageContextUtilTest,
       PageContextEligibilityBlocksIneligibleSubframeWithMetadata) {
  const GURL allowed_url("https://allowed.com/page");
  auto subframe_ineligible = blink::mojom::PageMetadata::New();
  auto main_frame = blink::mojom::FrameMetadata::New();
  main_frame->url = allowed_url;
  auto subframe = blink::mojom::FrameMetadata::New();
  subframe->url = GURL("https://ineligible.com/embed");
  subframe_ineligible->frame_metadata.push_back(std::move(main_frame));
  subframe_ineligible->frame_metadata.push_back(std::move(subframe));
  EXPECT_EQ(
      GetRestrictionWithMetadata(allowed_url, std::move(subframe_ineligible)),
      PageRestrictionReason::kSafetyPolicy);
}

// Passing extracted `PageMetadata` evaluates meta tags via
// `IsPageContextEligible()`.
TEST_F(PageContextUtilTest, PageContextEligibilityEvaluatesMetaTags) {
  const GURL allowed_url("https://allowed.com/page");

  auto blocked_meta = blink::mojom::PageMetadata::New();
  auto blocked_frame = blink::mojom::FrameMetadata::New();
  blocked_frame->url = allowed_url;
  auto tag = blink::mojom::MetaTag::New();
  tag->name = "block-context";
  tag->content = "true";
  blocked_frame->meta_tags.push_back(std::move(tag));
  blocked_meta->frame_metadata.push_back(std::move(blocked_frame));
  EXPECT_EQ(GetRestrictionWithMetadata(allowed_url, std::move(blocked_meta)),
            PageRestrictionReason::kSafetyPolicy);

  auto allowed_meta = blink::mojom::PageMetadata::New();
  auto allowed_frame = blink::mojom::FrameMetadata::New();
  allowed_frame->url = allowed_url;
  allowed_meta->frame_metadata.push_back(std::move(allowed_frame));
  EXPECT_EQ(GetRestrictionWithMetadata(allowed_url, std::move(allowed_meta)),
            std::nullopt);
}

// Actor safety-list allow rules do not bypass `PageContextEligibility`, and
// safety-list block rules still restrict eligible pages.
TEST_F(PageContextUtilTest, SafetyListAndPageContextEligibilityInteraction) {
  // Use unique hostnames so rules do not interact with other tests.
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  R"json(
    {
      "navigation_allowed": [
        { "from": "*", "to": "[*.]safetylist-allowed-ineligible.com" }
      ],
      "navigation_blocked": [
        { "from": "*", "to": "[*.]safetylist-blocked-eligible.com" }
      ]
    }
  )json");

  const GURL allowed_but_ineligible(
      "https://safetylist-allowed-ineligible.com/path");
  const GURL blocked_but_eligible(
      "https://safetylist-blocked-eligible.com/path");

  EXPECT_EQ(GetRestriction(allowed_but_ineligible),
            PageRestrictionReason::kSafetyPolicy);
  EXPECT_EQ(GetRestrictionWithMetadata(allowed_but_ineligible,
                                       blink::mojom::PageMetadata::New()),
            PageRestrictionReason::kSafetyPolicy);

  EXPECT_EQ(GetRestriction(blocked_but_eligible),
            PageRestrictionReason::kSafetyPolicy);
  EXPECT_EQ(GetRestrictionWithMetadata(blocked_but_eligible,
                                       blink::mojom::PageMetadata::New()),
            PageRestrictionReason::kSafetyPolicy);
}

// Enterprise policy allowlist overrides actor safety-list blocks, but does not
// bypass `PageContextEligibility` for ineligible subframes or opt-out meta
// tags.
TEST_F(PageContextUtilTest,
       EnterpriseAllowlistDoesNotBypassPageContextEligibilityMetadata) {
  const GURL allowed_url("https://allowed.com/page");
  actor::MockPolicyChecker allow_checker(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);

  auto subframe_ineligible = blink::mojom::PageMetadata::New();
  auto main_frame = blink::mojom::FrameMetadata::New();
  main_frame->url = allowed_url;
  auto subframe = blink::mojom::FrameMetadata::New();
  subframe->url = GURL("https://ineligible.com/embed");
  subframe_ineligible->frame_metadata.push_back(std::move(main_frame));
  subframe_ineligible->frame_metadata.push_back(std::move(subframe));
  EXPECT_EQ(GetRestrictionWithMetadata(
                allowed_url, std::move(subframe_ineligible), &allow_checker),
            PageRestrictionReason::kSafetyPolicy);

  auto blocked_meta = blink::mojom::PageMetadata::New();
  auto blocked_frame = blink::mojom::FrameMetadata::New();
  blocked_frame->url = allowed_url;
  auto tag = blink::mojom::MetaTag::New();
  tag->name = "block-context";
  tag->content = "true";
  blocked_frame->meta_tags.push_back(std::move(tag));
  blocked_meta->frame_metadata.push_back(std::move(blocked_frame));
  EXPECT_EQ(GetRestrictionWithMetadata(allowed_url, std::move(blocked_meta),
                                       &allow_checker),
            PageRestrictionReason::kSafetyPolicy);
}

}  // namespace
}  // namespace ttc
