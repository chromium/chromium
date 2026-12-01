// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/suggestions/contextual_cueing_helper.h"

#include "base/feature_list.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_features.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service_factory.h"
#include "chrome/browser/glic/suggestions/mock_contextual_cueing_service.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/page_content_annotations/page_content_extraction_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/navigation_simulator.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/run_loop.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_page_data.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/contextual_cueing_metadata.pb.h"
#include "components/page_content_annotations/core/page_content_extraction_types.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/test/glic_user_session_test_helper.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace glic {
namespace {

using ::testing::Return;

std::unique_ptr<KeyedService> CreateOptimizationGuideKeyedService(
    content::BrowserContext* context) {
  return std::make_unique<
      testing::NiceMock<MockOptimizationGuideKeyedService>>();
}

std::unique_ptr<KeyedService> CreatePageContentExtractionService(
    content::BrowserContext* context) {
  return std::make_unique<
      page_content_annotations::PageContentExtractionService>(
      /*os_crypt_async=*/nullptr, context->GetPath(), /*tracker=*/nullptr);
}

std::unique_ptr<KeyedService> CreateContextualCueingService(
    content::BrowserContext* context) {
  return std::make_unique<testing::NiceMock<MockContextualCueingService>>();
}

class ContextualCueingHelperTest : public ChromeRenderViewHostTestHarness {
 public:
  ContextualCueingHelperTest() {
    scoped_feature_list_.InitWithFeatures({kContextualCueing},
                                          {glic::kGlicZeroStateSuggestions});
  }

  void SetUp() override {
    profile_manager_ =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PreProfileSetUp(
        profile_manager_->profile_manager());
#endif  // BUILDFLAG(IS_CHROMEOS)

    ChromeRenderViewHostTestHarness::SetUp();

    glic_test_env_.SetupProfile(profile());
  }

  void TearDown() override {
    // Delete profile earlier since it must be destroyed before TaskEnvironment
    // is destroyed. NOTE: In production profile is deleted with ProfileManager.
    {
      DeleteContents();
      profile_ = nullptr;
      profile_manager_->DeleteAllTestingProfiles();
    }

    ChromeRenderViewHostTestHarness::TearDown();

    profile_manager_ = nullptr;
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();

#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PostProfileTearDown();
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  std::unique_ptr<TestingProfile> CreateTestingProfile() override {
    CHECK(!profile_);
    profile_ = profile_manager_->CreateTestingProfile(
        TestingProfile::kDefaultProfileUserName, GetTestingFactories());
    CHECK(profile_);

    // NOTE: The new profile is owned by TestingProfileManager, so this cannot
    // return it. It is returned by `GetBrowserContext()` instead.
    return nullptr;
  }

  // content::RenderViewHostTestHarness override:
  content::BrowserContext* GetBrowserContext() override {
    CHECK(profile_);
    return profile_.get();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
            {TestingProfile::TestingFactory{
                 OptimizationGuideKeyedServiceFactory::GetInstance(),
                 base::BindRepeating(&CreateOptimizationGuideKeyedService)},
             TestingProfile::TestingFactory{
                 page_content_annotations::PageContentExtractionServiceFactory::
                     GetInstance(),
                 base::BindRepeating(&CreatePageContentExtractionService)},
             TestingProfile::TestingFactory{
                 ContextualCueingServiceFactory::GetInstance(),
                 base::BindRepeating(&CreateContextualCueingService)}});
  }

  std::unique_ptr<ContextualCueingHelper> CreateContextualCueingHelper() {
    ON_CALL(tab_, GetContents()).WillByDefault(Return(web_contents()));
    ON_CALL(tab_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(user_data_host_));
    return ContextualCueingHelper::MaybeCreate(&tab_);
  }

  tabs::MockTabInterface* mock_tab() { return &tab_; }

