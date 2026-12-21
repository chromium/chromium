// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_search_feature_flag_utils.h"

#include <memory>
#include <optional>
#include <tuple>

#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_aim_eligibility_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/lens/lens_overlay_edu_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/lens/lens_features.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_test.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

// A test AimEligibilityService that returns a fixed eligibility value.
class TestingAimEligibilityService : public ChromeAimEligibilityService {
 public:
  explicit TestingAimEligibilityService(
      bool is_locally_eligible,
      bool is_server_eligible,
      bool server_eligibility_enabled,
      bool is_csb_eligible,
      PrefService& pref_service,
      TemplateURLService* template_url_service)
      : ChromeAimEligibilityService(pref_service,
                                    template_url_service,
                                    /*url_loader_factory=*/nullptr,
                                    /*identity_manager=*/nullptr,
                                    /*configuration=*/{}),
        is_locally_eligible_(is_locally_eligible),
        is_server_eligible_(is_server_eligible),
        server_eligibility_enabled_(server_eligibility_enabled),
        is_csb_eligible_(is_csb_eligible) {}

  variations::VariationsService* GetVariationsService() const override {
    return nullptr;
  }

  ~TestingAimEligibilityService() override = default;

  void SetEligibility(bool is_locally_eligible,
                      bool is_server_eligible,
                      bool server_eligibility_enabled,
                      bool is_csb_eligible) {
    is_locally_eligible_ = is_locally_eligible;
    is_server_eligible_ = is_server_eligible;
    server_eligibility_enabled_ = server_eligibility_enabled;
    is_csb_eligible_ = is_csb_eligible;
  }

  bool IsAimLocallyEligible() const override { return is_locally_eligible_; }
  bool IsServerEligibilityEnabled() const override {
    return server_eligibility_enabled_;
  }
  bool IsAimEligible() const override {
    if (!IsAimLocallyEligible()) {
      return false;
    }
    if (IsServerEligibilityEnabled()) {
      return is_server_eligible_;
    }
    return true;
  }
  bool IsCsbEligible() const override { return is_csb_eligible_; }

 private:
  bool is_locally_eligible_;
  bool is_server_eligible_;
  bool server_eligibility_enabled_;
  bool is_csb_eligible_;
};

class LensSearchFeatureFlagsUtilsBrowserTestBase : public InProcessBrowserTest {
 public:
  LensSearchFeatureFlagsUtilsBrowserTestBase() = default;
  ~LensSearchFeatureFlagsUtilsBrowserTestBase() override = default;

