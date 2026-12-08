// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_search/contextual_search_cue_target.h"

#include <memory>
#include <variant>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_search/contextual_search_cue_tab_state.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/page_content_annotations/page_content_annotations_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/mock_contextual_search_service.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_tasks/public/features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/optimization_guide/proto/features/contextual_cueing.pb.h"
#include "components/page_content_annotations/core/page_content_annotations_common.h"
#include "components/page_content_annotations/core/test_page_content_annotations_service.h"
#include "components/pdf/common/constants.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/version_info/channel.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#endif

namespace contextual_search {
namespace {

using ::page_content_annotations::Category;
using ::page_content_annotations::CategoryType;
using ::page_content_annotations::PageContentAnnotationsResult;

#if !BUILDFLAG(IS_ANDROID)
class MockLensSearchController : public LensSearchController {
 public:
  explicit MockLensSearchController(tabs::TabInterface* tab)
      : LensSearchController(tab) {}
  ~MockLensSearchController() override = default;

  MOCK_METHOD(
      bool,
      StartContextualAimQueryInSidePanel,
      (const GURL& url,
       std::unique_ptr<contextual_search::ContextualSearchSessionHandle>&
           session_handle,
       omnibox::ChromeAimEntryPoint aim_entry_point),
      (override));
};
#endif

class ContextualSearchCueTargetTest : public ChromeRenderViewHostTestHarness {
 public:
  explicit ContextualSearchCueTargetTest(bool discard_shopping_pdfs = true) {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {contextual_cueing::kContextualCueingV2,
             {{"ContextualCueingV2EduClassifierThreshold", "0.7"},
              {"ContextualCueingV2ShoppingClassifierThreshold", "0.6"},
              {"ContextualCueingV2DiscardShoppingPdfs",
               discard_shopping_pdfs ? "true" : "false"}}},
            {contextual_tasks::kContextualSearchContextualCuesHandleEdu, {}},
            {contextual_tasks::kContextualSearchContextualCuesHandleShopping,
             {}},
            {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}},
        },
        {});
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
            {TestingProfile::TestingFactory{
                 SyncServiceFactory::GetInstance(),
                 base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
                   return std::make_unique<syncer::TestSyncService>();
                 })},
             TestingProfile::TestingFactory{
                 contextual_tasks::ContextualTasksUiServiceFactory::
                     GetInstance(),
                 base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
                   auto* prof = Profile::FromBrowserContext(context);
                   auto eligibility_manager = std::make_unique<
                       contextual_tasks::ContextualTasksEligibilityManager>(
                       prof->GetPrefs(), /*identity_manager=*/nullptr,
                       /*aim_eligibility_service=*/nullptr);
                   return std::make_unique<
                       contextual_tasks::ContextualTasksUiService>(
                       prof, /*delegate=*/nullptr,
                       /*contextual_tasks_service=*/nullptr,
                       /*identity_manager=*/nullptr,
                       /*aim_eligibility_service=*/nullptr,
                       std::move(eligibility_manager),
                       /*cookie_synchronizer=*/nullptr);
                 })}});
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());

    mock_tab_ = std::make_unique<tabs::MockTabInterface>();
    EXPECT_CALL(*mock_tab_, GetProfile())
        .WillRepeatedly(testing::Return(profile()));
    ON_CALL(*mock_tab_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(tab_user_data_host_));
#if !BUILDFLAG(IS_ANDROID)
    mock_browser_window_interface_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*mock_browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(window_user_data_host_));
    EXPECT_CALL(*mock_tab_, GetBrowserWindowInterface())
        .WillRepeatedly(testing::Return(mock_browser_window_interface_.get()));
    mock_lens_search_controller_ =
        std::make_unique<testing::NiceMock<MockLensSearchController>>(
            mock_tab_.get());
