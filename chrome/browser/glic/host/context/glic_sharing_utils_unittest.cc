// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_sharing_utils.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "net/http/http_response_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/extension_features.h"
#endif

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#endif

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
#include "chrome/browser/enterprise/data_protection/data_protection_navigation_controller.h"
#include "components/tabs/public/tab_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#endif

namespace glic {

class GlicSharingUtilsTest : public testing::Test {
 public:
  GlicSharingUtilsTest() = default;

  content::WebContents* CreateWebContents(const GURL& url) {
    content::WebContents* web_contents =
        web_contents_factory_.CreateWebContents(&profile_);
    content::WebContentsTester::For(web_contents)->NavigateAndCommit(url);
    return web_contents;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  content::TestWebContentsFactory web_contents_factory_;
};

TEST_F(GlicSharingUtilsTest, IsTabValidForSharing_HttpsUrl) {
  content::WebContents* web_contents =
      CreateWebContents(GURL("https://example.com"));
  EXPECT_TRUE(IsTabValidForSharing(web_contents));
}

TEST_F(GlicSharingUtilsTest, IsTabValidForSharing_FileUrl) {
  content::WebContents* web_contents =
      CreateWebContents(GURL("file:///tmp/test.html"));
  EXPECT_TRUE(IsTabValidForSharing(web_contents));
}

TEST_F(GlicSharingUtilsTest, IsTabValidForSharing_ChromeUINewTab) {
  content::WebContents* web_contents =
      CreateWebContents(chrome::ChromeUINewTabURLAsGURL());
  EXPECT_TRUE(IsTabValidForSharing(web_contents));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(GlicSharingUtilsTest, IsTabValidForSharing_ChromeUINativeNewTab) {
  content::WebContents* web_contents =
      CreateWebContents(GURL(chrome::kChromeUINativeNewTabURL));
  EXPECT_TRUE(IsTabValidForSharing(web_contents));
}
#endif

TEST_F(GlicSharingUtilsTest, IsTabValidForSharing_InvalidSharingPage) {
  content::WebContents* web_contents =
      CreateWebContents(GURL(chrome::kChromeUIAboutURL));
  EXPECT_FALSE(IsTabValidForSharing(web_contents));
}

TEST_F(GlicSharingUtilsTest, IsTabValidForSharing_TabInterface_HttpsUrl) {
  tabs::MockTabInterface mock_tab;
  EXPECT_CALL(mock_tab, GetURL())
      .WillRepeatedly(testing::Return(GURL("https://example.com")));
  EXPECT_TRUE(IsTabValidForSharing(&mock_tab));
}

TEST_F(GlicSharingUtilsTest, IsTabValidForSharing_TabInterface_InvalidUrl) {
  tabs::MockTabInterface mock_tab;
  EXPECT_CALL(mock_tab, GetURL())
      .WillRepeatedly(testing::Return(GURL(chrome::kChromeUIAboutURL)));
  EXPECT_FALSE(IsTabValidForSharing(&mock_tab));
}

TEST_F(GlicSharingUtilsTest, IsContextHubTopicUrl) {
  EXPECT_TRUE(IsContextHubTopicUrl(GURL("chrome://context-hub/topics")));
  EXPECT_TRUE(IsContextHubTopicUrl(GURL("chrome://context-hub/topic_details")));
  EXPECT_TRUE(
      IsContextHubTopicUrl(GURL("chrome://context-hub/topic_details?id=123")));
  EXPECT_TRUE(
      IsContextHubTopicUrl(GURL("chrome://context-hub/topic_details.html")));
  EXPECT_TRUE(IsContextHubTopicUrl(
      GURL("chrome://context-hub/topic_details.html?id=123")));

  // Non-matching paths, hosts, or schemes.
  EXPECT_FALSE(IsContextHubTopicUrl(GURL("chrome://context-hub")));
  EXPECT_FALSE(IsContextHubTopicUrl(GURL("chrome://context-hub/")));
  EXPECT_FALSE(
      IsContextHubTopicUrl(GURL("chrome://context-hub/save_to_memory_bank")));
  EXPECT_FALSE(IsContextHubTopicUrl(GURL("chrome://context-hub/invalid")));
  EXPECT_FALSE(IsContextHubTopicUrl(GURL("https://context-hub/topics")));
  EXPECT_FALSE(IsContextHubTopicUrl(GURL("chrome://other-host/topics")));
}

TEST_F(GlicSharingUtilsTest, IsTabValidForSharing_ContextHubTopicUrls) {
  content::WebContents* topics_contents =
      CreateWebContents(GURL("chrome://context-hub/topics"));
  EXPECT_TRUE(IsTabValidForSharing(topics_contents));

  content::WebContents* details_contents =
      CreateWebContents(GURL("chrome://context-hub/topic_details?id=123"));
  EXPECT_TRUE(IsTabValidForSharing(details_contents));

  content::WebContents* details_html_contents =
      CreateWebContents(GURL("chrome://context-hub/topic_details.html?id=123"));
  EXPECT_TRUE(IsTabValidForSharing(details_html_contents));

  content::WebContents* invalid_hub_contents =
      CreateWebContents(GURL("chrome://context-hub/save_to_memory_bank"));
  EXPECT_FALSE(IsTabValidForSharing(invalid_hub_contents));
}

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
TEST_F(GlicSharingUtilsTest,
       IsScreenshotBlockedByEnterprisePolicy_DataControls) {
  content::WebContents* blocked_contents =
      CreateWebContents(GURL("https://blocked.example.com/page"));
  content::WebContents* allowed_contents =
      CreateWebContents(GURL("https://allowed.example.com/page"));

  EXPECT_FALSE(IsScreenshotBlockedByEnterprisePolicy(blocked_contents));
  EXPECT_FALSE(IsScreenshotBlockedByEnterprisePolicy(allowed_contents));

  data_controls::SetDataControls(profile_.GetPrefs(), {R"({
    "sources": {
      "urls": ["blocked.example.com"]
    },
    "restrictions": [
      {"class": "SCREENSHOT", "level": "BLOCK"}
    ]
  })"});

  EXPECT_TRUE(IsScreenshotBlockedByEnterprisePolicy(blocked_contents));
  EXPECT_FALSE(IsScreenshotBlockedByEnterprisePolicy(allowed_contents));
  EXPECT_FALSE(IsScreenshotBlockedByEnterprisePolicy(nullptr));

  // Non-SCREENSHOT restrictions or non-BLOCK levels do not block screenshots.
  data_controls::SetDataControls(profile_.GetPrefs(), {R"({
    "sources": {
      "urls": ["blocked.example.com"]
    },
    "restrictions": [
      {"class": "CLIPBOARD", "level": "BLOCK"},
      {"class": "SCREENSHOT", "level": "WARN"}
    ]
  })"});
  EXPECT_FALSE(IsScreenshotBlockedByEnterprisePolicy(blocked_contents));
}
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
TEST_F(GlicSharingUtilsTest,
       IsScreenshotBlockedByEnterprisePolicy_NavigationController) {
  content::WebContents* web_contents =
      CreateWebContents(GURL("https://example.com/page"));
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetContents()).WillByDefault(testing::Return(web_contents));
  // Let `DataProtectionNavigationController::FromWebContents()` resolve the
  // tab, as `TabModel` / `TabAndroid` do for real tabs.
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents, &tab);
  enterprise_data_protection::DataProtectionNavigationController controller(
      &tab);
  ASSERT_EQ(&controller,
            enterprise_data_protection::DataProtectionNavigationController::
                FromWebContents(web_contents));

