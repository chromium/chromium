// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/suggestions/glic_cue_target.h"

#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/account_settings/account_setting_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_cueing/prefs.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/suggestions/glic_cue_tab_state.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/page_content_annotations/page_content_annotations_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/account_settings/account_settings.h"
#include "components/account_settings/mock_account_setting_service.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/page_content_annotations/core/page_category_classifier_bridge.h"
#include "components/page_content_annotations/core/page_content_annotations_common.h"
#include "components/page_content_annotations/core/test_page_content_annotations_service.h"
#include "components/pdf/common/constants.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#endif

namespace glic {
namespace {

using ::page_content_annotations::Category;
using ::page_content_annotations::CategoryType;
using ::page_content_annotations::PageContentAnnotationsResult;

class GlicCueTargetTest : public ChromeRenderViewHostTestHarness {
 public:
  explicit GlicCueTargetTest(bool discard_shopping_pdfs = true,
                             bool enable_travel = false) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {contextual_cueing::kContextualCueingV2,
         {{"ContextualCueingV2EduClassifierThreshold", "0.7"},
          {"ContextualCueingV2ShoppingClassifierThreshold", "0.6"},
          {"ContextualCueingV2TravelClassifierThreshold", "0.75"},
          {"ContextualCueingV2DiscardShoppingPdfs",
           discard_shopping_pdfs ? "true" : "false"}}},
        {features::kGlicContextualCuesHandleEdu, {}},
    };
    std::vector<base::test::FeatureRef> disabled_features;
    if (enable_travel) {
      enabled_features.push_back(
          {features::kGlicContextualCuesHandleTravel, {}});
    } else {
      disabled_features.push_back(features::kGlicContextualCuesHandleTravel);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
            {TestingProfile::TestingFactory{
                SyncServiceFactory::GetInstance(),
                base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
                  return std::make_unique<syncer::TestSyncService>();
                })}});
  }

  void SetUp() override {
    TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
        /*profile_manager=*/true);
    ChromeRenderViewHostTestHarness::SetUp();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());

    // We don't strictly need these to be fully functional because
    // GetMatchedUcbTargetKeys doesn't use them, but the constructor requires
    // them.
    actor_keyed_service_ = CreateActorKeyedService();
    mock_glic_keyed_service_ = std::make_unique<MockGlicKeyedService>(
        profile(), IdentityManagerFactory::GetForProfile(profile()),
        TestingBrowserProcess::GetGlobal()->profile_manager(),
        &glic_profile_manager_, nullptr, actor_keyed_service_.get());

    mock_tab_ = std::make_unique<tabs::MockTabInterface>();
    EXPECT_CALL(*mock_tab_, GetProfile())
        .WillRepeatedly(testing::Return(profile()));
#if !BUILDFLAG(IS_ANDROID)
    mock_browser_window_interface_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    EXPECT_CALL(*mock_tab_, GetBrowserWindowInterface())
        .WillRepeatedly(testing::Return(mock_browser_window_interface_.get()));
#endif

    target_ = std::make_unique<GlicCueTarget>(
        *mock_glic_keyed_service_,
        /*optimization_guide_keyed_service=*/nullptr, *mock_tab_);
  }

  void TearDown() override {
    target_.reset();
#if !BUILDFLAG(IS_ANDROID)
    mock_browser_window_interface_.reset();
#endif
    mock_tab_.reset();
    mock_glic_keyed_service_.reset();
    actor_keyed_service_.reset();
    identity_test_env_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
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

  virtual std::unique_ptr<actor::ActorKeyedServiceFake>
  CreateActorKeyedService() {
    return nullptr;
  }

  bool IsPageEligible(const PageContentAnnotationsResult& result) const {
    return !target_->GetMatchedUcbTargetKeys(result, web_contents()).empty();
  }

 protected:
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass_;
  base::test::ScopedFeatureList feature_list_;

  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  GlicProfileManager glic_profile_manager_;

  std::unique_ptr<tabs::MockTabInterface> mock_tab_;
#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>
      mock_browser_window_interface_;
#endif
  std::unique_ptr<actor::ActorKeyedServiceFake> actor_keyed_service_;
  std::unique_ptr<MockGlicKeyedService> mock_glic_keyed_service_;

  std::unique_ptr<GlicCueTarget> target_;
};

#if !BUILDFLAG(IS_ANDROID)
TEST_F(GlicCueTargetTest, IsEligible_HistorySync) {
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_CALL(*mock_glic_keyed_service_, IsPanelShowingForBrowser(testing::_))
      .WillRepeatedly(testing::Return(false));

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

TEST_F(GlicCueTargetTest, IsEligible_IgnoresControllerOwnedPrefs) {
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_CALL(*mock_glic_keyed_service_, IsPanelShowingForBrowser(testing::_))
      .WillRepeatedly(testing::Return(false));
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::GetSettingEnabledPrefName(
          optimization_guide::UserVisibleFeatureKey::kContextualCueing),
      static_cast<int>(
          optimization_guide::prefs::FeatureOptInState::kDisabled));
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(
          contextual_cueing::ChromeSuggestionsSettingsValue::kDisabled));
  EXPECT_TRUE(target_->IsEligible());
}

// Like `GlicCueTargetTest`, but the profile is latched to Gemini Enterprise.
class GlicCueTargetGeminiEnterpriseTest : public GlicCueTargetTest {
 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

// Gemini Enterprise doesn't support contextual cueing.
TEST_F(GlicCueTargetGeminiEnterpriseTest, IsEligible_Ineligible) {
  ASSERT_EQ(GetGlicProviderSpec(profile()).GetSettingsSectionId(),
            kGeminiEnterpriseSettingsSectionId);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_CALL(*mock_glic_keyed_service_, IsPanelShowingForBrowser(testing::_))
      .WillRepeatedly(testing::Return(false));

  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  EXPECT_FALSE(target_->IsEligible());
}

TEST_F(GlicCueTargetGeminiEnterpriseTest,
       SupportsPersonalContext_FalseForGeminiEnterprise) {
  AccountSettingServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        auto mock = std::make_unique<
            testing::NiceMock<account_settings::MockAccountSettingService>>();
        ON_CALL(*mock, GetBoolean(testing::_))
            .WillByDefault(testing::Return(true));
        return mock;
      }));
  EXPECT_FALSE(target_->SupportsPersonalContext());
}

TEST_F(GlicCueTargetTest, IsEligible_NoBrowserWindow) {
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);

  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  EXPECT_CALL(*mock_tab_, GetBrowserWindowInterface())
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_FALSE(target_->IsEligible());
}

TEST_F(GlicCueTargetTest, IsEligible_ActiveUserBackoff) {
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_CALL(*mock_glic_keyed_service_, IsPanelShowingForBrowser(testing::_))
      .WillRepeatedly(testing::Return(false));

  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  // Never invoked -> Eligible.
  profile()->GetPrefs()->ClearPref(prefs::kGlicLastInvokedTime);
  EXPECT_TRUE(target_->IsEligible());

  // Invoked 1 day ago (< 2 days default) -> Ineligible.
  profile()->GetPrefs()->SetTime(prefs::kGlicLastInvokedTime,
                                 base::Time::Now() - base::Days(1));
  EXPECT_FALSE(target_->IsEligible());

  // Invoked 3 days ago (>= 2 days default) -> Eligible.
  profile()->GetPrefs()->SetTime(prefs::kGlicLastInvokedTime,
                                 base::Time::Now() - base::Days(3));
  EXPECT_TRUE(target_->IsEligible());
}