  // These tests are testing the default state of a feature, so disable the
  // field trial configs to ensure the default state is not changed.
  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch("disable-field-trial-config");
  }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &LensSearchFeatureFlagsUtilsBrowserTestBase::
                    OnWillCreateBrowserContextServices));
  }

 protected:
  static void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) {
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          return std::make_unique<TestingAimEligibilityService>(
              /*is_locally_eligible=*/false, /*is_server_eligible=*/false,
              /*server_eligibility_enabled=*/false, /*is_csb_eligible=*/false,
              *profile->GetPrefs(),
              TemplateURLServiceFactory::GetForProfile(profile));
        }));
  }

  void SetUpAimEligibilityService(bool is_locally_eligible,
                                  bool is_server_eligible,
                                  bool server_eligibility_enabled,
                                  bool is_csb_eligible = false) {
    auto* service = static_cast<TestingAimEligibilityService*>(
        AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()));
    ASSERT_TRUE(service);
    service->SetEligibility(is_locally_eligible, is_server_eligible,
                            server_eligibility_enabled, is_csb_eligible);
  }

 private:
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(LensSearchFeatureFlagsUtilsBrowserTestBase,
                       TestIsAimAndCsbEligible_IsTrue) {
  SetUpAimEligibilityService(/*is_locally_eligible=*/true,
                             /*is_server_eligible=*/true,
                             /*server_eligibility_enabled=*/true,
                             /*is_csb_eligible=*/true);
  EXPECT_TRUE(lens::IsAimAndCsbEligible(browser()->GetProfile()));

  // Returns true when server eligibility checking is disabled as long as the
  // local eligibility check passes.
  SetUpAimEligibilityService(/*is_locally_eligible=*/true,
                             /*is_server_eligible=*/false,
                             /*server_eligibility_enabled=*/false,
                             /*is_csb_eligible=*/true);
  EXPECT_TRUE(lens::IsAimAndCsbEligible(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(LensSearchFeatureFlagsUtilsBrowserTestBase,
                       TestIsAimAndCsbEligible_Ineligible_IsFalse) {
  // Returns false if CSB is ineligible, even if AIM is eligible.
  SetUpAimEligibilityService(/*is_locally_eligible=*/true,
                             /*is_server_eligible=*/true,
                             /*server_eligibility_enabled=*/true,
                             /*is_csb_eligible=*/false);
  EXPECT_FALSE(lens::IsAimAndCsbEligible(browser()->GetProfile()));

  // Returns false if locally ineligible.
  SetUpAimEligibilityService(/*is_locally_eligible=*/false,
                             /*is_server_eligible=*/true,
                             /*server_eligibility_enabled=*/false,
                             /*is_csb_eligible=*/true);
  EXPECT_FALSE(lens::IsAimAndCsbEligible(browser()->GetProfile()));
}

// Test action chip functionality with frequency capping enabled.
class LensSearchFeatureFlagsUtilsFrequencyCapEnabledTest
    : public LensSearchFeatureFlagsUtilsBrowserTestBase {
 public:
  LensSearchFeatureFlagsUtilsFrequencyCapEnabledTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        lens::features::kLensOverlayEduActionChip,
        {{"lens-action-chip-show-interval", "6h"},
         {"lens-action-chip-show-debounce-interval", "1s"}});
  }
  ~LensSearchFeatureFlagsUtilsFrequencyCapEnabledTest() override = default;

 protected:
  base::test::ScopedFeatureList feature_list_;

  static base::Time GetMockTime() { return fake_time_; }
  static void SetMockTime(base::Time time) { fake_time_ = time; }

 private:
  std::unique_ptr<base::subtle::ScopedTimeClockOverrides> time_override_;
  inline static base::Time fake_time_;
};

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsFrequencyCapEnabledTest,
    ShouldShowLensOverlayEduActionChip_ReturnsFalseAboveMaxShownCount) {
  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
  lens::RecordLensOverlayEduActionChipShown(browser()->GetProfile());

  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
  lens::RecordLensOverlayEduActionChipShown(browser()->GetProfile());

  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
  lens::RecordLensOverlayEduActionChipShown(browser()->GetProfile());

  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
  lens::RecordLensOverlayEduActionChipShown(browser()->GetProfile());

  // Expect false after max shown count exceeded.
  EXPECT_FALSE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsFrequencyCapEnabledTest,
    ShouldShowLensOverlayEduActionChip_ReturnsTrueBelowDebounceInterval) {
  SetMockTime(base::Time::Now());
  base::subtle::ScopedTimeClockOverrides time_override(
      &GetMockTime, /*time_ticks_override=*/nullptr,
      /*thread_ticks_override=*/nullptr);

  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
  lens::RecordLensOverlayEduActionChipShown(browser()->GetProfile());

  // Wait less than the 1 second debounce interval.
  SetMockTime(GetMockTime() + base::Milliseconds(500));

  // Expect true since the debounce interval has not passed.
  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsFrequencyCapEnabledTest,
    ShouldShowLensOverlayEduActionChip_ReturnsFalseAboveDebounceInterval) {
  SetMockTime(base::Time::Now());
  base::subtle::ScopedTimeClockOverrides time_override(
      &GetMockTime, /*time_ticks_override=*/nullptr,
      /*thread_ticks_override=*/nullptr);

  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
  lens::RecordLensOverlayEduActionChipShown(browser()->GetProfile());

  // Wait more than the 1 second debounce interval.
  SetMockTime(GetMockTime() + base::Milliseconds(1500));

  // Expect false since the debounce interval has passed.
  EXPECT_FALSE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsFrequencyCapEnabledTest,
    ShouldShowLensOverlayEduActionChip_ReturnsFalseBelowInterval) {
  SetMockTime(base::Time::Now());
  base::subtle::ScopedTimeClockOverrides time_override(
      &GetMockTime, /*time_ticks_override=*/nullptr,
      /*thread_ticks_override=*/nullptr);

  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
  lens::RecordLensOverlayEduActionChipShown(browser()->GetProfile());

  // Wait less than the 6 hour interval.
  SetMockTime(GetMockTime() + base::Minutes(359));

  // Expect false since the interval has not passed.
  EXPECT_FALSE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsFrequencyCapEnabledTest,
    ShouldShowLensOverlayEduActionChip_ReturnsTrueAboveInterval) {
  SetMockTime(base::Time::Now());
  base::subtle::ScopedTimeClockOverrides time_override(
      &GetMockTime, /*time_ticks_override=*/nullptr,
      /*thread_ticks_override=*/nullptr);

  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
  lens::RecordLensOverlayEduActionChipShown(browser()->GetProfile());

  // Wait more than the 6 hour interval.
  SetMockTime(GetMockTime() + base::Minutes(361));

  // Expect true since the interval has passed.
  EXPECT_TRUE(
      lens::ShouldShowLensOverlayEduActionChip(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsBrowserTestBase,
    TestIsLensOverlayContextualSearchboxEnabled_AimIneligible) {
  // If AIM is ineligible, it should return false regardless of CSB.
  SetUpAimEligibilityService(/*is_locally_eligible=*/false,
                             /*is_server_eligible=*/false,
                             /*server_eligibility_enabled=*/false,
                             /*is_csb_eligible=*/true);
  EXPECT_FALSE(
      lens::IsLensOverlayContextualSearchboxEnabled(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsBrowserTestBase,
    TestIsLensOverlayContextualSearchboxEnabled_CsbEligible) {
  // If AIM is eligible and CSB is eligible, it should return true.
  SetUpAimEligibilityService(/*is_locally_eligible=*/true,
                             /*is_server_eligible=*/true,
                             /*server_eligibility_enabled=*/true,
                             /*is_csb_eligible=*/true);
  EXPECT_TRUE(
      lens::IsLensOverlayContextualSearchboxEnabled(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsBrowserTestBase,
    TestIsLensOverlayContextualSearchboxEnabled_CsbIneligible) {
  // If AIM is eligible but CSB is ineligible, it should return false.
  SetUpAimEligibilityService(/*is_locally_eligible=*/true,
                             /*is_server_eligible=*/true,
                             /*server_eligibility_enabled=*/true,
                             /*is_csb_eligible=*/false);
  EXPECT_FALSE(
      lens::IsLensOverlayContextualSearchboxEnabled(browser()->GetProfile()));
}

// Test fixture with kLensOverlayContextualSearchbox feature enabled.
class LensSearchFeatureFlagsUtilsContextualSearchboxEnabledTest
    : public LensSearchFeatureFlagsUtilsBrowserTestBase {
 public:
  LensSearchFeatureFlagsUtilsContextualSearchboxEnabledTest() {
    feature_list_.InitAndEnableFeature(
        lens::features::kLensOverlayContextualSearchbox);
  }
  ~LensSearchFeatureFlagsUtilsContextualSearchboxEnabledTest() override =
      default;

 protected:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsContextualSearchboxEnabledTest,
    TestIsLensOverlayContextualSearchboxEnabled_FeatureOverriddenEnabled_ButCsbIneligible) {
  // If feature is overridden to enabled, it should still return false if
  // CSB is ineligible.
  SetUpAimEligibilityService(/*is_locally_eligible=*/true,
                             /*is_server_eligible=*/true,
                             /*server_eligibility_enabled=*/true,
                             /*is_csb_eligible=*/false);
  EXPECT_FALSE(
      lens::IsLensOverlayContextualSearchboxEnabled(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsContextualSearchboxEnabledTest,
    TestIsLensOverlayContextualSearchboxEnabled_FeatureOverriddenEnabled_AndCsbEligible) {
  // If feature is overridden to enabled, it should return true if CSB
  // is eligible.
  SetUpAimEligibilityService(/*is_locally_eligible=*/true,
                             /*is_server_eligible=*/true,
                             /*server_eligibility_enabled=*/true,
                             /*is_csb_eligible=*/true);
  EXPECT_TRUE(
      lens::IsLensOverlayContextualSearchboxEnabled(browser()->GetProfile()));
}

// Test fixture with kLensOverlayContextualSearchbox feature disabled.
class LensSearchFeatureFlagsUtilsContextualSearchboxDisabledTest
    : public LensSearchFeatureFlagsUtilsBrowserTestBase {
 public:
  LensSearchFeatureFlagsUtilsContextualSearchboxDisabledTest() {
    feature_list_.InitAndDisableFeature(
        lens::features::kLensOverlayContextualSearchbox);
  }
  ~LensSearchFeatureFlagsUtilsContextualSearchboxDisabledTest() override =
      default;

 protected:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    LensSearchFeatureFlagsUtilsContextualSearchboxDisabledTest,
    TestIsLensOverlayContextualSearchboxEnabled_FeatureOverriddenDisabled) {
  // If feature is overridden to disabled, it should return false even if
  // CSB is eligible.
  SetUpAimEligibilityService(/*is_locally_eligible=*/true,
                             /*is_server_eligible=*/true,
                             /*server_eligibility_enabled=*/true,
                             /*is_csb_eligible=*/true);
  EXPECT_FALSE(
      lens::IsLensOverlayContextualSearchboxEnabled(browser()->GetProfile()));
}