  EXPECT_FALSE(IsScreenshotBlockedByEnterprisePolicy(web_contents));

  // The cached navigation-time verdict blocks screenshots even when no
  // DataControlsRules SCREENSHOT rule matches the URL.
  controller.SetScreenshotAllowedForTesting(false);
  EXPECT_TRUE(IsScreenshotBlockedByEnterprisePolicy(web_contents));

  controller.SetScreenshotAllowedForTesting(true);
  EXPECT_FALSE(IsScreenshotBlockedByEnterprisePolicy(web_contents));
}
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)

TEST_F(GlicSharingUtilsTest, ShouldPinOnBind_SettingDisabledDefaultsTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicDefaultTabContextSetting);

  profile_.GetPrefs()->SetBoolean(prefs::kGlicDefaultTabContextEnabled, false);
  EXPECT_TRUE(ShouldPinOnBind(&profile_));
  EXPECT_TRUE(ShouldPinOnBind(nullptr));
}

TEST_F(GlicSharingUtilsTest, ShouldPinOnBind_SettingEnabledRespectsPref) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicDefaultTabContextSetting,
                                 features::kGlicDefaultContextPinOnBind},
                                {});

  profile_.GetPrefs()->SetBoolean(prefs::kGlicDefaultTabContextEnabled, true);
  EXPECT_TRUE(ShouldPinOnBind(&profile_));

  profile_.GetPrefs()->SetBoolean(prefs::kGlicDefaultTabContextEnabled, false);
  EXPECT_FALSE(ShouldPinOnBind(&profile_));
  EXPECT_FALSE(ShouldPinOnBind(nullptr));
}