TEST_F(GlicCueTargetTest, IsEligible_ActiveUserBackoff_CustomParam) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicContextualCueV2ActiveUserBackoff,
      {{"MinDaysSinceLastInvocation", "5"}});

  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_CALL(*mock_glic_keyed_service_, IsPanelShowingForBrowser(testing::_))
      .WillRepeatedly(testing::Return(false));

  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  // Invoked 3 days ago (< 5 days) -> Ineligible.
  profile()->GetPrefs()->SetTime(prefs::kGlicLastInvokedTime,
                                 base::Time::Now() - base::Days(3));
  EXPECT_FALSE(target_->IsEligible());

  // Invoked 6 days ago (>= 5 days) -> Eligible.
  profile()->GetPrefs()->SetTime(prefs::kGlicLastInvokedTime,
                                 base::Time::Now() - base::Days(6));
  EXPECT_TRUE(target_->IsEligible());
}

TEST_F(GlicCueTargetTest, IsEligible_ActiveUserBackoff_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kGlicContextualCueV2ActiveUserBackoff);

  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_CALL(*mock_glic_keyed_service_, IsPanelShowingForBrowser(testing::_))
      .WillRepeatedly(testing::Return(false));

  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  // Invoked 1 hour ago -> Still eligible because feature is disabled.
  profile()->GetPrefs()->SetTime(prefs::kGlicLastInvokedTime,
                                 base::Time::Now() - base::Hours(1));
  EXPECT_TRUE(target_->IsEligible());
}

TEST_F(GlicCueTargetTest, IsEligible_VerticalFeaturesDisabled) {
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_CALL(*mock_glic_keyed_service_, IsPanelShowingForBrowser(testing::_))
      .WillRepeatedly(testing::Return(false));

  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile()));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);

  {
    // Only Edu disabled -> still eligible (Shopping enabled).
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kGlicContextualCuesHandleEdu);
    EXPECT_TRUE(target_->IsEligible());
  }

  {
    // All verticals disabled -> ineligible.
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{features::kGlicContextualCuesHandleEdu,
                               features::kGlicContextualCuesHandleShopping,
                               features::kGlicContextualCuesHandleTravel});
    EXPECT_FALSE(GlicCueTarget::IsAnyVerticalEnabled());
    EXPECT_FALSE(target_->IsEligible());
  }

  {
    // Only Travel enabled -> still eligible.
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        /*enabled_features=*/{features::kGlicContextualCuesHandleTravel},
        /*disabled_features=*/{features::kGlicContextualCuesHandleEdu,
                               features::kGlicContextualCuesHandleShopping});
    EXPECT_TRUE(GlicCueTarget::IsAnyVerticalEnabled());
    EXPECT_TRUE(target_->IsEligible());
  }
}
#endif

TEST_F(GlicCueTargetTest, IsPageEligible_LowScoreEdu) {
  auto result = CreateAnnotationResult(CategoryType::kEducation, 60);
  EXPECT_FALSE(IsPageEligible(result));
}

TEST_F(GlicCueTargetTest, IsPageEligible_HighScoreEdu) {
  auto result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_TRUE(IsPageEligible(result));
}

TEST_F(GlicCueTargetTest, IsPageEligible_HighScoreEdu_Disabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kGlicContextualCuesHandleEdu);

  auto edu_result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_FALSE(IsPageEligible(edu_result));

  auto shopping_result = CreateAnnotationResult(CategoryType::kShopping, 70);
  EXPECT_TRUE(IsPageEligible(shopping_result));
}

TEST_F(GlicCueTargetTest, IsPageEligible_LowScoreShopping) {
  auto result = CreateAnnotationResult(CategoryType::kShopping, 50);
  EXPECT_FALSE(IsPageEligible(result));
}

TEST_F(GlicCueTargetTest, IsPageEligible_HighScoreShopping) {
  auto result = CreateAnnotationResult(CategoryType::kShopping, 70);
  EXPECT_TRUE(IsPageEligible(result));
}

TEST_F(GlicCueTargetTest, IsPageEligible_HighScoreShopping_Disabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kGlicContextualCuesHandleShopping);

  auto shopping_result = CreateAnnotationResult(CategoryType::kShopping, 70);
  EXPECT_FALSE(IsPageEligible(shopping_result));

  auto edu_result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_TRUE(IsPageEligible(edu_result));
}

TEST_F(GlicCueTargetTest, IsPageEligible_HighScoreShopping_PdfDiscarded) {
  // Simulate a PDF.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateAnnotationResult(CategoryType::kShopping, 80);
  // Although it's high score shopping, we discard shopping PDFs.
  EXPECT_FALSE(IsPageEligible(result));
}

TEST_F(GlicCueTargetTest, IsPageEligible_HighScoreEdu_PdfNotDiscarded) {
  // Simulate a PDF.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateAnnotationResult(CategoryType::kEducation, 80);
  // High score edu PDFs are still eligible.
  EXPECT_TRUE(IsPageEligible(result));
}

TEST_F(GlicCueTargetTest, IsPageEligible_HighScoreEduAndShopping_PdfDiscarded) {
  // Simulate a PDF.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateMultiAnnotationResult(CategoryType::kEducation, 80,
                                            CategoryType::kShopping, 80);
  // When kDiscardShoppingPdfs is true, having shopping present disqualifies it.
  EXPECT_FALSE(IsPageEligible(result));
}

TEST_F(GlicCueTargetTest,
       IsPageEligible_ShoppingPdfStillDiscardedWhenShoppingFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kGlicContextualCuesHandleShopping);

  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateMultiAnnotationResult(CategoryType::kEducation, 90,
                                            CategoryType::kShopping, 80);
  // Even when Shopping cues are disabled, shopping PDFs are still discarded
  // for Edu when kDiscardShoppingPdfs is enabled.
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(result, web_contents()),
              testing::IsEmpty());
  EXPECT_FALSE(IsPageEligible(result));

  // Non-shopping Edu PDFs (including sub-threshold shopping scores) must
  // remain eligible for Edu while Shopping cues are disabled.
  auto edu_only_pdf = CreateAnnotationResult(CategoryType::kEducation, 90);
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(edu_only_pdf, web_contents()),
              testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu));

  auto low_shopping_pdf = CreateMultiAnnotationResult(
      CategoryType::kEducation, 90, CategoryType::kShopping, 50);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(low_shopping_pdf, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu));
}

TEST_F(GlicCueTargetTest,
       GetMatchedUcbTargetKeys_OrdersMatchedVerticalsByScore) {
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateAnnotationResult(CategoryType::kEducation, 80), web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateAnnotationResult(CategoryType::kShopping, 70), web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping));

  // Dual-match returns all eligible verticals ordered by descending classifier
  // score, breaking exact ties by vertical precedence (Shopping before Edu).
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateMultiAnnotationResult(CategoryType::kEducation, 85,
                                      CategoryType::kShopping, 75),
          web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateMultiAnnotationResult(CategoryType::kEducation, 75,
                                      CategoryType::kShopping, 85),
          web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicEdu));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateMultiAnnotationResult(CategoryType::kEducation, 80,
                                      CategoryType::kShopping, 80),
          web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicEdu));
}

TEST_F(GlicCueTargetTest, GetMatchedUcbTargetKeys_EdgeCases) {
  // Duplicate category entries deduplicate per vertical and use the maximum
  // score for ordering regardless of entry order.
  auto duplicate_desc = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kEducation, 0.95f},
       {CategoryType::kEducation, 0.75f},
       {CategoryType::kShopping, 0.85f}});
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(duplicate_desc, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping));

  auto duplicate_asc = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kEducation, 0.75f},
       {CategoryType::kEducation, 0.95f},
       {CategoryType::kShopping, 0.85f}});
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(duplicate_asc, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping));

  // NaN classifier scores are rejected cleanly and do not corrupt ordering or
  // duplicate score aggregation.
  const float nan = std::numeric_limits<float>::quiet_NaN();
  auto nan_categories = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kEducation, nan},
       {CategoryType::kShopping, nan},
       {CategoryType::kEducation, 0.85f}});
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(nan_categories, web_contents()),
              testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu));

  // Non-PDF dual-match respects disabled Edu flag and returns only Shopping.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kGlicContextualCuesHandleEdu);
    EXPECT_THAT(
        target_->GetMatchedUcbTargetKeys(
            CreateMultiAnnotationResult(CategoryType::kEducation, 90,
                                        CategoryType::kShopping, 70),
            web_contents()),
        testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping));
  }

  // Non-shopping PDF returns matched non-shopping verticals and empty
  // otherwise. A NaN shopping score must not discard an eligible Edu PDF.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateAnnotationResult(CategoryType::kEducation, 80), web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu));
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(nan_categories, web_contents()),
              testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateAnnotationResult(CategoryType::kEducation, 60), web_contents()),
      testing::IsEmpty());
}