 private:
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass_;
  // Declared before `tab_` so the host outlives references handed to helpers
  // attached to the mock tab.
  ui::UnownedUserDataHost user_data_host_;
  tabs::MockTabInterface tab_;
  glic::GlicUnitTestEnvironment glic_test_env_;
  base::test::ScopedFeatureList scoped_feature_list_;
  raw_ptr<TestingProfileManager> profile_manager_ = nullptr;
#if BUILDFLAG(IS_CHROMEOS)
  ash::GlicUserSessionTestHelper glic_user_session_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  raw_ptr<TestingProfile> profile_ = nullptr;
};

TEST_F(ContextualCueingHelperTest, TabHelperStartsUp) {
  std::unique_ptr<ContextualCueingHelper> contextual_cueing_helper =
      CreateContextualCueingHelper();
  EXPECT_NE(nullptr, contextual_cueing_helper);
}

// Like `ContextualCueingHelperTest`, but the profile is latched to Gemini
// Enterprise.
class ContextualCueingHelperGeminiEnterpriseTest
    : public ContextualCueingHelperTest {
 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

// Gemini Enterprise supports neither contextual cueing nor zero state
// suggestions, so no helper is created.
TEST_F(ContextualCueingHelperGeminiEnterpriseTest, TabHelperNotCreated) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kContextualCueing, kGlicZeroStateSuggestions},
                                {});
  ASSERT_EQ(GetGlicProviderSpec(profile()).GetSettingsSectionId(),
            kGeminiEnterpriseSettingsSectionId);
  EXPECT_FALSE(IsContextualCueingEnabled(profile()));
  EXPECT_FALSE(IsZeroStateSuggestionsEnabled(profile()));
  EXPECT_EQ(nullptr, CreateContextualCueingHelper());
}

TEST_F(ContextualCueingHelperTest, Committed404Page) {
  std::unique_ptr<ContextualCueingHelper> contextual_cueing_helper =
      CreateContextualCueingHelper();
  ASSERT_NE(contextual_cueing_helper, nullptr);
  auto* mock_contextual_cueing_service =
      static_cast<testing::NiceMock<MockContextualCueingService>*>(
          ContextualCueingServiceFactory::GetForProfile(profile()));
  ASSERT_NE(mock_contextual_cueing_service, nullptr);

  // Navigate to a URL that returns a 404 with a body.
  auto navigation_simulator =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("http://www.foo.com/custom404"), web_contents());
  navigation_simulator->Start();
  std::string raw_response_headers = "HTTP/1.1 404 Not Found\r\n\r\n";
  scoped_refptr<net::HttpResponseHeaders> response_headers =
      net::HttpResponseHeaders::TryToCreate(raw_response_headers);
  navigation_simulator->SetResponseHeaders(response_headers);
  std::string response_body = "Not found, sorry";
  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(response_body.size(), producer_handle,
                                 consumer_handle));
  navigation_simulator->SetResponseBody(std::move(consumer_handle));
  size_t actually_written_bytes = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            producer_handle->WriteData(base::as_byte_span(response_body),
                                       MOJO_WRITE_DATA_FLAG_NONE,
                                       actually_written_bytes));
  EXPECT_EQ(actually_written_bytes, response_body.size());

  // 404 navigations are saved to history, but we should filter them out and not
  // report page load.
  EXPECT_CALL(*mock_contextual_cueing_service, ReportPageLoad()).Times(0);
  navigation_simulator->Commit();
}

#if !BUILDFLAG(IS_ANDROID)
using optimization_guide::OptimizationGuideDecisionCallback;
using optimization_guide::proto::GlicContextualCueingMetadata;
using page_content_annotations::PageContentExtractionServiceFactory;

class FakeExtractionService
    : public page_content_annotations::PageContentExtractionService {
 public:
  FakeExtractionService()
      : PageContentExtractionService(nullptr, base::FilePath(), nullptr) {}
  void GetExtractedPageContentAndEligibilityForPageAsync(
      content::Page&,
      GetExtractedPageContentAndEligibilityCallback cb,
      bool) override {
    ++request_count;
    std::move(cb).Run(std::move(next_result));
    if (on_request) {
      std::move(on_request).Run();
    }
  }
  int request_count = 0;
  std::optional<page_content_annotations::ExtractedPageContentResult>
      next_result;
  base::OnceClosure on_request;
};