TEST_F(GlicSharingUtilsTest, ShouldPinOnBind_KillSwitchDisabledReturnsFalse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicDefaultTabContextSetting},
                                {features::kGlicDefaultContextPinOnBind});

  profile_.GetPrefs()->SetBoolean(prefs::kGlicDefaultTabContextEnabled, true);
  EXPECT_FALSE(ShouldPinOnBind(&profile_));
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
TEST_F(GlicSharingUtilsTest, DisableContextSharingListBlocksMatchingUrls) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        extensions_features::kApiGlicPrivateTabSharing,
        {{"disable_context_sharing_list",
          " *.Corp.Internal.Test , \n /Confidential/Payroll "}});

    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("https://app.corp.internal.test/dashboard")));
    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("https://app.corp.internal.test./dashboard")));
    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("https://hr.example.com/confidential/payroll?q=1")));
    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("https://hr.example.com/%63onfidential/payroll?q=1")));
    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("blob:https://app.corp.internal.test/uuid-1")));
    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("filesystem:https://app.corp.internal.test/temporary/file.txt")));
    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("https://user:pass@app.corp.internal.test:8443/dashboard")));
    EXPECT_TRUE(IsUrlEligibleForGlicContextSharing(
        GURL("https://hr.example.com/home")));
    EXPECT_FALSE(IsUrlBlockedByDisableContextSharingList(GURL()));
  }

  // Port/userinfo stripping catches `host/path` rules and IDN punycode matches.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        extensions_features::kApiGlicPrivateTabSharing,
        {{"disable_context_sharing_list",
          "corp.example.com/secret, bücher.example, *."}});
    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("https://user@corp.example.com:8443/secret/doc")));
    EXPECT_FALSE(IsUrlEligibleForGlicContextSharing(
        GURL("https://xn--bcher-kva.example/page")));
    // Bare `*.` entry must not turn into an empty pattern blocking everything.
    EXPECT_TRUE(IsUrlEligibleForGlicContextSharing(
        GURL("https://safe.example.org/page")));
  }

  // Whitespace/delimiter-only list leaves valid URLs eligible.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        extensions_features::kApiGlicPrivateTabSharing,
        {{"disable_context_sharing_list", " , \n , \t "}});
    EXPECT_TRUE(IsUrlEligibleForGlicContextSharing(
        GURL("https://app.corp.internal.test/dashboard")));
  }
}
#endif