TEST_F(GlicCueTargetTest, IsPageEligible_HighScoreTravel_Disabled) {
  auto travel_result = CreateAnnotationResult(CategoryType::kTravel, 95);
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(travel_result, web_contents()),
              testing::IsEmpty());

  auto travel_and_shopping = CreateMultiAnnotationResult(
      CategoryType::kTravel, 95, CategoryType::kShopping, 70);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(travel_and_shopping, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping));
}

class GlicCueTargetTravelEnabledTest : public GlicCueTargetTest {
 public:
  GlicCueTargetTravelEnabledTest()
      : GlicCueTargetTest(/*discard_shopping_pdfs=*/true,
                          /*enable_travel=*/true) {}
};

TEST_F(GlicCueTargetTravelEnabledTest, TravelThresholdAndNaNSafety) {
  // Below and equal to 0.75 threshold -> ineligible.
  EXPECT_FALSE(
      IsPageEligible(CreateAnnotationResult(CategoryType::kTravel, 70)));
  EXPECT_FALSE(
      IsPageEligible(CreateAnnotationResult(CategoryType::kTravel, 75)));

  // Above 0.75 threshold -> eligible with kGlicTravel.
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateAnnotationResult(CategoryType::kTravel, 85), web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel));

  // NaN Travel score is rejected cleanly.
  const float nan = std::numeric_limits<float>::quiet_NaN();
  auto nan_travel = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kTravel, nan}});
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(nan_travel, web_contents()),
              testing::IsEmpty());
}

TEST_F(GlicCueTargetTravelEnabledTest,
       GetMatchedUcbTargetKeys_TravelOrderingAndTieBreaking) {
  // Travel higher than Shopping -> Travel first.
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateMultiAnnotationResult(CategoryType::kShopping, 85,
                                      CategoryType::kTravel, 95),
          web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel,
                           contextual_cueing::UcbTargetKey::kGlicShopping));

  // Shopping higher than Travel -> Shopping first.
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateMultiAnnotationResult(CategoryType::kShopping, 95,
                                      CategoryType::kTravel, 85),
          web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicTravel));

  // Three-way exact score tie follows table precedence: Shopping, Edu, Travel.
  auto three_way_tie = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kTravel, 0.90f},
       {CategoryType::kEducation, 0.90f},
       {CategoryType::kShopping, 0.90f}});
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(three_way_tie, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicTravel));

  // Edu vs Travel score ordering (Travel > Edu and Edu > Travel).
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(
                  CreateMultiAnnotationResult(CategoryType::kEducation, 80,
                                              CategoryType::kTravel, 95),
                  web_contents()),
              testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel,
                                   contextual_cueing::UcbTargetKey::kGlicEdu));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(
          CreateMultiAnnotationResult(CategoryType::kEducation, 95,
                                      CategoryType::kTravel, 80),
          web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicTravel));

  // Duplicate Travel entries deduplicate using the max score.
  auto duplicate_travel = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kTravel, 0.80f},
       {CategoryType::kTravel, 0.95f},
       {CategoryType::kShopping, 0.85f}});
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(duplicate_travel, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel,
                           contextual_cueing::UcbTargetKey::kGlicShopping));
}

TEST_F(GlicCueTargetTravelEnabledTest, ShoppingAndTravelPdfHandling) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  // Shopping + Travel PDF is always dropped when kDiscardShoppingPdfs is true.
  auto shopping_and_travel_pdf = CreateMultiAnnotationResult(
      CategoryType::kShopping, 80, CategoryType::kTravel, 95);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(shopping_and_travel_pdf, web_contents()),
      testing::IsEmpty());

  // Travel-only PDF remains eligible.
  auto travel_only_pdf = CreateAnnotationResult(CategoryType::kTravel, 95);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(travel_only_pdf, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel));

  // Sub-threshold Shopping + high Travel PDF remains eligible for Travel.
  auto low_shopping_travel_pdf = CreateMultiAnnotationResult(
      CategoryType::kShopping, 50, CategoryType::kTravel, 95);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(low_shopping_travel_pdf, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel));

  // Even when Shopping cues are disabled, Shopping + Travel PDFs remain
  // discarded while Travel-only and sub-threshold-Shopping PDFs stay eligible.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kGlicContextualCuesHandleShopping);
    EXPECT_THAT(target_->GetMatchedUcbTargetKeys(shopping_and_travel_pdf,
                                                 web_contents()),
                testing::IsEmpty());
    EXPECT_THAT(
        target_->GetMatchedUcbTargetKeys(travel_only_pdf, web_contents()),
        testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel));
    EXPECT_THAT(
        target_->GetMatchedUcbTargetKeys(low_shopping_travel_pdf,
                                         web_contents()),
        testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel));
  }
}

TEST_F(GlicCueTargetTest, HomepageGuardingForEduAndShopping) {
  auto shopping_and_edu = CreateMultiAnnotationResult(
      CategoryType::kShopping, 80, CategoryType::kEducation, 90);

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(shopping_and_edu, web_contents()),
      testing::IsEmpty());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/us/en"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(shopping_and_edu, web_contents()),
      testing::IsEmpty());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/products/123"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(shopping_and_edu, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping));
}

TEST_F(GlicCueTargetTravelEnabledTest,
       HomepageDisallowsTravelWithoutAutobrowse) {
  ASSERT_FALSE(mock_glic_keyed_service_->HasActorPolicyChecker());
  auto all_verticals = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kShopping, 0.90f},
       {CategoryType::kEducation, 0.95f},
       {CategoryType::kTravel, 0.85f}});

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/"));
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
              testing::IsEmpty());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/us/en"));
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
              testing::IsEmpty());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/deals/flight"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicTravel));
}

class GlicCueTargetTravelAutobrowseTest
    : public GlicCueTargetTravelEnabledTest {
 public:
  GlicCueTargetTravelAutobrowseTest() {
    autobrowse_features_.InitWithFeatures(
        {features::kGlicActor, features::kGlicActorPolicyControlExemption}, {});
  }

  std::unique_ptr<actor::ActorKeyedServiceFake> CreateActorKeyedService()
      override {
    return std::make_unique<actor::ActorKeyedServiceFake>(profile());
  }

 private:
  base::test::ScopedFeatureList autobrowse_features_;
};

TEST_F(GlicCueTargetTravelAutobrowseTest,
       HomepageAllowsTravelOnlyWhenAutobrowseEnabled) {
  ASSERT_TRUE(mock_glic_keyed_service_->HasActorPolicyChecker());
  ASSERT_TRUE(mock_glic_keyed_service_->actor_policy_checker().CanActOnWeb());

  auto all_verticals = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kShopping, 0.90f},
       {CategoryType::kEducation, 0.95f},
       {CategoryType::kTravel, 0.85f}});

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel));

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/us/en"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel));

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/deals/flight"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicTravel));

  // Shopping + Travel PDF on a homepage is still discarded by
  // kDiscardShoppingPdfs.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/"));
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
              testing::IsEmpty());
}

