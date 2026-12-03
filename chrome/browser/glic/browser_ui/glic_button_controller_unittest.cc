// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/glic_button_controller.h"

#include <memory>
#include <utility>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_delegate.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/mock_glic_instance_coordinator.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/test/glic_user_session_test_helper.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace glic {
namespace {

class TestingGlicInstanceCoordinator
    : public glic::MockGlicInstanceCoordinator {
 public:
  base::CallbackListSubscription AddGlobalShowHideCallback(
      base::RepeatingClosure callback) override {
    return global_show_hide_subscriptions_.Add(std::move(callback));
  }

  void NotifyShowHide() { global_show_hide_subscriptions_.Notify(); }


 private:
  base::RepeatingClosureList global_show_hide_subscriptions_;
};


// We subclass here since we mock functions that need to return references
// to concrete instances that not all unit tests may want to provide.
class MockGlicKeyedServiceForButtonController : public MockGlicKeyedService {
 public:
  MockGlicKeyedServiceForButtonController(
      content::BrowserContext* browser_context,
      signin::IdentityManager* identity_manager,
      ProfileManager* profile_manager,
      GlicProfileManager* glic_profile_manager,
      glic::ContextualCueingService* contextual_cueing_service,
      actor::ActorKeyedService* actor_keyed_service)
      : MockGlicKeyedService(browser_context,
                             identity_manager,
                             profile_manager,
                             glic_profile_manager,
                             contextual_cueing_service,
                             actor_keyed_service),
        window_controller_(std::make_unique<TestingGlicInstanceCoordinator>()) {
  }
  MOCK_METHOD(void, TryPreload, (GlicWarmingTrigger), (override));

  bool IsPanelShowingForBrowser(
      const BrowserWindowInterface& bwi) const override {
    return browser_with_open_panel_ == &bwi;
  }

  GlicInstanceCoordinator& instance_coordinator() const override {
    return *window_controller_;
  }


  // For these tests, pretend only one browser can show the panel at a time.
  void SimulatePanelShownForBrowser(BrowserWindowInterface* bwi) {
    browser_with_open_panel_ = bwi;
    window_controller_->NotifyShowHide();
  }

 private:
  raw_ptr<BrowserWindowInterface> browser_with_open_panel_ = nullptr;
  std::unique_ptr<TestingGlicInstanceCoordinator> window_controller_;
};

class MockGlicButtonControllerDelegate : public glic::GlicSplitButtonDelegate {
 public:
  void SetGlicShowState(bool show) override { show_state_ = show; }
  void SetGlicPanelIsOpen(bool panel_open) override {
    panel_open_ = panel_open;
  }

  bool show_state() const { return show_state_; }
  bool panel_open() const { return panel_open_; }

 private:
  bool show_state_ = false;
  bool panel_open_ = false;
};

}  // namespace

class GlicButtonControllerTest : public testing::Test {
 public:
  void SetUp() override {
#if BUILDFLAG(IS_ANDROID)
    if (!glic::GlicEnabling::IsOsVersionSupported()) {
      GTEST_SKIP() << "OS version not supported by Glic";
    }
#endif
    GlicEnabling::SetSystemRequirementMetForTesting(true);

    // Enable kGlic by default for testing. kGlicShowForSignedOut is explicitly
    // disabled because it is enabled by default on Android, and it makes a
    // signed-out profile still count as "enabled" (the panel is shown to
    // offer a sign-in promo), which these tests do not expect.
    scoped_feature_list_.InitWithFeatures(
        {
            features::kGlic,
            features::kGlicRollout,
        },
        {
            features::kGlicShowForSignedOut,
        });

    raw_ptr<TestingProfileManager> testing_profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);

#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PreProfileSetUp(
        testing_profile_manager->profile_manager());