TEST_F(GlicSharingUtilsTest,
       ExtractedPageContextEligibility_DelegatesToEligibilityApiAndDenylist) {
  auto make_frame =
      [](const GURL& url,
         std::initializer_list<std::pair<const char*, const char*>> tags) {
        auto frame = blink::mojom::FrameMetadata::New();
        frame->url = url;
        for (const auto& [name, content] : tags) {
          auto tag = blink::mojom::MetaTag::New();
          tag->name = name;
          tag->content = content;
          frame->meta_tags.push_back(std::move(tag));
        }
        return frame;
      };

  static constexpr optimization_guide::PageContextEligibilityAPI kStubApi = {
      .IsPageContextEligible =
          +[](const std::string&, const std::string&,
              const std::vector<optimization_guide::FrameMetadata>&) {
            return true;
          },
      .IsPageContextEligibleWithAccount =
          +[](const std::string& host, const std::string&,
              const std::string& account,
              const std::vector<optimization_guide::FrameMetadata>& frames) {
            if (host == "blocked-by-api.example.com") {
              return false;
            }
            for (const auto& frame : frames) {
              for (const auto& tag : frame.meta_tags) {
                if (tag.name == "test-block-flag" && tag.content == "deny") {
                  return false;
                }
                if (tag.name == "test-account" && tag.content != account) {
                  return false;
                }
              }
            }
            return true;
          },
  };
  optimization_guide::PageContextEligibility stub_eligibility(&kStubApi);

  // 1. Raw meta tags, primary account email, trailing-dot-trimmed host, and
  // unwrapped `blob:`/`filesystem:` frames are forwarded to
  // `IsPageContextEligibleWithAccount`.
  {
    auto metadata = blink::mojom::PageMetadata::New();
    metadata->frame_metadata.push_back(
        make_frame(GURL("https://example.com/doc"),
                   {{"test-account", "test@example.com"}}));
    EXPECT_TRUE(IsExtractedPageContextEligibleForGlicSharing(
        GURL("https://example.com/doc"), "test@example.com", metadata.get(),
        &stub_eligibility));
  }
  {
    auto metadata = blink::mojom::PageMetadata::New();
    metadata->frame_metadata.push_back(
        make_frame(GURL("https://example.com/doc"),
                   {{"test-account", "other@example.com"}}));
    EXPECT_FALSE(IsExtractedPageContextEligibleForGlicSharing(
        GURL("https://example.com/doc"), "test@example.com", metadata.get(),
        &stub_eligibility));
  }
  {
    auto metadata = blink::mojom::PageMetadata::New();
    metadata->frame_metadata.push_back(
        make_frame(GURL("https://example.com/doc"), {}));
    metadata->frame_metadata.push_back(
        make_frame(GURL("blob:https://example.com/uuid-1"),
                   {{"test-block-flag", "deny"}}));
    EXPECT_FALSE(IsExtractedPageContextEligibleForGlicSharing(
        GURL("https://example.com/doc"), "test@example.com", metadata.get(),
        &stub_eligibility));
  }
  {
    auto metadata = blink::mojom::PageMetadata::New();
    metadata->frame_metadata.push_back(
        make_frame(GURL("https://blocked-by-api.example.com./doc"), {}));
    EXPECT_FALSE(IsExtractedPageContextEligibleForGlicSharing(
        GURL("https://blocked-by-api.example.com./doc"), "test@example.com",
        metadata.get(), &stub_eligibility));
  }

  // 2. Null PageMetadata on HTTP/HTTPS, `data:`, and `blob:` fails closed,
  // while standalone `about:blank` passes.
  EXPECT_FALSE(IsExtractedPageContextEligibleForGlicSharing(
      GURL("https://example.com/"), "test@example.com", nullptr, nullptr));
  EXPECT_FALSE(IsExtractedPageContextEligibleForGlicSharing(
      GURL("data:text/html,secret"), "test@example.com", nullptr, nullptr));
  EXPECT_FALSE(IsExtractedPageContextEligibleForGlicSharing(
      GURL("blob:https://example.com/550e8400"), "test@example.com", nullptr,
      nullptr));
  EXPECT_TRUE(IsExtractedPageContextEligibleForGlicSharing(
      GURL("about:blank"), "test@example.com", nullptr, nullptr));

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // 3. `disable_context_sharing_list` blocks matching subframe URLs even when
  // `eligibility_api` is null or returns true.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        extensions_features::kApiGlicPrivateTabSharing,
        {{"disable_context_sharing_list", "blocked-sub.example.com"}});
    auto metadata = blink::mojom::PageMetadata::New();
    metadata->frame_metadata.push_back(
        make_frame(GURL("https://example.com/doc"), {}));
    metadata->frame_metadata.push_back(
        make_frame(GURL("https://blocked-sub.example.com/embed"), {}));
    EXPECT_FALSE(IsExtractedPageContextEligibleForGlicSharing(
        GURL("https://example.com/doc"), "test@example.com", metadata.get(),
        &stub_eligibility));
  }