TEST_F(GlicCueTargetTravelAutobrowseTest,
       HomepageDisallowsTravelWhenCanActOnWebIsFalse) {
  base::test::ScopedFeatureList disable_exemption;
  disable_exemption.InitAndDisableFeature(
      features::kGlicActorPolicyControlExemption);
  // Re-evaluate policy checker with the exemption disabled.
  target_.reset();
  mock_glic_keyed_service_ = std::make_unique<MockGlicKeyedService>(
      profile(), IdentityManagerFactory::GetForProfile(profile()),
      TestingBrowserProcess::GetGlobal()->profile_manager(),
      &glic_profile_manager_, nullptr, actor_keyed_service_.get());
  target_ = std::make_unique<GlicCueTarget>(
      *mock_glic_keyed_service_,
      /*optimization_guide_keyed_service=*/nullptr, *mock_tab_);
  ASSERT_FALSE(mock_glic_keyed_service_->actor_policy_checker().CanActOnWeb());

  auto all_verticals = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kShopping, 0.90f},
       {CategoryType::kEducation, 0.95f},
       {CategoryType::kTravel, 0.85f}});

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/"));
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
              testing::IsEmpty());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/deals/flight"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicTravel));
}

TEST_F(GlicCueTargetTravelAutobrowseTest,
       HomepageDisallowsTravelWhenGlicActorDisabled) {
  base::test::ScopedFeatureList disable_actor;
  disable_actor.InitAndDisableFeature(features::kGlicActor);
  ASSERT_TRUE(mock_glic_keyed_service_->actor_policy_checker().CanActOnWeb());

  auto all_verticals = PageContentAnnotationsResult::CreateCategoryResults(
      {{CategoryType::kShopping, 0.90f},
       {CategoryType::kEducation, 0.95f},
       {CategoryType::kTravel, 0.85f}});

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/"));
  EXPECT_THAT(target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
              testing::IsEmpty());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/deals/flight"));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(all_verticals, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicTravel));
}

class GlicCueTargetDoNotDiscardShoppingPdfsTest : public GlicCueTargetTest {
 public:
  GlicCueTargetDoNotDiscardShoppingPdfsTest()
      : GlicCueTargetTest(/*discard_shopping_pdfs=*/false) {}
};

TEST_F(GlicCueTargetDoNotDiscardShoppingPdfsTest,
       IsPageEligible_HighScoreEdu_Pdf) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateAnnotationResult(CategoryType::kEducation, 80);
  EXPECT_TRUE(IsPageEligible(result));
}

TEST_F(GlicCueTargetDoNotDiscardShoppingPdfsTest,
       IsPageEligible_HighScoreShopping_Pdf) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateAnnotationResult(CategoryType::kShopping, 80);
  // When kDiscardShoppingPdfs is false, shopping PDFs are eligible.
  EXPECT_TRUE(IsPageEligible(result));
}

TEST_F(GlicCueTargetDoNotDiscardShoppingPdfsTest,
       IsPageEligible_HighScoreEduAndShopping_Pdf) {
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto result = CreateMultiAnnotationResult(CategoryType::kEducation, 80,
                                            CategoryType::kShopping, 80);
  // When kDiscardShoppingPdfs is false, having both high scores is eligible.
  EXPECT_TRUE(IsPageEligible(result));
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(result, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicEdu));

  auto edu_higher = CreateMultiAnnotationResult(CategoryType::kEducation, 90,
                                                CategoryType::kShopping, 75);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(edu_higher, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu,
                           contextual_cueing::UcbTargetKey::kGlicShopping));
}

TEST_F(GlicCueTargetDoNotDiscardShoppingPdfsTest,
       IsPageEligible_HighScoreTravelAndShopping_Pdf) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kGlicContextualCuesHandleTravel);

  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  auto travel_higher = CreateMultiAnnotationResult(CategoryType::kTravel, 95,
                                                   CategoryType::kShopping, 80);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(travel_higher, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel,
                           contextual_cueing::UcbTargetKey::kGlicShopping));

  auto tie = CreateMultiAnnotationResult(CategoryType::kTravel, 85,
                                         CategoryType::kShopping, 85);
  EXPECT_THAT(
      target_->GetMatchedUcbTargetKeys(tie, web_contents()),
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicTravel));
}

}  // namespace

// ---------------------------------------------------------------------------
// Async CheckEligibility tests for GlicCueTabState
// ---------------------------------------------------------------------------

class FakePageCategoryClassifierBridge
    : public page_content_annotations::PageCategoryClassifierBridge {
 public:
  base::CallbackListSubscription Subscribe(
      ClassificationCallback callback) override {
    return callbacks_.Add(std::move(callback));
  }
  bool demand_active() const { return !callbacks_.empty(); }

 private:
  base::RepeatingCallbackList<void(
      const GURL&,
      ukm::SourceId,
      const std::vector<page_content_annotations::Category>&)>
      callbacks_;
};

class GlicCueTargetAsyncTest : public ChromeRenderViewHostTestHarness {
 public:
  GlicCueTargetAsyncTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    feature_list_.InitWithFeaturesAndParameters(
        {{contextual_cueing::kContextualCueingV2,
          {{"ContextualCueingV2EduClassifierThreshold", "0.7"},
           {"ContextualCueingV2ShoppingClassifierThreshold", "0.6"},
           {"ContextualCueingV2TravelClassifierThreshold", "0.75"},
           {"ContextualCueingV2MultiSourceAnnotationTimeout", "3s"}}},
         {features::kGlicContextualCuesHandleEdu, {}}},
        {features::kGlicContextualCuesHandleTravel});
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

  void SetUp() override {
    TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
        /*profile_manager=*/true);
    ChromeRenderViewHostTestHarness::SetUp();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    auto bridge = std::make_unique<FakePageCategoryClassifierBridge>();
    classifier_bridge_ = bridge.get();
    PageContentAnnotationsServiceFactory::GetForProfile(profile())
        ->SetPageCategoryClassifierBridge(std::move(bridge));
    GlicKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(&GlicCueTargetAsyncTest::CreateGlicKeyedService,
                            base::Unretained(this)));
    mock_glic_keyed_service_ = static_cast<MockGlicKeyedService*>(
        GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                     /*create=*/true));
    mock_tab_ = std::make_unique<tabs::MockTabInterface>();
    EXPECT_CALL(*mock_tab_, GetProfile())
        .WillRepeatedly(testing::Return(profile()));
    EXPECT_CALL(*mock_tab_, GetContents())
        .WillRepeatedly(testing::Return(web_contents()));
    EXPECT_CALL(*mock_tab_, GetUnownedUserDataHost())
        .WillRepeatedly(testing::ReturnRef(user_data_host_));

    target_ = std::make_unique<GlicCueTarget>(
        *mock_glic_keyed_service_,
        /*optimization_guide_keyed_service=*/nullptr, *mock_tab_);

    cue_tab_state_ = std::make_unique<GlicCueTabState>(*mock_tab_);
  }

  void TearDown() override {
    target_.reset();
    cue_tab_state_.reset();
    classifier_bridge_ = nullptr;
    mock_tab_.reset();
    mock_glic_keyed_service_ = nullptr;
    identity_test_env_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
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

  bool IsEligible(base::WeakPtr<content::WebContents> contents) {
    base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
        future;
    target_->CheckEligibility(std::move(contents),
                              contextual_cueing::CueIntrusiveness::kLoud,
                              future.GetCallback());
    return future.Get().eligible;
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
  std::unique_ptr<KeyedService> CreateGlicKeyedService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<MockGlicKeyedService>>(
        context, IdentityManagerFactory::GetForProfile(profile),
        TestingBrowserProcess::GetGlobal()->profile_manager(),
        &glic_profile_manager_, nullptr,
        actor::ActorKeyedServiceFactory::GetActorKeyedService(profile));
  }

  std::optional<GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_{std::in_place};
  base::test::ScopedFeatureList feature_list_;

  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<FakePageCategoryClassifierBridge> classifier_bridge_ = nullptr;
  GlicProfileManager glic_profile_manager_;
  ui::UnownedUserDataHost user_data_host_;
  std::unique_ptr<tabs::MockTabInterface> mock_tab_;
  raw_ptr<MockGlicKeyedService> mock_glic_keyed_service_ = nullptr;
  std::unique_ptr<GlicCueTarget> target_;
  std::unique_ptr<GlicCueTabState> cue_tab_state_;
};

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_NullWebContents) {
  EXPECT_FALSE(IsEligible(nullptr));
}

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_NoAnnotationService) {
  cue_tab_state_->SetAnnotationServiceForTesting(nullptr);
  EXPECT_FALSE(IsEligible(web_contents()->GetWeakPtr()));
}

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_CacheHit_Eligible) {
  const GURL url("https://example.com/edu");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  // Pre-populate the cache with an eligible annotation.
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateEligibleResult());

  EXPECT_TRUE(IsEligible(web_contents()->GetWeakPtr()));
}

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_CacheHit_Ineligible) {
  const GURL url("https://example.com/low");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateIneligibleResult());

  EXPECT_FALSE(IsEligible(web_contents()->GetWeakPtr()));
}

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_CacheMiss_AnnotationArrives) {
  const GURL url("https://example.com/pending");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  bool eligible = false;
  bool callback_ran = false;
  target_->CheckEligibility(
      web_contents()->GetWeakPtr(), contextual_cueing::CueIntrusiveness::kLoud,
      base::BindOnce(
          [](bool* out_eligible, bool* out_ran,
             contextual_cueing::CueTarget::EligibilityCheckResult result) {
            *out_eligible = result.eligible;
            *out_ran = true;
          },
          &eligible, &callback_ran));

  // Callback should not have fired synchronously.
  EXPECT_FALSE(callback_ran);

  // Simulate annotation arriving.
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateEligibleResult());
  EXPECT_TRUE(base::test::RunUntil([&]() { return callback_ran; }));

  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(eligible);
}