#endif  // BUILDFLAG(IS_CHROMEOS)

    profile_ = testing_profile_manager->CreateTestingProfile(
        "profile", IdentityTestEnvironmentProfileAdaptor::
                       GetIdentityTestEnvironmentFactories());

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_);

    actor_keyed_service_ =
        std::make_unique<actor::ActorKeyedServiceFake>(profile_);

    mock_glic_service_ =
        std::make_unique<MockGlicKeyedServiceForButtonController>(
            profile_,
            identity_test_env_adaptor_->identity_test_env()->identity_manager(),
            testing_profile_manager->profile_manager(), &glic_profile_manager_,
            /*contextual_cueing_service=*/nullptr, actor_keyed_service_.get());

    mock_browser_window_interface_ =
        std::make_unique<MockBrowserWindowInterface>();
    ON_CALL(*mock_browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile_));

    histograms_ = std::make_unique<base::HistogramTester>();

    glic_split_button_controller_ = std::make_unique<GlicSplitButtonController>(
        mock_browser_window_interface_.get(), mock_glic_service_.get());
    glic_split_button_controller_->SetHorizontalTabsDelegate(
        &mock_tab_strip_glic_controller_delegate_);
    glic_split_button_controller_->SetVerticalTabsDelegate(
        &mock_toolbar_glic_controller_delegate_);

    glic_test_env_.SetupProfile(profile());

    PrefService* prefs = profile()->GetPrefs();
    prefs->SetInteger(
        optimization_guide::prefs::kGeminiSettings,
        std::to_underlying(
            optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
    prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    glic_split_button_controller_.reset();
    mock_browser_window_interface_.reset();

    mock_glic_service_.reset();
    actor_keyed_service_.reset();
    identity_test_env_adaptor_.reset();
    profile_ = nullptr;

    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();

#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PostProfileTearDown();
#endif  // BUILDFLAG(IS_CHROMEOS)
    GlicEnabling::SetSystemRequirementMetForTesting(std::nullopt);
    scoped_feature_list_.Reset();
  }

  GlicButtonController* controller() {
    return GlicButtonController::From(browser_window_interface());
  }

  MockGlicButtonControllerDelegate* tab_strip_controller_delegate() {
    return &mock_tab_strip_glic_controller_delegate_;
  }

  MockGlicButtonControllerDelegate* toolbar_controller_delegate() {
    return &mock_toolbar_glic_controller_delegate_;
  }

  base::HistogramTester& histograms() { return *histograms_; }

  Profile* profile() { return profile_; }
  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }
  MockGlicKeyedServiceForButtonController* glic_keyed_service() {
    return mock_glic_service_.get();
  }
  BrowserWindowInterface* browser_window_interface() {
    return mock_browser_window_interface_.get();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;

  GlicUnitTestEnvironment glic_test_env_;
  content::BrowserTaskEnvironment task_environment;

#if BUILDFLAG(IS_CHROMEOS)
  // glic can run only in User session, so it needs to set up user session
  // manually on ChromeOS.
  ash::GlicUserSessionTestHelper glic_user_session_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  raw_ptr<Profile> profile_ = nullptr;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;

  GlicProfileManager glic_profile_manager_;
  MockGlicButtonControllerDelegate mock_tab_strip_glic_controller_delegate_;
  MockGlicButtonControllerDelegate mock_toolbar_glic_controller_delegate_;
  std::unique_ptr<base::HistogramTester> histograms_;
  std::unique_ptr<actor::ActorKeyedServiceFake> actor_keyed_service_;
  std::unique_ptr<MockGlicKeyedServiceForButtonController> mock_glic_service_;
  std::unique_ptr<GlicSplitButtonController> glic_split_button_controller_;
  std::unique_ptr<MockBrowserWindowInterface> mock_browser_window_interface_;
};

// Test that settings changes are reflected in the show state of the controller
// delegate.
TEST_F(GlicButtonControllerTest, GlicSettings) {
  PrefService* prefs = profile()->GetPrefs();

  EXPECT_TRUE(tab_strip_controller_delegate()->show_state());
  EXPECT_TRUE(toolbar_controller_delegate()->show_state());

  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_FALSE(tab_strip_controller_delegate()->show_state());
  EXPECT_FALSE(toolbar_controller_delegate()->show_state());

  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_TRUE(tab_strip_controller_delegate()->show_state());
  EXPECT_TRUE(toolbar_controller_delegate()->show_state());

  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, false);
  EXPECT_FALSE(tab_strip_controller_delegate()->show_state());
  EXPECT_FALSE(toolbar_controller_delegate()->show_state());

  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);
  EXPECT_TRUE(tab_strip_controller_delegate()->show_state());
  EXPECT_TRUE(toolbar_controller_delegate()->show_state());

  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, false);
  EXPECT_FALSE(tab_strip_controller_delegate()->show_state());
  EXPECT_FALSE(toolbar_controller_delegate()->show_state());
}