#endif

  // 4. `ScopedPageContextEligibilityForTesting` rejects `"ineligible"`
  // (including trailing-dot host variants).
  {
    ScopedPageContextEligibilityForTesting scoped_eligibility;
    auto metadata = blink::mojom::PageMetadata::New();
    metadata->frame_metadata.push_back(
        make_frame(GURL("https://ineligible.example.com./doc"), {}));
    EXPECT_FALSE(IsExtractedPageContextEligibleForGlicSharing(
        GURL("https://ineligible.example.com./doc"), "test@example.com",
        metadata.get(), optimization_guide::PageContextEligibility::Get()));
  }
}

TEST_F(GlicSharingUtilsTest,
       IsTabEligibleForGlicContextSharing_AllowsUnknownAndBlocksNotEligible) {
  ScopedPageContextEligibilityForTesting scoped_eligibility;
  content::WebContents* wc =
      CreateWebContents(GURL("https://example.com/article"));

  ui::UnownedUserDataHost user_data_host;
  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents()).WillByDefault(testing::Return(wc));
  ON_CALL(mock_tab, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(mock_tab, GetURL())
      .WillByDefault(testing::Return(GURL("https://example.com/article")));
  ON_CALL(mock_tab, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));

  tabs::PageContextEligibilityHelper helper(mock_tab);
  // Before async eligibility resolves, status is `kUnknown` and surfacing stays
  // allowed.
  ASSERT_EQ(helper.IsPageContextEligible(),
            optimization_guide::PageContextEligibilityStatus::kUnknown);
  EXPECT_TRUE(IsTabEligibleForGlicContextSharing(&mock_tab));

  auto wait_for_status =
      [&](optimization_guide::PageContextEligibilityStatus expected) {
        if (helper.IsPageContextEligible() == expected) {
          return;
        }
        base::RunLoop run_loop;
        auto sub = helper.RegisterEligibilityChangeCallback(base::BindRepeating(
            [](base::RunLoop* loop,
               optimization_guide::PageContextEligibilityStatus target,
               optimization_guide::PageContextEligibilityStatus status) {
              if (status == target) {
                loop->Quit();
              }
            },
            &run_loop, expected));
        run_loop.Run();
      };

  wait_for_status(optimization_guide::PageContextEligibilityStatus::kEligible);
  EXPECT_TRUE(IsTabEligibleForGlicContextSharing(&mock_tab));

  // Navigating to an ineligible URL transitions to `kNotEligible` and blocks
  // surfacing.
  content::WebContentsTester::For(wc)->NavigateAndCommit(
      GURL("https://ineligible.example.com/secret"));
  ON_CALL(mock_tab, GetURL())
      .WillByDefault(
          testing::Return(GURL("https://ineligible.example.com/secret")));
  wait_for_status(
      optimization_guide::PageContextEligibilityStatus::kNotEligible);
  EXPECT_FALSE(IsTabEligibleForGlicContextSharing(&mock_tab));
}