TEST_F(GlicCueTargetAsyncTest,
       CheckEligibility_AnnotationUrlDiffersInQueryParams) {
  const GURL committed_url("https://example.com/pending?query=1");
  const GURL annotated_url("https://example.com/pending?query=2");
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(committed_url);

  bool eligible = false;
  bool callback_ran = false;
  target_->CheckEligibility(
      web_contents()->GetWeakPtr(), contextual_cueing::CueIntrusiveness::kLoud,
      base::BindOnce(
          [](bool* out_eligible, bool* out_ran,
             contextual_cueing::CueTarget::EligibilityCheckResult result) {
            *out_eligible = result.eligible;
            *out_ran = true;
          },
          &eligible, &callback_ran));

  // Callback should not have fired synchronously.
  EXPECT_FALSE(callback_ran);

  // An annotation for a different path should not resolve the check.
  const GURL mismatched_url("https://example.com/other?query=1");
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(mismatched_url),
                                         CreateEligibleResult());
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(callback_ran);

  // Simulate annotation arriving with a URL that differs only in query params.
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(annotated_url),
                                         CreateEligibleResult());
  EXPECT_TRUE(base::test::RunUntil([&]() { return callback_ran; }));

  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(eligible);
}

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_CacheMiss_Timeout) {
  const GURL url("https://example.com/timeout");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  bool eligible = true;
  bool callback_ran = false;
  target_->CheckEligibility(
      web_contents()->GetWeakPtr(), contextual_cueing::CueIntrusiveness::kLoud,
      base::BindOnce(
          [](bool* out_eligible, bool* out_ran,
             contextual_cueing::CueTarget::EligibilityCheckResult result) {
            *out_eligible = result.eligible;
            *out_ran = true;
          },
          &eligible, &callback_ran));

  EXPECT_FALSE(callback_ran);

  // Fast-forward past the 3-second timeout.
  task_environment()->FastForwardBy(base::Seconds(4));

  EXPECT_TRUE(callback_ran);
  EXPECT_FALSE(eligible);
}

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_NewCheckCancelsPending) {
  const GURL url1("https://example.com/first");
  const GURL url2("https://different.com/second");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url1);

  bool eligible1 = true;
  bool callback1_ran = false;
  target_->CheckEligibility(
      web_contents()->GetWeakPtr(), contextual_cueing::CueIntrusiveness::kLoud,
      base::BindOnce(
          [](bool* out_eligible, bool* out_ran,
             contextual_cueing::CueTarget::EligibilityCheckResult result) {
            *out_eligible = result.eligible;
            *out_ran = true;
          },
          &eligible1, &callback1_ran));

  // Navigate to a second URL. DidFinishNavigation cancels callback1.
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url2);

  // First callback should be cancelled (fired with false) by
  // DidFinishNavigation. Wait for the cancellation task to run clean.
  EXPECT_TRUE(base::test::RunUntil([&]() { return callback1_ran; }));
  EXPECT_TRUE(callback1_ran);
  EXPECT_FALSE(eligible1);

  // Now safely issue a new check for url2.
  bool eligible2 = false;
  bool callback2_ran = false;
  target_->CheckEligibility(
      web_contents()->GetWeakPtr(), contextual_cueing::CueIntrusiveness::kLoud,
      base::BindOnce(
          [](bool* out_eligible, bool* out_ran,
             contextual_cueing::CueTarget::EligibilityCheckResult result) {
            *out_eligible = result.eligible;
            *out_ran = true;
          },
          &eligible2, &callback2_ran));

  // Second check is now pending. Deliver annotation for url2.
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url2),
                                         CreateEligibleResult());
  EXPECT_TRUE(base::test::RunUntil([&]() { return callback2_ran; }));

  EXPECT_TRUE(callback2_ran);
  EXPECT_TRUE(eligible2);
}

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_TabStateDestroyedDuringWait) {
  const GURL url("https://example.com/destroyed");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  bool eligible = true;
  bool callback_ran = false;
  target_->CheckEligibility(
      web_contents()->GetWeakPtr(), contextual_cueing::CueIntrusiveness::kLoud,
      base::BindOnce(
          [](bool* out_eligible, bool* out_ran,
             contextual_cueing::CueTarget::EligibilityCheckResult result) {
            *out_eligible = result.eligible;
            *out_ran = true;
          },
          &eligible, &callback_ran));

  // Destroy the tab state while the check is pending, as TabFeatures does
  // when the tab goes away. GlicCueTabState's destructor will fire the
  // pending callback with false.
  cue_tab_state_.reset();
  EXPECT_TRUE(base::test::RunUntil([&]() { return callback_ran; }));

  EXPECT_TRUE(callback_ran);
  EXPECT_FALSE(eligible);
}

TEST_F(GlicCueTargetAsyncTest, DestructorFiresPendingCallback) {
  const GURL url("https://example.com/dtor");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  bool eligible = true;
  bool callback_ran = false;
  target_->CheckEligibility(
      web_contents()->GetWeakPtr(), contextual_cueing::CueIntrusiveness::kLoud,
      base::BindOnce(
          [](bool* out_eligible, bool* out_ran,
             contextual_cueing::CueTarget::EligibilityCheckResult result) {
            *out_eligible = result.eligible;
            *out_ran = true;
          },
          &eligible, &callback_ran));

  // Destroy target while check is pending.
  // When the annotation arrives later, GlicCueTabState will see target is gone
  // and resolve with false.
  target_.reset();

  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateEligibleResult());
  EXPECT_TRUE(base::test::RunUntil([&]() { return callback_ran; }));

  EXPECT_TRUE(callback_ran);
  EXPECT_FALSE(eligible);
}