#endif

    target_ = std::make_unique<ContextualSearchCueTarget>(
        /*optimization_guide_keyed_service=*/nullptr, *mock_tab_);
  }

  void TearDown() override {
    target_.reset();
#if !BUILDFLAG(IS_ANDROID)
    mock_lens_search_controller_.reset();
    mock_browser_window_interface_.reset();
#endif
    mock_tab_.reset();
    identity_test_env_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  PageContentAnnotationsResult CreateAnnotationResult(CategoryType type,
                                                      int score_percent) {
    return PageContentAnnotationsResult::CreateCategoryResults(
        {{type, static_cast<float>(score_percent) / 100.0f}});
  }

  PageContentAnnotationsResult CreateMultiAnnotationResult(CategoryType type1,
                                                           int score1_percent,
                                                           CategoryType type2,
                                                           int score2_percent) {
    return PageContentAnnotationsResult::CreateCategoryResults(
        {{type1, static_cast<float>(score1_percent) / 100.0f},
         {type2, static_cast<float>(score2_percent) / 100.0f}});
  }

 protected:
  base::test::ScopedFeatureList feature_list_;

  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;

  ui::UnownedUserDataHost window_user_data_host_;
  ui::UnownedUserDataHost tab_user_data_host_;
  std::unique_ptr<tabs::MockTabInterface> mock_tab_;
#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>
      mock_browser_window_interface_;
  std::unique_ptr<testing::NiceMock<MockLensSearchController>>
      mock_lens_search_controller_;
#endif

  std::unique_ptr<ContextualSearchCueTarget> target_;
};

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualSearchCueTargetTest, IsEligible_HistorySync) {
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);

  // History sync off -> Ineligible.
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, false);
  EXPECT_FALSE(target_->IsEligible());

  // History sync on -> Eligible.
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);
  EXPECT_TRUE(target_->IsEligible());
}

TEST_F(ContextualSearchCueTargetTest, IsEligible_NoBrowserWindow) {
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  EXPECT_CALL(*mock_tab_, GetBrowserWindowInterface())
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_FALSE(target_->IsEligible());
}

TEST_F(ContextualSearchCueTargetTest, IsEligible_NoLensSearchController) {
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  mock_lens_search_controller_.reset();
  EXPECT_FALSE(target_->IsEligible());
}

TEST_F(ContextualSearchCueTargetTest, IsEligible_SidePanelNotAvailable) {
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{contextual_tasks::kContextualTasks,
                             contextual_tasks::kContextualTasksSidePanel,
                             contextual_tasks::kContextualTasksRearchitecture});
  EXPECT_FALSE(target_->IsEligible());
}

TEST_F(ContextualSearchCueTargetTest, IsEligible_VerticalFeaturesDisabled) {
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  {
    // Only Edu disabled -> still eligible (Shopping enabled).
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        contextual_tasks::kContextualSearchContextualCuesHandleEdu);
    EXPECT_TRUE(target_->IsEligible());
  }

  {
    // Only Shopping disabled -> still eligible (Edu enabled).
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        contextual_tasks::kContextualSearchContextualCuesHandleShopping);
    EXPECT_TRUE(target_->IsEligible());
  }

  {
    // Both Edu and Shopping disabled -> ineligible.
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{
            contextual_tasks::kContextualSearchContextualCuesHandleEdu,
            contextual_tasks::kContextualSearchContextualCuesHandleShopping});
    EXPECT_FALSE(target_->IsEligible());
  }
}
#endif

TEST_F(ContextualSearchCueTargetTest, IsPageEligible_LowScoreEdu) {
  auto result = CreateAnnotationResult(CategoryType::kEducation, 60);
  EXPECT_FALSE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest, IsPageEligible_HighScoreEdu) {
  auto result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_TRUE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest, IsPageEligible_EduDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      contextual_tasks::kContextualSearchContextualCuesHandleEdu);

  auto edu_result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_FALSE(target_->IsPageEligible(edu_result, web_contents()));

  auto shopping_result = CreateAnnotationResult(CategoryType::kShopping, 70);
  EXPECT_TRUE(target_->IsPageEligible(shopping_result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest, IsPageEligible_LowScoreShopping) {
  auto result = CreateAnnotationResult(CategoryType::kShopping, 50);
  EXPECT_FALSE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest, IsPageEligible_HighScoreShopping) {
  auto result = CreateAnnotationResult(CategoryType::kShopping, 70);
  EXPECT_TRUE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest, IsPageEligible_ShoppingDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      contextual_tasks::kContextualSearchContextualCuesHandleShopping);

  auto shopping_result = CreateAnnotationResult(CategoryType::kShopping, 70);
  EXPECT_FALSE(target_->IsPageEligible(shopping_result, web_contents()));

  auto edu_result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_TRUE(target_->IsPageEligible(edu_result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest,
       IsPageEligible_HighScoreShopping_PdfDiscarded) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateAnnotationResult(CategoryType::kShopping, 80);
  EXPECT_FALSE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest,
       IsPageEligible_HighScoreEdu_PdfNotDiscarded) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_TRUE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest,
       IsPageEligible_HighScoreEduAndShopping_PdfDiscarded) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateMultiAnnotationResult(CategoryType::kEducation, 80,
                                            CategoryType::kShopping, 80);
  EXPECT_FALSE(target_->IsPageEligible(result, web_contents()));
}