TEST_F(GlicButtonControllerTest, PanelStateChangedSameBrowser) {
  EXPECT_TRUE(tab_strip_controller_delegate()->show_state());
  EXPECT_TRUE(toolbar_controller_delegate()->show_state());
  EXPECT_FALSE(tab_strip_controller_delegate()->panel_open());
  EXPECT_FALSE(toolbar_controller_delegate()->panel_open());

  glic_keyed_service()->SimulatePanelShownForBrowser(
      browser_window_interface());
  EXPECT_TRUE(tab_strip_controller_delegate()->panel_open());
  EXPECT_TRUE(toolbar_controller_delegate()->panel_open());

  glic_keyed_service()->SimulatePanelShownForBrowser(nullptr);
  EXPECT_FALSE(tab_strip_controller_delegate()->panel_open());
  EXPECT_FALSE(toolbar_controller_delegate()->panel_open());
}

TEST_F(GlicButtonControllerTest, RecordStartupMetrics) {
  // Initial state: IsEnabled() is false because of lack sign in.
  histograms().ExpectUniqueSample("Glic.ProfileEnablement.IsEnabled.Startup",
                                  false, 1);

  // Updating the 'PinnedToTabstrip' pref triggers another call to
  // MaybeRecordStartupMetrics.
  profile()->GetPrefs()->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, false);
  EXPECT_FALSE(tab_strip_controller_delegate()->show_state());

  // Startup metrics should not have been logged again.
  histograms().ExpectUniqueSample("Glic.ProfileEnablement.IsEnabled.Startup",
                                  false, 1);
}

TEST_F(GlicButtonControllerTest, FromBrowserWindowInterface) {
  EXPECT_EQ(GlicButtonController::From(browser_window_interface()),
            controller());
  EXPECT_EQ(GlicButtonController::From(nullptr), nullptr);
}

TEST_F(GlicButtonControllerTest, AnchoredProfileLosingConsentHidesButton) {
  base::test::ScopedFeatureList anchored_feature;
  anchored_feature.InitAndEnableFeature(
      features::kGlicAnchorEntryPointForOnboardedUsers);

  // Make the primary account incapable, but mark FRE completed so the button
  // remains anchored (ShouldShowGlicButton() == true).
  AccountInfo account_info =
      identity_test_env()
          ->identity_manager()
          ->FindExtendedAccountInfoByAccountId(
              identity_test_env()->identity_manager()->GetPrimaryAccountId(
                  signin::ConsentLevel::kSignin));
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(false);
  mutator.set_can_use_gemini_in_chrome(false);
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  PrefService* prefs = profile()->GetPrefs();
  prefs->SetInteger(glic::prefs::kGlicCompletedFre,
                    static_cast<int>(glic::prefs::FreStatus::kCompleted));
  ASSERT_FALSE(GlicEnabling::IsEnabledForProfile(profile()));
  ASSERT_TRUE(GlicEnabling::ShouldShowGlicButton(profile()));
  EXPECT_TRUE(tab_strip_controller_delegate()->show_state());
  EXPECT_TRUE(toolbar_controller_delegate()->show_state());

  // Losing FRE consent removes the anchor override, so the button must hide.
  prefs->SetInteger(glic::prefs::kGlicCompletedFre,
                    static_cast<int>(glic::prefs::FreStatus::kNotStarted));
  ASSERT_FALSE(GlicEnabling::ShouldShowGlicButton(profile()));
  EXPECT_FALSE(tab_strip_controller_delegate()->show_state());
  EXPECT_FALSE(toolbar_controller_delegate()->show_state());
}

}  // namespace glic