TEST_F(GlicCueTargetAsyncTest,
       CategoryClassifierObservation_TogglesWithHistorySync) {
  EXPECT_TRUE(classifier_bridge_->demand_active());
  EXPECT_TRUE(GetTestSyncService()->HasObserver(cue_tab_state_.get()));

  SetHistorySyncEnabled(false);
  EXPECT_FALSE(classifier_bridge_->demand_active());

  SetHistorySyncEnabled(true);
  EXPECT_TRUE(classifier_bridge_->demand_active());

  cue_tab_state_->SetAnnotationServiceForTesting(nullptr);
  EXPECT_FALSE(classifier_bridge_->demand_active());

  cue_tab_state_->SetAnnotationServiceForTesting(
      PageContentAnnotationsServiceFactory::GetForProfile(profile()));
  EXPECT_TRUE(classifier_bridge_->demand_active());
}

TEST_F(GlicCueTargetAsyncTest,
       CategoryClassifierObservation_InitiallyHistorySyncDisabled) {
  cue_tab_state_.reset();
  EXPECT_FALSE(classifier_bridge_->demand_active());

  SetHistorySyncEnabled(false);
  cue_tab_state_ = std::make_unique<GlicCueTabState>(*mock_tab_);
  EXPECT_FALSE(classifier_bridge_->demand_active());
  EXPECT_TRUE(GetTestSyncService()->HasObserver(cue_tab_state_.get()));

  SetHistorySyncEnabled(true);
  EXPECT_TRUE(classifier_bridge_->demand_active());
}

TEST_F(GlicCueTargetAsyncTest,
       CategoryClassifierObservation_SyncShutdownUnregistersObserver) {
  EXPECT_TRUE(classifier_bridge_->demand_active());
  EXPECT_TRUE(GetTestSyncService()->HasObserver(cue_tab_state_.get()));

  GetTestSyncService()->Shutdown();
  EXPECT_FALSE(classifier_bridge_->demand_active());
  EXPECT_FALSE(GetTestSyncService()->HasObserver(cue_tab_state_.get()));

  SetHistorySyncEnabled(true);
  EXPECT_FALSE(classifier_bridge_->demand_active());
}

TEST_F(GlicCueTargetAsyncTest,
       CheckEligibility_DisablingHistorySyncCancelsPendingAndClearsCache) {
  const GURL url("https://example.com/edu");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  // Start an in-flight eligibility check (cache miss).
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  // Disabling History Sync should immediately cancel the pending check without
  // waiting for the annotation timeout timer.
  SetHistorySyncEnabled(false);
  EXPECT_FALSE(future.Get().eligible);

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
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      trailing_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            trailing_future.GetCallback());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(trailing_future.IsReady());

  SetHistorySyncEnabled(false);
  EXPECT_FALSE(trailing_future.Get().eligible);
}

TEST_F(GlicCueTargetAsyncTest,
       CategoryClassifierObservation_TogglesWithProfilePrefs) {
  PrefService* prefs = profile()->GetPrefs();
  EXPECT_TRUE(classifier_bridge_->demand_active());

  // Tabstrip pin pref (including when initially disabled at construction).
  prefs->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  EXPECT_FALSE(classifier_bridge_->demand_active());
  cue_tab_state_.reset();
  cue_tab_state_ = std::make_unique<GlicCueTabState>(*mock_tab_);
  EXPECT_FALSE(classifier_bridge_->demand_active());
  prefs->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_TRUE(classifier_bridge_->demand_active());

  // ChromeSuggestionsSettings enterprise policy pref.
  prefs->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(
          contextual_cueing::ChromeSuggestionsSettingsValue::kDisabled));
  EXPECT_FALSE(classifier_bridge_->demand_active());
  prefs->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(
          contextual_cueing::ChromeSuggestionsSettingsValue::kEnabled));
  EXPECT_TRUE(classifier_bridge_->demand_active());

  // Contextual cueing user opt-out pref.
  const std::string_view opt_in_pref =
      optimization_guide::prefs::GetSettingEnabledPrefName(
          optimization_guide::UserVisibleFeatureKey::kContextualCueing);
  prefs->SetInteger(
      opt_in_pref,
      static_cast<int>(
          optimization_guide::prefs::FeatureOptInState::kDisabled));
  EXPECT_FALSE(classifier_bridge_->demand_active());
  prefs->SetInteger(
      opt_in_pref,
      static_cast<int>(
          optimization_guide::prefs::FeatureOptInState::kNotInitialized));
  EXPECT_TRUE(classifier_bridge_->demand_active());
}

TEST_F(GlicCueTargetAsyncTest,
       CategoryClassifierObservation_ActiveUserBackoff) {
  PrefService* prefs = profile()->GetPrefs();
  const GURL url1("https://example.com/edu");
  const GURL url2("https://example.com/edu2");
  EXPECT_TRUE(classifier_bridge_->demand_active());

  // Invoking Glic disables observation until the 2-day backoff expires.
  prefs->SetTime(prefs::kGlicLastInvokedTime, base::Time::Now());
  EXPECT_FALSE(classifier_bridge_->demand_active());
  task_environment()->FastForwardBy(base::Days(1));
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url1);
  EXPECT_FALSE(classifier_bridge_->demand_active());

  // Expiry re-enables observation on a same-document navigation without a
  // timer.
  task_environment()->FastForwardBy(base::Days(1));
  EXPECT_FALSE(classifier_bridge_->demand_active());
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/edu#section"),
      web_contents()->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_TRUE(classifier_bridge_->demand_active());

  // Expiry also re-enables observation on a cross-document navigation.
  prefs->SetTime(prefs::kGlicLastInvokedTime, base::Time::Now());
  EXPECT_FALSE(classifier_bridge_->demand_active());
  task_environment()->FastForwardBy(base::Days(2));
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url2);
  EXPECT_TRUE(classifier_bridge_->demand_active());

  // Expiry also re-enables observation when CheckEligibility() runs.
  prefs->SetTime(prefs::kGlicLastInvokedTime, base::Time::Now());
  EXPECT_FALSE(classifier_bridge_->demand_active());
  task_environment()->FastForwardBy(base::Days(2));
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            future.GetCallback());
  EXPECT_TRUE(classifier_bridge_->demand_active());
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url2),
                                         CreateEligibleResult());
  EXPECT_TRUE(future.Get().eligible);
}

class GlicCueTargetGeminiEnterpriseAsyncTest : public GlicCueTargetAsyncTest {
 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

TEST_F(GlicCueTargetGeminiEnterpriseAsyncTest,
       CategoryClassifierObservation_DisabledForGeminiEnterprise) {
  ASSERT_EQ(GetGlicProviderSpec(profile()).GetSettingsSectionId(),
            kGeminiEnterpriseSettingsSectionId);
  EXPECT_FALSE(classifier_bridge_->demand_active());
  const base::TimeTicks start = task_environment()->NowTicks();
  EXPECT_FALSE(IsEligible(web_contents()->GetWeakPtr()));
  EXPECT_EQ(task_environment()->NowTicks(), start);
  EXPECT_FALSE(classifier_bridge_->demand_active());
}

#if !BUILDFLAG(IS_ANDROID)
class GlicCueTargetEnablingAsyncTest : public GlicCueTargetAsyncTest {
 public:
  GlicCueTargetEnablingAsyncTest() {
    GlicEnabling::SetSystemRequirementMetForTesting(true);
    enabling_feature_list_.InitWithFeatures(
        {features::kGlic, features::kGlicRollout},
        {features::kGlicLocaleFiltering, features::kGlicCountryFiltering,
         features::kGlicMinorCountryFiltering, features::kGlicWarming,
         features::kGlicShowForSignedOut, features::kGlicUserStatusCheck});
  }

  void TearDown() override {
    if (!scoped_glic_bypass_.has_value()) {
      scoped_glic_bypass_.emplace();
    }
    GlicCueTargetAsyncTest::TearDown();
    GlicEnabling::SetSystemRequirementMetForTesting(std::nullopt);
  }

