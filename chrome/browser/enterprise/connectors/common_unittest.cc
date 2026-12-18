// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/common.h"

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/fake_download_item.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/range/range.h"

namespace enterprise_connectors {

namespace {

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

constexpr char kTestUrl[] = "http://example.com/";

class BaseTest : public testing::Test {
 public:
  BaseTest() : profile_manager_(TestingBrowserProcess::GetGlobal()) {
    EXPECT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test-user");
  }

  void EnableFeatures() { scoped_feature_list_.Reset(); }

  Profile* profile() { return profile_; }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_;
};
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

}  // namespace

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
class CollectFrameUrlsTest
    : public BaseTest,
      public testing::WithParamInterface<DeepScanAccessPoint> {
 public:
  CollectFrameUrlsTest() = default;

 protected:
  void SetUp() override {
#if BUILDFLAG(IS_ANDROID)
    scoped_feature_list_.InitWithFeatures(
        {kEnterpriseIframeDlpRulesSupport, kEnableBulkDataEntryAndroid}, {});
#else
    scoped_feature_list_.InitAndEnableFeature(kEnterpriseIframeDlpRulesSupport);
#endif  // BUILDFLAG(IS_ANDROID)
    BaseTest::SetUp();

    // Create test web contents as we need to navigate to a URL to get a valid
    // frame chain.
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile(), content::SiteInstance::Create(profile()));
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL(kTestUrl));
  }

  void TearDown() override {
    // `WebContentsTester` needs to be destroyed before the
    // `RenderViewHostTestEnabler`.
    if (web_contents_) {
      web_contents_.reset();
    }
    BaseTest::TearDown();
  }

  content::WebContents* web_contents() { return web_contents_.get(); }

  DeepScanAccessPoint access_point() const { return GetParam(); }

  std::string histogram_name() const {
    return base::StrCat({"Enterprise.IframeDlpRulesSupport.",
                         DeepScanAccessPointToString(access_point()),
                         ".UrlChainSize"});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<content::WebContents> web_contents_;
  // Needed for frame tree and navigation operations.
  content::RenderViewHostTestEnabler rvh_test_enabler_;
};

TEST_P(CollectFrameUrlsTest, NestedFramesWithUninterestingUrl) {
  base::HistogramTester histogram_tester;

  // Create test URLs.
  const GURL child_frame_url1("http://child1.example.com/");
  const GURL child_frame_url2("http://child2.example.com/");
  const GURL uninteresting_url("about:blank");

  // Create main frame.
  content::RenderFrameHost* main_frame = web_contents()->GetPrimaryMainFrame();
  content::RenderFrameHostTester* main_frame_tester =
      content::RenderFrameHostTester::For(main_frame);

  // Create and navigate the first child frame.
  content::RenderFrameHost* child_frame1 =
      main_frame_tester->AppendChild("child1");
  content::NavigationSimulator::NavigateAndCommitFromDocument(child_frame_url1,
                                                              child_frame1);

  // Create and navigate the second (nested) child frame.
  content::RenderFrameHostTester* child_frame1_tester =
      content::RenderFrameHostTester::For(child_frame1);
  content::RenderFrameHost* child_frame2 =
      child_frame1_tester->AppendChild("child2");
  content::NavigationSimulator::NavigateAndCommitFromDocument(child_frame_url2,
                                                              child_frame2);

  // Create and navigate the third (nested) child frame with uninteresting URL.
  content::RenderFrameHostTester* child_frame2_tester =
      content::RenderFrameHostTester::For(child_frame2);
  content::RenderFrameHost* child_frame3 =
      child_frame2_tester->AppendChild("child3");
  content::NavigationSimulator::NavigateAndCommitFromDocument(uninteresting_url,
                                                              child_frame3);

  // Set focus on the innermost frame.
  content::FocusWebContentsOnFrame(web_contents(), child_frame3);

  google::protobuf::RepeatedPtrField<std::string> frame_urls =
      CollectFrameUrls(web_contents(), access_point(), std::nullopt);

  // Verify that the URL chain is listed in the right order and chain size
  // histogram is recorded properly. The uninteresting URL and the tab URL
  // should not be included in the chain.
  ASSERT_EQ(2, frame_urls.size());
  EXPECT_EQ(child_frame_url2.spec(), frame_urls[0]);
  EXPECT_EQ(child_frame_url1.spec(), frame_urls[1]);

  // We still include the tab URL in the histogram chain size.
  histogram_tester.ExpectTotalCount(histogram_name(), 1);
  histogram_tester.ExpectBucketCount(histogram_name(), 3, 1);
}