class StubGlicNudgeController : public GlicNudgeController {
 public:
  explicit StubGlicNudgeController(ui::UnownedUserDataHost& host)
      : scoped_data_(host, *this) {}
  void SetHorizontalTabsDelegate(GlicSplitButtonDelegate*) override {}
  void SetVerticalTabsDelegate(GlicSplitButtonDelegate*) override {}
  void UpdateNudgeLabel(content::WebContents*,
                        const std::string& label,
                        std::optional<std::string>,
                        std::optional<GlicNudgeActivity>,
                        GlicNudgeActivityCallback) override {
    last_label = label;
  }
  void OnNudgeActivity(GlicNudgeActivity) override {}
  std::optional<std::string> GetPromptSuggestion() override {
    return std::nullopt;
  }
  void ClearPromptSuggestion() override {}
  base::WeakPtr<GlicNudgeController> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }
  std::string last_label;

 private:
  ui::ScopedUnownedUserData<GlicNudgeController> scoped_data_;
  base::WeakPtrFactory<StubGlicNudgeController> weak_factory_{this};
};

class ContextualCueingHelperDemandDrivenTest
    : public ContextualCueingHelperTest {
 public:
  ContextualCueingHelperDemandDrivenTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kContextualCueing,
          {{"MinPageCountBetweenNudges", "0"}, {"MinTimeBetweenNudges", "0s"}}},
         {kContextualCueingDemandDrivenPageContent, {}}},
        {kGlicZeroStateSuggestions});
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
            {TestingProfile::TestingFactory{
                 OptimizationGuideKeyedServiceFactory::GetInstance(),
                 base::BindRepeating(&CreateOptimizationGuideKeyedService)},
             TestingProfile::TestingFactory{
                 PageContentExtractionServiceFactory::GetInstance(),
                 base::BindRepeating([](content::BrowserContext*)
                                         -> std::unique_ptr<KeyedService> {
                   return std::make_unique<FakeExtractionService>();
                 })},
             TestingProfile::TestingFactory{
                 ContextualCueingServiceFactory::GetInstance(),
                 base::BindRepeating([](content::BrowserContext* ctx)
                                         -> std::unique_ptr<KeyedService> {
                   auto* p = Profile::FromBrowserContext(ctx);
                   return std::make_unique<ContextualCueingService>(
                       /*zero_state_suggestions_enabled=*/false,
                       PageContentExtractionServiceFactory::GetForProfile(p),
                       OptimizationGuideKeyedServiceFactory::GetForProfile(p),
                       nullptr, p->GetPrefs(), nullptr);
                 })}});
  }

  FakeExtractionService* SetUpHelperAndHint(
      const GURL& url,
      const GlicContextualCueingMetadata& meta_pb) {
    auto* extraction = static_cast<FakeExtractionService*>(
        PageContentExtractionServiceFactory::GetForProfile(profile()));
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         mock_tab());
    ON_CALL(browser_window_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(browser_host_));
    ON_CALL(*mock_tab(), GetBrowserWindowInterface())
        .WillByDefault(Return(&browser_window_));
    helper_ = CreateContextualCueingHelper();
    auto* ogks = static_cast<MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(profile()));
    ON_CALL(*ogks, CanApplyOptimization(
                       url, optimization_guide::proto::GLIC_CONTEXTUAL_CUEING,
                       testing::An<OptimizationGuideDecisionCallback>()))
        .WillByDefault([meta_pb](const GURL&,
                                 optimization_guide::proto::OptimizationType,
                                 OptimizationGuideDecisionCallback c) {
          optimization_guide::OptimizationMetadata meta;
          meta.set_any_metadata(optimization_guide::AnyWrapProto(meta_pb));
          std::move(c).Run(optimization_guide::OptimizationGuideDecision::kTrue,
                           meta);
        });
    return extraction;
  }

  void TearDown() override {
    helper_.reset();
    ContextualCueingHelperTest::TearDown();
  }

  void NavigateAndEvaluate(const GURL& url) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                               url);
    helper_->PrimaryMainDocumentElementAvailable();
  }

 protected:
  ui::UnownedUserDataHost browser_host_;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_;
  StubGlicNudgeController nudge_controller_{browser_host_};
  std::unique_ptr<ContextualCueingHelper> helper_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ContextualCueingHelperDemandDrivenTest,
       SkipsExtractionWithoutWordCountCondition) {
  GlicContextualCueingMetadata meta;
  meta.add_cueing_configurations()->set_cue_label("static cue");
  auto* extraction = SetUpHelperAndHint(GURL("https://example.com/a"), meta);

  NavigateAndEvaluate(GURL("https://example.com/a"));

  EXPECT_EQ(extraction->request_count, 0);
  EXPECT_FALSE(nudge_controller_.last_label.empty());
}