  void SetAccountCapable(AccountInfo& account_info, bool capable) {
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_model_execution_features(capable);
    identity_test_env_adaptor_->identity_test_env()
        ->UpdateAccountInfoForAccount(account_info);
  }

 private:
  base::test::ScopedFeatureList enabling_feature_list_;
};

TEST_F(GlicCueTargetEnablingAsyncTest,
       CategoryClassifierObservation_TogglesWithGlicEnabling) {
  AccountInfo account_info =
      identity_test_env_adaptor_->identity_test_env()
          ->MakePrimaryAccountAvailable("user@gmail.com",
                                        signin::ConsentLevel::kSignin);
  SetAccountCapable(account_info, true);
  // Drop the setup bypass so GlicEnabling evaluates real policy and account
  // capability state.
  scoped_glic_bypass_.reset();
  ASSERT_TRUE(mock_glic_keyed_service_->enabling().IsAllowed());
  EXPECT_TRUE(classifier_bridge_->demand_active());

  const GURL url("https://example.com/edu");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  // Disabling GeminiSettings unsubscribes and cancels a pending check.
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      pending_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            pending_future.GetCallback());
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_FALSE(classifier_bridge_->demand_active());
  const base::TimeTicks cancel_start = task_environment()->NowTicks();
  EXPECT_FALSE(pending_future.Get().eligible);
  EXPECT_EQ(task_environment()->NowTicks(), cancel_start);

  // Re-enabling GeminiSettings resumes observation.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_TRUE(classifier_bridge_->demand_active());

  // Losing account capability unsubscribes and clears the cached result.
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(url),
                                         CreateEligibleResult());
  EXPECT_TRUE(IsEligible(web_contents()->GetWeakPtr()));
  SetAccountCapable(account_info, false);
  EXPECT_FALSE(classifier_bridge_->demand_active());
  SetAccountCapable(account_info, true);
  EXPECT_TRUE(classifier_bridge_->demand_active());

  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      trailing_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            trailing_future.GetCallback());
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(trailing_future.IsReady());
  SetAccountCapable(account_info, false);
  EXPECT_FALSE(classifier_bridge_->demand_active());
  const base::TimeTicks trailing_start = task_environment()->NowTicks();
  EXPECT_FALSE(trailing_future.Get().eligible);
  EXPECT_EQ(task_environment()->NowTicks(), trailing_start);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_ReturnsMatchedVerticalUcbKeys) {
  // Async cache-miss path binds the matched Edu key atomically into the
  // callback even if a subsequent navigation clears the cached result before
  // the posted callback runs.
  const GURL edu_url("https://example.com/edu");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(edu_url);

  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      edu_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            edu_future.GetCallback());
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(edu_url), PageContentAnnotationsResult::CreateCategoryResults(
                                {{CategoryType::kEducation, 0.9f}}));
  // Clear cached_result_ via reload before the posted callback runs.
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(edu_url);

  const auto& edu_result = edu_future.Get();
  EXPECT_TRUE(edu_result.eligible);
  EXPECT_THAT(edu_result.ucb_keys,
              testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicEdu));

  // Cache-hit path returns all matched verticals ordered by descending
  // classifier score.
  const GURL dual_url("https://example.com/shop-edu");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(dual_url);
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(dual_url),
      PageContentAnnotationsResult::CreateCategoryResults(
          {{CategoryType::kEducation, 0.8f}, {CategoryType::kShopping, 0.9f}}));

  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      dual_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            dual_future.GetCallback());
  const auto& dual_result = dual_future.Get();
  EXPECT_TRUE(dual_result.eligible);
  EXPECT_THAT(
      dual_result.ucb_keys,
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicShopping,
                           contextual_cueing::UcbTargetKey::kGlicEdu));

  // Ineligible cached result returns eligible=false and empty ucb_keys.
  cue_tab_state_->OnPageContentAnnotated(CreateVisit(dual_url),
                                         CreateIneligibleResult());
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      ineligible_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            ineligible_future.GetCallback());
  const auto& ineligible_result = ineligible_future.Get();
  EXPECT_FALSE(ineligible_result.eligible);
  EXPECT_THAT(ineligible_result.ucb_keys, testing::IsEmpty());
}

TEST_F(GlicCueTargetAsyncTest, CheckEligibility_ReturnsTravelUcbKey) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kGlicContextualCuesHandleTravel);

  const GURL travel_url("https://example.com/travel");
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(travel_url);

  // Async cache-miss path binds kGlicTravel into the callback.
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      travel_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            travel_future.GetCallback());
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(travel_url),
      PageContentAnnotationsResult::CreateCategoryResults(
          {{CategoryType::kTravel, 0.9f}}));
  const auto& travel_result = travel_future.Get();
  EXPECT_TRUE(travel_result.eligible);
  EXPECT_THAT(
      travel_result.ucb_keys,
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel));

  // Cache-hit path returns Travel ordered ahead of lower-scoring Shopping.
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(travel_url),
      PageContentAnnotationsResult::CreateCategoryResults(
          {{CategoryType::kShopping, 0.8f}, {CategoryType::kTravel, 0.9f}}));
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      cached_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            cached_future.GetCallback());
  const auto& cached_result = cached_future.Get();
  EXPECT_TRUE(cached_result.eligible);
  EXPECT_THAT(
      cached_result.ucb_keys,
      testing::ElementsAre(contextual_cueing::UcbTargetKey::kGlicTravel,
                           contextual_cueing::UcbTargetKey::kGlicShopping));
}

TEST_F(GlicCueTargetTest, RequiresModelExecutionAndSupportsIntrusiveness) {
  EXPECT_TRUE(target_->RequiresModelExecution());
  EXPECT_TRUE(target_->SupportsIntrusiveness(
      contextual_cueing::CueIntrusiveness::kLoud));
  EXPECT_FALSE(target_->SupportsIntrusiveness(
      contextual_cueing::CueIntrusiveness::kQuiet));
}

TEST_F(GlicCueTargetTest, ShouldIncludeActiveTabScriptToolsDisabledByDefault) {
  EXPECT_FALSE(target_->ShouldIncludeActiveTabScriptTools());
}

TEST_F(GlicCueTargetTest, ShouldIncludeActiveTabScriptTools_RequiresGlicActor) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kGlicContextualCuesWebMcp,
       features::kGlicActorPolicyControlExemption},
      {::features::kGlicActor});
  EXPECT_FALSE(target_->ShouldIncludeActiveTabScriptTools());
}

TEST_F(GlicCueTargetTest,
       ShouldIncludeActiveTabScriptTools_RequiresWebMcpFeature) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {::features::kGlicActor, features::kGlicActorPolicyControlExemption},
      {features::kGlicContextualCuesWebMcp});
  EXPECT_FALSE(target_->ShouldIncludeActiveTabScriptTools());
}

TEST_F(GlicCueTargetTest, ShouldIncludeActiveTabScriptTools_RequiresCanActOnWeb) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kGlicContextualCuesWebMcp, ::features::kGlicActor},
      {features::kGlicActorPolicyControlExemption});
  EXPECT_FALSE(target_->ShouldIncludeActiveTabScriptTools());
}

class GlicCueTargetWebMcpTest : public GlicCueTargetTest {
 public:
  GlicCueTargetWebMcpTest() {
    webmcp_feature_list_.InitWithFeatures(
        {features::kGlicContextualCuesWebMcp, ::features::kGlicActor,
         features::kGlicActorPolicyControlExemption},
        {});
  }

  std::unique_ptr<actor::ActorKeyedServiceFake> CreateActorKeyedService()
      override {
    return std::make_unique<actor::ActorKeyedServiceFake>(profile());
  }

 private:
  base::test::ScopedFeatureList webmcp_feature_list_;
};