TEST_P(CollectFrameUrlsTest, TabUrlOnly) {
  base::HistogramTester histogram_tester;

  google::protobuf::RepeatedPtrField<std::string> frame_urls =
      CollectFrameUrls(web_contents(), access_point(), std::nullopt);

  // The URL chain should be empty since there are no iframes.
  EXPECT_EQ(0, frame_urls.size());

  // The histogram should have a value of 1 to account for the tab's URL.
  histogram_tester.ExpectTotalCount(histogram_name(), 1);
  histogram_tester.ExpectBucketCount(histogram_name(), 1, 1);
}

TEST_P(CollectFrameUrlsTest, NoWebContents) {
  base::HistogramTester histogram_tester;

  google::protobuf::RepeatedPtrField<std::string> frame_urls =
      CollectFrameUrls(nullptr, access_point(), std::nullopt);

  // Since there are no tabs, there should not be any URLs recorded.
  EXPECT_EQ(0, frame_urls.size());

  histogram_tester.ExpectTotalCount(histogram_name(), 1);
  histogram_tester.ExpectBucketCount(histogram_name(), 0, 1);
}

TEST_P(CollectFrameUrlsTest, InitiatingFrame) {
  base::HistogramTester histogram_tester;

  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(
          web_contents()->GetPrimaryMainFrame());

  // Create an iframe and navigate it to a URL.
  GURL child_frame_url1("https://foo.com/");
  content::RenderFrameHost* child_frame1 =
      rfh_tester->AppendChild("child_frame1");
  child_frame1 = content::NavigationSimulator::NavigateAndCommitFromDocument(
      child_frame_url1, child_frame1);

  // Focus the main frame, but pass the child frame as the initiating frame.
  content::FocusWebContentsOnFrame(web_contents(),
                                   web_contents()->GetPrimaryMainFrame());

  google::protobuf::RepeatedPtrField<std::string> frame_urls =
      CollectFrameUrls(web_contents(), access_point(),
                       std::make_optional(child_frame1->GetGlobalId()));

  // The child frame should be included because it is the initiating frame.
  ASSERT_EQ(1, frame_urls.size());
  EXPECT_EQ(child_frame_url1.spec(), frame_urls[0]);

  histogram_tester.ExpectUniqueSample(histogram_name(), 2, 1);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    CollectFrameUrlsTest,
#if BUILDFLAG(IS_ANDROID)
    testing::Values(DeepScanAccessPoint::PASTE),
#else
    testing::Values(DeepScanAccessPoint::DOWNLOAD, DeepScanAccessPoint::PASTE),
#endif  // BUILDFLAG(IS_ANDROID)
    [](const testing::TestParamInfo<DeepScanAccessPoint>& info) {
      return DeepScanAccessPointToString(info.param);
    });
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

TEST(EnterpriseConnectorsCommonTest, GetProfileEmail) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  EXPECT_EQ("", GetProfileEmail(static_cast<Profile*>(nullptr)));

  TestingProfile* regular_profile = profile_manager.CreateTestingProfile(
      "regular_profile", IdentityTestEnvironmentProfileAdaptor::
                             GetIdentityTestEnvironmentFactories());
  IdentityTestEnvironmentProfileAdaptor regular_adaptor(regular_profile);
  regular_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "profile@example.com", signin::ConsentLevel::kSignin);
  EXPECT_EQ("profile@example.com", GetProfileEmail(regular_profile));

  TestingProfile* incognito_profile =
      TestingProfile::Builder().BuildIncognito(regular_profile);
  ASSERT_FALSE(incognito_profile->IsEnterpriseIsolatedModeProfile());
  EXPECT_EQ("", GetProfileEmail(incognito_profile));

  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode;
  TestingProfile* isolated_original_profile =
      profile_manager.CreateTestingProfile(
          "isolated_original_profile",
          IdentityTestEnvironmentProfileAdaptor::
              GetIdentityTestEnvironmentFactories());
  IdentityTestEnvironmentProfileAdaptor isolated_adaptor(
      isolated_original_profile);
  isolated_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "isolated@example.com", signin::ConsentLevel::kSignin);

  TestingProfile* isolated_profile =
      TestingProfile::Builder().BuildIncognito(isolated_original_profile);
  ASSERT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());
  ASSERT_EQ("isolated@example.com", GetProfileEmail(isolated_original_profile));
  EXPECT_EQ("isolated@example.com", GetProfileEmail(isolated_profile));
}

}  // namespace enterprise_connectors