TEST_F(ContextualCueingHelperDemandDrivenTest,
       ExtractsOnDemandWhenCueRequiresWordCount) {
  GlicContextualCueingMetadata meta;
  auto* cfg = meta.add_cueing_configurations();
  cfg->set_cue_label("wc cue");
  auto* cond = cfg->add_conditions();
  cond->set_signal(
      optimization_guide::proto::
          CONTEXTUAL_CUEING_CLIENT_SIGNAL_CONTENT_LENGTH_WORD_COUNT);
  cond->set_cueing_operator(
      optimization_guide::proto::
          CONTEXTUAL_CUEING_OPERATOR_GREATER_THAN_OR_EQUAL_TO);
  cond->set_int64_threshold(3);
  auto* extraction = SetUpHelperAndHint(GURL("https://example.com/b"), meta);
  auto apc = base::MakeRefCounted<
      page_content_annotations::RefCountedAnnotatedPageContent>();
  apc->data.mutable_root_node()
      ->mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("one two three four");
  extraction->next_result.emplace(apc, base::Time::Now(),
                                  /*is_eligible_for_server_upload=*/true,
                                  std::vector<uint8_t>());

  base::RunLoop run_loop;
  extraction->on_request = run_loop.QuitClosure();

  NavigateAndEvaluate(GURL("https://example.com/b"));
  run_loop.Run();

  EXPECT_EQ(extraction->request_count, 1);
  EXPECT_FALSE(nudge_controller_.last_label.empty());
  EXPECT_EQ(
      ContextualCueingPageData::GetForPage(web_contents()->GetPrimaryPage()),
      nullptr);
}

TEST_F(ContextualCueingHelperDemandDrivenTest,
       SyncNullExtractionDeletesPageDataAndReportsSameDocPageLoad) {
  base::test::ScopedFeatureList quiet_loads_feature;
  quiet_loads_feature.InitWithFeaturesAndParameters(
      {{kContextualCueing,
        {{"MinPageCountBetweenNudges", "1"}, {"MinTimeBetweenNudges", "0s"}}},
       {kContextualCueingDemandDrivenPageContent, {}}},
      {kGlicZeroStateSuggestions});
  GlicContextualCueingMetadata meta;
  auto* cfg = meta.add_cueing_configurations();
  cfg->set_cue_label("wc cue");
  auto* cond = cfg->add_conditions();
  cond->set_signal(
      optimization_guide::proto::
          CONTEXTUAL_CUEING_CLIENT_SIGNAL_CONTENT_LENGTH_WORD_COUNT);
  cond->set_cueing_operator(
      optimization_guide::proto::
          CONTEXTUAL_CUEING_OPERATOR_GREATER_THAN_OR_EQUAL_TO);
  cond->set_int64_threshold(3);
  auto* extraction = SetUpHelperAndHint(GURL("https://example.com/c"), meta);
  auto* service = ContextualCueingServiceFactory::GetForProfile(profile());
  service->CueingNudgeShown(GURL("https://other.com/a"));
  base::RunLoop run_loop;
  extraction->on_request = run_loop.QuitClosure();

  NavigateAndEvaluate(GURL("https://example.com/c"));
  run_loop.Run();
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/c/1"), main_rfh())
      ->CommitSameDocument();

  EXPECT_EQ(extraction->request_count, 1);
  EXPECT_EQ(
      ContextualCueingPageData::GetForPage(web_contents()->GetPrimaryPage()),
      nullptr);
  EXPECT_EQ(service->CanShowNudge(GURL("https://other.com/b")),
            NudgeDecision::kSuccess);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace glic