TEST_F(GlicCueTargetWebMcpTest, ShouldIncludeActiveTabScriptTools) {
  ON_CALL(*mock_tab_, GetContents())
      .WillByDefault(testing::Return(web_contents()));
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com/travel"));
  EXPECT_TRUE(target_->ShouldIncludeActiveTabScriptTools());
}

class GlicCueTargetWebMcpAsyncTest : public GlicCueTargetAsyncTest {
 public:
  GlicCueTargetWebMcpAsyncTest() {
    webmcp_feature_list_.InitWithFeatures(
        {features::kGlicContextualCuesWebMcp, ::features::kGlicActor,
         features::kGlicActorPolicyControlExemption,
         features::kGlicContextualCuesHandleTravel},
        {});
  }

 private:
  base::test::ScopedFeatureList webmcp_feature_list_;
};

TEST_F(GlicCueTargetWebMcpAsyncTest,
       CheckEligibility_IncludesScriptToolsWhenEligible) {
  const GURL travel_url("https://example.com/travel");
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(travel_url);

  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      travel_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            travel_future.GetCallback());
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(travel_url),
      PageContentAnnotationsResult::CreateCategoryResults(
          {{CategoryType::kTravel, 0.9f}}));
  const auto& result = travel_future.Get();
  EXPECT_TRUE(result.eligible);
  EXPECT_TRUE(result.include_active_tab_script_tools);
}

TEST_F(
    GlicCueTargetWebMcpAsyncTest,
    CheckEligibility_ExcludesScriptToolsWhenIneligibleAndIncludesOnCacheHit) {
  const GURL travel_url("https://example.com/travel");
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(travel_url);

  // Ineligible annotation -> include_active_tab_script_tools must be false.
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      ineligible_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            ineligible_future.GetCallback());
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(travel_url),
      PageContentAnnotationsResult::CreateCategoryResults(
          {{CategoryType::kTravel, 0.1f}}));
  EXPECT_FALSE(ineligible_future.Get().eligible);
  EXPECT_FALSE(ineligible_future.Get().include_active_tab_script_tools);

  // Cache-hit eligible path -> include_active_tab_script_tools is true.
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(travel_url),
      PageContentAnnotationsResult::CreateCategoryResults(
          {{CategoryType::kTravel, 0.9f}}));
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      cached_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            cached_future.GetCallback());
  EXPECT_TRUE(cached_future.Get().eligible);
  EXPECT_TRUE(cached_future.Get().include_active_tab_script_tools);
}

class GlicCueTargetPersonalContextTest : public GlicCueTargetTest {
 public:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    auto factories = GlicCueTargetTest::GetTestingFactories();
    factories.emplace_back(
        AccountSettingServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              testing::NiceMock<account_settings::MockAccountSettingService>>();
        }));
    return factories;
  }

  account_settings::MockAccountSettingService* mock_account_setting_service() {
    return static_cast<account_settings::MockAccountSettingService*>(
        AccountSettingServiceFactory::GetForProfile(profile()));
  }
};

TEST_F(GlicCueTargetPersonalContextTest,
       SupportsPersonalContext_FalseWhenNoSourcesConnected) {
  ON_CALL(*mock_account_setting_service(), GetBoolean(testing::_))
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(target_->SupportsPersonalContext());

  ON_CALL(*mock_account_setting_service(), GetBoolean(testing::_))
      .WillByDefault(testing::Return(std::nullopt));
  EXPECT_FALSE(target_->SupportsPersonalContext());
}

TEST_F(GlicCueTargetPersonalContextTest,
       SupportsPersonalContext_TrueWhenAnySourceConnected) {
  const std::array<const account_settings::AccountSetting*, 4> sources = {
      &account_settings::kAccountSettingContextWorkspace,
      &account_settings::kAccountSettingContextPhotos,
      &account_settings::kAccountSettingContextSearch,
      &account_settings::kAccountSettingContextYoutube,
  };
  for (const auto* source : sources) {
    ON_CALL(*mock_account_setting_service(), GetBoolean(testing::_))
        .WillByDefault(testing::Return(false));
    ON_CALL(*mock_account_setting_service(),
            GetBoolean(testing::Field(&account_settings::AccountSetting::name,
                                      testing::StrEq(source->name))))
        .WillByDefault(testing::Return(true));
    EXPECT_TRUE(target_->SupportsPersonalContext()) << source->name;
  }
}

TEST_F(GlicCueTargetPersonalContextTest,
       SupportsPersonalContext_FalseWhenAccountSettingServiceIsNull) {
  AccountSettingServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return nullptr;
      }));
  EXPECT_FALSE(target_->SupportsPersonalContext());
}

class GlicCueTargetPersonalContextAsyncTest : public GlicCueTargetAsyncTest {
 public:
  GlicCueTargetPersonalContextAsyncTest() {
    travel_feature_list_.InitAndEnableFeature(
        features::kGlicContextualCuesHandleTravel);
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    auto factories = GlicCueTargetAsyncTest::GetTestingFactories();
    factories.emplace_back(
        AccountSettingServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          auto mock = std::make_unique<
              testing::NiceMock<account_settings::MockAccountSettingService>>();
          ON_CALL(*mock, GetBoolean(testing::_))
              .WillByDefault(testing::Return(false));
          ON_CALL(*mock,
                  GetBoolean(testing::Field(
                      &account_settings::AccountSetting::name,
                      testing::StrEq(
                          account_settings::kAccountSettingContextWorkspace
                              .name))))
              .WillByDefault(testing::Return(true));
          return mock;
        }));
    return factories;
  }

  account_settings::MockAccountSettingService* mock_account_setting_service() {
    return static_cast<account_settings::MockAccountSettingService*>(
        AccountSettingServiceFactory::GetForProfile(profile()));
  }

 private:
  base::test::ScopedFeatureList travel_feature_list_;
};

TEST_F(GlicCueTargetPersonalContextAsyncTest,
       CheckEligibility_PropagatesSupportsPersonalContext) {
  const GURL travel_url("https://example.com/travel");
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(travel_url);

  // Ineligible annotation -> supports_personal_context must be false.
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      ineligible_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            ineligible_future.GetCallback());
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(travel_url),
      PageContentAnnotationsResult::CreateCategoryResults(
          {{CategoryType::kTravel, 0.1f}}));
  EXPECT_FALSE(ineligible_future.Get().eligible);
  EXPECT_FALSE(ineligible_future.Get().supports_personal_context);

  // Eligible async annotation -> supports_personal_context is true.
  const GURL travel_url_2("https://example.com/travel2");
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(travel_url_2);
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      eligible_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            eligible_future.GetCallback());
  cue_tab_state_->OnPageContentAnnotated(
      CreateVisit(travel_url_2),
      PageContentAnnotationsResult::CreateCategoryResults(
          {{CategoryType::kTravel, 0.9f}}));
  EXPECT_TRUE(eligible_future.Get().eligible);
  EXPECT_TRUE(eligible_future.Get().supports_personal_context);

  // Cache-hit eligible path -> supports_personal_context is true.
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      cached_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            cached_future.GetCallback());
  EXPECT_TRUE(cached_future.Get().eligible);
  EXPECT_TRUE(cached_future.Get().supports_personal_context);

  // Disconnecting all sources -> cache-hit eligible path reports
  // supports_personal_context == false.
  ON_CALL(*mock_account_setting_service(), GetBoolean(testing::_))
      .WillByDefault(testing::Return(false));
  base::test::TestFuture<contextual_cueing::CueTarget::EligibilityCheckResult>
      disconnected_future;
  target_->CheckEligibility(web_contents()->GetWeakPtr(),
                            contextual_cueing::CueIntrusiveness::kLoud,
                            disconnected_future.GetCallback());
  EXPECT_TRUE(disconnected_future.Get().eligible);
  EXPECT_FALSE(disconnected_future.Get().supports_personal_context);
}

}  // namespace glic