TEST_F(GlicSharingUtilsTest,
       CollectFrameUrlsPreservesCommittedPathAndAddsOpaquePrecursor) {
  content::WebContents* wc =
      CreateWebContents(GURL("https://example.com/parent"));
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(wc->GetPrimaryMainFrame())
          ->AppendChild("sandboxed");
  auto nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://sub.example.com/nested/path"), subframe);
  nav->SetContentsMimeType("text/html");
  auto headers = base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200");
  headers->SetHeader("Content-Security-Policy", "sandbox allow-scripts");
  nav->SetResponseHeaders(headers);
  nav->Commit();
  subframe = nav->GetFinalRenderFrameHost();
  ASSERT_TRUE(subframe->GetLastCommittedOrigin().opaque());

  std::vector<optimization_guide::FrameUrl> urls =
      CollectFrameUrlsForPageEligibility(wc, /*apc_metadata=*/nullptr);
  EXPECT_THAT(urls, testing::Contains(testing::AllOf(
                        testing::Field(&optimization_guide::FrameUrl::host,
                                       "sub.example.com"),
                        testing::Field(&optimization_guide::FrameUrl::path,
                                       "/nested/path"))));
  EXPECT_THAT(urls,
              testing::Contains(testing::AllOf(
                  testing::Field(&optimization_guide::FrameUrl::host,
                                 "sub.example.com"),
                  testing::Field(&optimization_guide::FrameUrl::path, "/"))));
}

TEST_F(GlicSharingUtilsTest, CreateImageAdditionalContextPopulatesAllFields) {
  const std::vector<uint8_t> kImageBytes = {0x89, 0x50, 0x4E, 0x47};
  const GURL kSrcUrl("https://cdn.example.com/photo.jpg");
  const GURL kFrameUrl("https://example.com/article");
  const url::Origin kFrameOrigin = url::Origin::Create(kFrameUrl);
  const tabs::TabHandle kTabHandle(42);

  mojom::AdditionalContextPtr context = CreateImageAdditionalContext(
      mojom::AdditionalContextSource::kShareContextMenu, kImageBytes,
      "image/png", kTabHandle, kSrcUrl, kFrameUrl, kFrameOrigin);

  ASSERT_TRUE(context);
  EXPECT_EQ(context->source, mojom::AdditionalContextSource::kShareContextMenu);
  EXPECT_EQ(context->name, kSrcUrl.spec());
  EXPECT_EQ(context->tab_id, kTabHandle.raw_value());
  EXPECT_EQ(context->frameUrl, kFrameUrl);
  EXPECT_EQ(context->origin, kFrameOrigin);
  ASSERT_EQ(context->parts.size(), 1u);
  ASSERT_TRUE(context->parts[0]->is_data());
  const mojom::ContextDataPtr& data = context->parts[0]->get_data();
  EXPECT_EQ(data->mime_type, "image/png");
  EXPECT_EQ(data->filename, std::nullopt);
  EXPECT_EQ(std::vector<uint8_t>(data->data.begin(), data->data.end()),
            kImageBytes);
}

TEST_F(GlicSharingUtilsTest,
       CreateImageAdditionalContextOmitsOptionalAndInvalidFields) {
  const std::vector<uint8_t> kImageBytes = {1, 2, 3};
  const tabs::TabHandle kTabHandle(7);

  mojom::AdditionalContextPtr context = CreateImageAdditionalContext(
      mojom::AdditionalContextSource::kWebDragDrop, kImageBytes, "image/png",
      kTabHandle, GURL(), /*frame_url=*/GURL("not-a-valid-url"),
      /*frame_origin=*/std::nullopt, /*filename=*/"photo.png");

  ASSERT_TRUE(context);
  EXPECT_EQ(context->source, mojom::AdditionalContextSource::kWebDragDrop);
  EXPECT_EQ(context->name, std::nullopt);
  EXPECT_EQ(context->tab_id, kTabHandle.raw_value());
  EXPECT_EQ(context->frameUrl, std::nullopt);
  EXPECT_EQ(context->origin, std::nullopt);
  ASSERT_EQ(context->parts.size(), 1u);
  ASSERT_TRUE(context->parts[0]->is_data());
  const mojom::ContextDataPtr& data = context->parts[0]->get_data();
  EXPECT_EQ(data->mime_type, "image/png");
  EXPECT_EQ(data->filename, "photo.png");
  EXPECT_EQ(std::vector<uint8_t>(data->data.begin(), data->data.end()),
            kImageBytes);
}

}  // namespace glic