class ContextualSearchCueTargetDoNotDiscardShoppingPdfsTest
    : public ContextualSearchCueTargetTest {
 public:
  ContextualSearchCueTargetDoNotDiscardShoppingPdfsTest()
      : ContextualSearchCueTargetTest(/*discard_shopping_pdfs=*/false) {}
};

TEST_F(ContextualSearchCueTargetDoNotDiscardShoppingPdfsTest,
       IsPageEligible_HighScoreEdu_Pdf) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_TRUE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetDoNotDiscardShoppingPdfsTest,
       IsPageEligible_HighScoreShopping_Pdf) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateAnnotationResult(CategoryType::kShopping, 80);
  EXPECT_TRUE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetDoNotDiscardShoppingPdfsTest,
       IsPageEligible_HighScoreEduAndShopping_Pdf) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateMultiAnnotationResult(CategoryType::kEducation, 80,
                                            CategoryType::kShopping, 80);
  EXPECT_TRUE(target_->IsPageEligible(result, web_contents()));
}

TEST_F(ContextualSearchCueTargetTest, CueActionDataFromResponse) {
  optimization_guide::proto::ContextualCue cue;
  cue.mutable_contextual_search_surface()->set_query("best study tips");

  std::vector<tabs::TabHandle> tabs = {tabs::TabHandle(123)};
  contextual_cueing::CueActionData data =
      target_->CueActionDataFromResponse(cue, tabs);

  ASSERT_TRUE(
      std::holds_alternative<contextual_cueing::ContextualSearchCueActionData>(
          data));
  const auto& cs_data =
      std::get<contextual_cueing::ContextualSearchCueActionData>(data);
  EXPECT_EQ(cs_data.query, "best study tips");
  EXPECT_EQ(cs_data.tabs_to_share, tabs);
}

TEST_F(ContextualSearchCueTargetTest,
       CueActionDataFromResponse_MissingSurface) {
  optimization_guide::proto::ContextualCue cue;
  cue.mutable_gemini_in_chrome_surface()->set_prompt("prompt");

  contextual_cueing::CueActionData data =
      target_->CueActionDataFromResponse(cue, {});

  ASSERT_TRUE(
      std::holds_alternative<contextual_cueing::ContextualSearchCueActionData>(
          data));
  const auto& cs_data =
      std::get<contextual_cueing::ContextualSearchCueActionData>(data);
  EXPECT_TRUE(cs_data.query.empty());
  EXPECT_TRUE(cs_data.tabs_to_share.empty());
}

TEST_F(ContextualSearchCueTargetTest, MetadataAndProperties) {
  EXPECT_EQ(target_->GetType(),
            contextual_cueing::CueTargetType::kContextualSearch);
  EXPECT_EQ(
      target_->GetSurface(),
      optimization_guide::proto::CONTEXTUAL_CUEING_SURFACE_CONTEXTUAL_SEARCH);
  EXPECT_TRUE(target_->RequiresModelExecution());
  EXPECT_FALSE(target_->SupportsEditPrompt());
  EXPECT_TRUE(target_->SupportsIntrusiveness(
      contextual_cueing::CueIntrusiveness::kLoud));
  EXPECT_FALSE(target_->SupportsIntrusiveness(
      contextual_cueing::CueIntrusiveness::kQuiet));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualSearchCueTargetTest,
       OnAnchoredMessageClicked_StartsContextualAimQueryInSidePanel) {
  ContextualSearchServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<MockContextualSearchService>(
            /*identity_manager=*/nullptr,
            /*url_loader_factory=*/nullptr,
            /*template_url_service=*/nullptr,
            /*variations_client=*/nullptr, version_info::Channel::UNKNOWN,
            /*locale=*/"");
      }));

  auto* contextual_search_service = static_cast<MockContextualSearchService*>(
      ContextualSearchServiceFactory::GetForProfile(profile()));
  ASSERT_TRUE(contextual_search_service);

  const GURL expected_url("https://www.google.com/search?q=compare+headphones");
  auto session_handle =
      std::make_unique<testing::NiceMock<MockContextualSearchSessionHandle>>();
  EXPECT_CALL(*session_handle, NotifySessionStarted()).Times(1);
  EXPECT_CALL(*session_handle, CreateSearchUrl(testing::_, testing::_))
      .WillOnce(
          [&](std::unique_ptr<
                  ContextualSearchContextController::CreateSearchUrlRequestInfo>
                  request_info,
              base::OnceCallback<void(GURL)> callback) {
            ASSERT_TRUE(request_info);
            EXPECT_EQ(request_info->query_text, "compare headphones");
            EXPECT_EQ(
                request_info->aim_entry_point,
                omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_CONTEXTUAL_CUE);
            EXPECT_EQ(request_info->invocation_source,
                      lens::LensOverlayInvocationSource::kContextualCue);
            std::move(callback).Run(expected_url);
          });

  EXPECT_CALL(
      *contextual_search_service,
      CreateSession(testing::_, ContextualSearchSource::kContextualCue,
                    std::optional<lens::LensOverlayInvocationSource>(
                        lens::LensOverlayInvocationSource::kContextualCue)))
      .WillOnce(testing::Return(std::move(session_handle)));

  EXPECT_CALL(*mock_lens_search_controller_,
              StartContextualAimQueryInSidePanel(
                  expected_url, testing::_,
                  omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_CONTEXTUAL_CUE))
      .WillOnce(
          [](const GURL&,
             std::unique_ptr<contextual_search::ContextualSearchSessionHandle>&
                 handle,
             omnibox::ChromeAimEntryPoint) {
            EXPECT_TRUE(handle);
            handle.reset();
            return true;
          });

  contextual_cueing::ContextualSearchCueActionData cs_data;
  cs_data.query = "compare headphones";
  target_->OnAnchoredMessageClicked(cs_data);
}

TEST_F(ContextualSearchCueTargetTest,
       OnAnchoredMessageClicked_SidePanelNotAvailableDoesNotStartQuery) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{contextual_tasks::kContextualTasks,
                             contextual_tasks::kContextualTasksSidePanel,
                             contextual_tasks::kContextualTasksRearchitecture});

  ContextualSearchServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<MockContextualSearchService>(
            /*identity_manager=*/nullptr,
            /*url_loader_factory=*/nullptr,
            /*template_url_service=*/nullptr,
            /*variations_client=*/nullptr, version_info::Channel::UNKNOWN,
            /*locale=*/"");
      }));

  auto* contextual_search_service = static_cast<MockContextualSearchService*>(
      ContextualSearchServiceFactory::GetForProfile(profile()));
  ASSERT_TRUE(contextual_search_service);

  const GURL expected_url("https://www.google.com/search?q=compare+headphones");
  auto session_handle =
      std::make_unique<testing::NiceMock<MockContextualSearchSessionHandle>>();
  EXPECT_CALL(*session_handle, NotifySessionStarted()).Times(1);
  EXPECT_CALL(*session_handle, CreateSearchUrl(testing::_, testing::_))
      .WillOnce(
          [&](std::unique_ptr<
                  ContextualSearchContextController::CreateSearchUrlRequestInfo>
                  request_info,
              base::OnceCallback<void(GURL)> callback) {
            std::move(callback).Run(expected_url);
          });

  EXPECT_CALL(
      *contextual_search_service,
      CreateSession(testing::_, ContextualSearchSource::kContextualCue,
                    std::optional<lens::LensOverlayInvocationSource>(
                        lens::LensOverlayInvocationSource::kContextualCue)))
      .WillOnce(testing::Return(std::move(session_handle)));

  EXPECT_CALL(
      *mock_lens_search_controller_,
      StartContextualAimQueryInSidePanel(testing::_, testing::_, testing::_))
      .Times(0);

  contextual_cueing::ContextualSearchCueActionData cs_data;
  cs_data.query = "compare headphones";
  target_->OnAnchoredMessageClicked(cs_data);
}
#endif
}  // namespace

// ---------------------------------------------------------------------------
// Async CheckEligibility tests for ContextualSearchCueTabState
// ---------------------------------------------------------------------------

class ContextualSearchCueTargetAsyncTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ContextualSearchCueTargetAsyncTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {contextual_cueing::kContextualCueingV2,
             {{"ContextualCueingV2EduClassifierThreshold", "0.7"},
              {"ContextualCueingV2ShoppingClassifierThreshold", "0.6"}}},
            {contextual_tasks::kContextualSearchContextualCuesHandleEdu, {}},
            {contextual_tasks::kContextualSearchContextualCuesHandleShopping,
             {}},
        },
        {});
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
            {TestingProfile::TestingFactory{
                 PageContentAnnotationsServiceFactory::GetInstance(),
                 base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
                   return page_content_annotations::
                       TestPageContentAnnotationsService::Create(
                           /*optimization_guide_model_provider=*/nullptr,
                           /*history_service=*/nullptr);
                 })},
             TestingProfile::TestingFactory{
                 HistoryServiceFactory::GetInstance(),
                 base::BindRepeating(
                     [](content::BrowserContext* context)
                         -> std::unique_ptr<KeyedService> { return nullptr; })},
             TestingProfile::TestingFactory{
                 SyncServiceFactory::GetInstance(),
                 base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
                   return std::make_unique<syncer::TestSyncService>();
                 })}});
  }

  syncer::TestSyncService* GetTestSyncService() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile()));
  }

  void SetHistorySyncEnabled(bool enabled) {
    GetTestSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kHistory, enabled);
    GetTestSyncService()->FireStateChanged();
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    mock_tab_ = std::make_unique<tabs::MockTabInterface>();
    EXPECT_CALL(*mock_tab_, GetProfile())
        .WillRepeatedly(testing::Return(profile()));
    EXPECT_CALL(*mock_tab_, GetContents())
        .WillRepeatedly(testing::Return(web_contents()));
    EXPECT_CALL(*mock_tab_, GetUnownedUserDataHost())
        .WillRepeatedly(testing::ReturnRef(user_data_host_));

    target_ = std::make_unique<ContextualSearchCueTarget>(
        /*optimization_guide_keyed_service=*/nullptr, *mock_tab_);

    cue_tab_state_ = std::make_unique<ContextualSearchCueTabState>(*mock_tab_);
  }

  void TearDown() override {
    target_.reset();
    cue_tab_state_.reset();
    mock_tab_.reset();
    identity_test_env_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  bool IsEligible(base::WeakPtr<content::WebContents> contents) {
    base::test::TestFuture<bool, contextual_cueing::CueTarget::ContentGenerator>
        future;
    target_->CheckEligibility(std::move(contents),
                              contextual_cueing::CueIntrusiveness::kLoud,
                              future.GetCallback());
    const auto& [eligible, unused_generator] = future.Get();
    return eligible;
  }

  PageContentAnnotationsResult CreateEligibleResult() {
    return PageContentAnnotationsResult::CreateCategoryResults(
        {{CategoryType::kEducation, 0.9f}});
  }

  PageContentAnnotationsResult CreateIneligibleResult() {
    return PageContentAnnotationsResult::CreateCategoryResults(
        {{CategoryType::kEducation, 0.3f}});
  }

  page_content_annotations::HistoryVisit CreateVisit(const GURL& url) {
    page_content_annotations::HistoryVisit visit(base::Time::Now(), url);
    if (web_contents()->GetController().GetLastCommittedEntry()) {
      visit.nav_entry_timestamp = web_contents()
                                      ->GetController()
                                      .GetLastCommittedEntry()
                                      ->GetTimestamp();
    }
    return visit;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;

  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  ui::UnownedUserDataHost user_data_host_;
  std::unique_ptr<tabs::MockTabInterface> mock_tab_;
  std::unique_ptr<ContextualSearchCueTarget> target_;
  std::unique_ptr<ContextualSearchCueTabState> cue_tab_state_;
};

TEST_F(ContextualSearchCueTargetAsyncTest, CheckEligibility_NullWebContents) {
  EXPECT_FALSE(IsEligible(nullptr));
}

TEST_F(ContextualSearchCueTargetAsyncTest,
       CheckEligibility_NoAnnotationService) {
  cue_tab_state_->SetAnnotationServiceForTesting(nullptr);
  EXPECT_FALSE(IsEligible(web_contents()->GetWeakPtr()));
}

TEST_F(ContextualSearchCueTargetAsyncTest, CheckEligibility_CacheHit_Eligible) {
  const GURL url("https://example.com/edu");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateEligibleResult());

  EXPECT_TRUE(IsEligible(web_contents()->GetWeakPtr()));
}

TEST_F(ContextualSearchCueTargetAsyncTest,
       CheckEligibility_CacheHit_Ineligible) {
  const GURL url("https://example.com/low");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateIneligibleResult());

  EXPECT_FALSE(IsEligible(web_contents()->GetWeakPtr()));
}

TEST_F(ContextualSearchCueTargetAsyncTest,
       CheckEligibility_CacheMiss_AnnotationArrives) {
  const GURL url("https://example.com/pending");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  bool eligible = false;
  bool callback_ran = false;
  target_->CheckEligibility(
      web_contents()->GetWeakPtr(), contextual_cueing::CueIntrusiveness::kLoud,
      base::BindOnce(
          [](bool* out_eligible, bool* out_ran, bool eligible,
             contextual_cueing::CueTarget::ContentGenerator) {
            *out_eligible = eligible;
            *out_ran = true;
          },
          &eligible, &callback_ran));

  EXPECT_FALSE(callback_ran);

  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateEligibleResult());
  EXPECT_TRUE(base::test::RunUntil([&]() { return callback_ran; }));

  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(eligible);
}

TEST_F(ContextualSearchCueTargetAsyncTest,
       CheckEligibility_DisablingHistorySyncCancelsPendingAndClearsCache) {
  const GURL url("https://example.com/edu");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  // Start an in-flight eligibility check (cache miss).
  base::test::TestFuture<bool, contextual_cueing::CueTarget::ContentGenerator>
      future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  // Disabling History Sync should immediately cancel the pending check without
  // waiting for the annotation timeout timer.
  SetHistorySyncEnabled(false);
  const auto& [eligible, unused_generator] = future.Get();
  EXPECT_FALSE(eligible);

  // While History Sync is off, CheckEligibility() should fail fast.
  EXPECT_FALSE(IsEligible(web_contents()->GetWeakPtr()));

  // Re-enable History Sync, populate the cache, then disable History Sync
  // and verify that cached_result_ was cleared.
  SetHistorySyncEnabled(true);
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateEligibleResult());
  EXPECT_TRUE(IsEligible(web_contents()->GetWeakPtr()));

  SetHistorySyncEnabled(false);
  SetHistorySyncEnabled(true);

  // Because disabling History Sync cleared cached_result_, a subsequent check
  // must wait for a new annotation rather than resolving from the stale cache.
  base::test::TestFuture<bool, contextual_cueing::CueTarget::ContentGenerator>
      trailing_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            trailing_future.GetCallback());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(trailing_future.IsReady());

  SetHistorySyncEnabled(false);
  const auto& [trailing_eligible, unused_trailing_generator] =
      trailing_future.Get();
  EXPECT_FALSE(trailing_eligible);
}

}  // namespace contextual_search
