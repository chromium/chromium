// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/segmentation_platform/embedder/home_modules/home_modules_card_registry_ios.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/segmentation_platform/embedder/home_modules/app_bundle_promo_ephemeral_module.h"
#include "components/segmentation_platform/embedder/home_modules/card_selection_signals.h"
#include "components/segmentation_platform/embedder/home_modules/constants.h"
#include "components/segmentation_platform/embedder/home_modules/default_browser_promo_ephemeral_module.h"
#include "components/segmentation_platform/embedder/home_modules/home_modules_card_registry.h"
#include "components/segmentation_platform/embedder/home_modules/test_utils.h"
#include "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#include "components/segmentation_platform/embedder/home_modules/tips_manager/signal_constants.h"
#include "components/segmentation_platform/public/constants.h"
#include "components/segmentation_platform/public/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace segmentation_platform::home_modules {

class HomeModulesCardRegistryIOSTest : public testing::Test {
 public:
  HomeModulesCardRegistryIOSTest() = default;
  ~HomeModulesCardRegistryIOSTest() override = default;

  void SetUp() override {
    Test::SetUp();
    HomeModulesCardRegistryIOS::RegisterProfilePrefs(
        profile_pref_service_.registry());
    HomeModulesCardRegistryIOS::RegisterLocalStatePrefs(
        local_state_pref_service_.registry());
    profile_pref_service_.registry()->RegisterDictionaryPref(
        kTipsSignalHistory);
    local_state_pref_service_.registry()->RegisterDictionaryPref(
        kTipsSignalHistory);
  }

 protected:
  std::unique_ptr<HomeModulesCardRegistry> registry_;
  TestingPrefServiceSimple profile_pref_service_;
  TestingPrefServiceSimple local_state_pref_service_;
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the Registry registers the PriceTrackingNotificationPromo card
// when its feature is enabled.
TEST_F(HomeModulesCardRegistryIOSTest, TestPriceTrackingNotificationPromoCard) {
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);

  ASSERT_EQ(9u, registry_->all_output_labels().size());
  ASSERT_EQ(0u, registry_->get_label_index(kPlaceholderEphemeralModuleLabel));
  ASSERT_EQ(1u, registry_->get_label_index(kPriceTrackingNotificationPromo));
  ASSERT_EQ(16u, registry_->all_cards_input_size());
  const std::vector<std::unique_ptr<CardSelectionInfo>>& all_cards =
      registry_->get_all_cards_by_priority();
  ASSERT_EQ(6u, all_cards.size());
  ASSERT_EQ(std::string(kPriceTrackingNotificationPromo),
            std::string(all_cards.front()->card_name()));

  ExpectCardRegistered(registry_.get(), kPriceTrackingNotificationPromo,
                       {"has_subscription"});

  const CardSignalMap& signal_map = registry_->get_card_signal_map();
  ASSERT_EQ(0u, signal_map.find(kPriceTrackingNotificationPromo)
                    ->second.find("has_subscription")
                    ->second);
}

// Tests that the Registry registers the TipsEphemeralModule cards when the
// Tips (Magic Stack) is enabled.
TEST_F(HomeModulesCardRegistryIOSTest, TestTipsEphemeralModuleCards) {
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);

  ASSERT_EQ(9u, registry_->all_output_labels().size());
  ASSERT_EQ(0u, registry_->get_label_index(kPlaceholderEphemeralModuleLabel));
  ASSERT_EQ(2u,
            registry_->get_label_index(kLensEphemeralModuleSearchVariation));
  ASSERT_EQ(16u, registry_->all_cards_input_size());

  const std::vector<std::unique_ptr<CardSelectionInfo>>& all_cards =
      registry_->get_all_cards_by_priority();
  ASSERT_EQ(6u, all_cards.size());

  EXPECT_THAT(ExtractCardNames(all_cards),
              testing::Contains(kLensEphemeralModule));

  std::vector<std::string> signal_keys =
      GetSignalKeys(registry_->get_card_signal_map(), kLensEphemeralModule);
  EXPECT_THAT(signal_keys,
              testing::Contains(segmentation_platform::kLensNotUsedRecently));

  const CardSignalMap& signal_map = registry_->get_card_signal_map();
  ASSERT_EQ(8u, signal_map.find(kLensEphemeralModule)
                    ->second.find(segmentation_platform::kLensNotUsedRecently)
                    ->second);
}

// Tests that the Registry registers the Send Tab to Self ephemeral module card
// when the send-tab-to-self feature with Magic Stack param is enabled and the
// Tips (Magic Stack) is also enabled.
TEST_F(HomeModulesCardRegistryIOSTest, TestSendTabEphemeralModuleCard) {
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);

  ASSERT_EQ(9u, registry_->all_output_labels().size());
  ASSERT_EQ(0u, registry_->get_label_index(kPlaceholderEphemeralModuleLabel));
  ASSERT_EQ(6u, registry_->get_label_index(kSendTabNotificationPromo));
  ASSERT_EQ(16u, registry_->all_cards_input_size());
  const std::vector<std::unique_ptr<CardSelectionInfo>>& all_cards =
      registry_->get_all_cards_by_priority();
  ASSERT_EQ(6u, all_cards.size());

  ExpectCardRegistered(registry_.get(), kSendTabNotificationPromo,
                       {"send_tab_infobar_received_in_last_session"});

  const CardSignalMap& signal_map = registry_->get_card_signal_map();
  ASSERT_EQ(12u, signal_map.find(kSendTabNotificationPromo)
                     ->second.find("send_tab_infobar_received_in_last_session")
                     ->second);
}

// Tests that the Registry registers the `AppBundlePromoEphemeralModule` card
// when its feature is enabled.
TEST_F(HomeModulesCardRegistryIOSTest, TestAppBundlePromoCard) {
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);

  ExpectCardRegistered(registry_.get(), kAppBundlePromoEphemeralModule,
                       {kAppBundleAppsInstalledCountSignalKey});
}

// Tests that the Registry registers the `DefaultBrowserPromoEphemeralModule`
// card when its feature is enabled.
TEST_F(HomeModulesCardRegistryIOSTest, TestDefaultBrowserPromoCard) {
  feature_list_.InitAndEnableFeature(features::kDefaultBrowserMagicStackIos);
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);

  ExpectCardRegistered(registry_.get(), kDefaultBrowserPromoEphemeralModule,
                       {kIsDefaultBrowserSignalKey});
}

// Tests that the Registry registers the `NTPThemeEphemeralModule` card when its
// feature is enabled.
TEST_F(HomeModulesCardRegistryIOSTest, TestNTPThemeEphemeralModuleCard) {
  feature_list_.InitAndEnableFeature(features::kMagicStackNTPThemeTipIos);
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  ExpectCardRegistered(
      registry_.get(), kNTPThemeEphemeralModule,
      {kLacksNTPBackground, kNTPBackgroundNotSelectedRecently});
}

// Tests that the Registry registers the `NTPCustomizationEphemeralModule` card
// when its feature is enabled.
TEST_F(HomeModulesCardRegistryIOSTest,
       TestNTPCustomizationEphemeralModuleCard) {
  feature_list_.InitAndEnableFeature(
      features::kMagicStackNTPCustomizationTipIos);
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  ExpectCardRegistered(registry_.get(), kNTPCustomizationEphemeralModule,
                       {kNeverCustomizeNTP});
}

// Tests that the Registry registers the `TipsNotificationsEphemeralModule` card
// when its feature is enabled.
TEST_F(HomeModulesCardRegistryIOSTest,
       TestTipsNotificationsEphemeralModuleCard) {
  feature_list_.InitAndEnableFeature(
      features::kMagicStackTipsNotificationTipIos);
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  ExpectCardRegistered(
      registry_.get(), kTipsNotificationsEphemeralModule,
      {kNotOptInTipsNotifications, kTipsOptInPromptNotReceivedRecently});
}

// Tests that `HomeModulesCardRegistryIOS::ClearTipsPrefs` clears Tips prefs and
// re-registers exhausted Tips modules when `HomeModulesCardRegistry::Create` is
// called.
TEST_F(HomeModulesCardRegistryIOSTest, TestClearTipsPrefs) {
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  for (int i = 0; i < kTipsEphemeralCardModuleMaxImpressionCount; ++i) {
    registry_->NotifyCardShown(kLensEphemeralModuleSearchVariation);
  }

  // Without resetting, `kLensEphemeralModule` is no longer registered after
  // reaching its max impression count.
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  EXPECT_THAT(ExtractCardNames(registry_->get_all_cards_by_priority()),
              testing::Not(testing::Contains(kLensEphemeralModule)));

  // After calling `ClearTipsPrefs`, `kLensEphemeralModule` prefs are cleared so
  // the card is registered again on the next `Create()`.
  HomeModulesCardRegistryIOS::ClearTipsPrefs(&profile_pref_service_,
                                             &local_state_pref_service_);
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  EXPECT_THAT(ExtractCardNames(registry_->get_all_cards_by_priority()),
              testing::Contains(kLensEphemeralModule));
}

// Tests that the Registry excludes `GeminiEphemeralModule` when
// `kMagicStackGeminiTipIos` is disabled, and registers it with the expected
// signals when enabled.
TEST_F(HomeModulesCardRegistryIOSTest, TestGeminiEphemeralModuleCard) {
  EXPECT_TRUE(HomeModulesCardRegistryIOS::IsEphemeralTipsModuleLabel(
      kGeminiEphemeralModule));

  // Disabled by default: `GeminiEphemeralModule` must not be registered.
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  ExpectCardNotRegistered(
      registry_.get(), kGeminiEphemeralModule,
      {kGeminiLocationEligible, kGeminiAccountAndPolicyEligible,
       kGeminiNotUsedRecently, kAIModeNotUsedRecently});

  // Enabled: `GeminiEphemeralModule` is registered with all expected signals.
  feature_list_.InitAndEnableFeature(features::kMagicStackGeminiTipIos);
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  ExpectCardRegistered(
      registry_.get(), kGeminiEphemeralModule,
      {kGeminiLocationEligible, kGeminiAccountAndPolicyEligible,
       kGeminiNotUsedRecently, kAIModeNotUsedRecently, kIsNewUser});

  // Reaching the impression cap via `NotifyCardShown` stops registration on the
  // next `Create()`, and `ClearTipsPrefs` resets it.
  for (int i = 0; i < kTipsEphemeralCardModuleMaxImpressionCount; ++i) {
    registry_->NotifyCardShown(kGeminiEphemeralModule);
  }
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  EXPECT_THAT(ExtractCardNames(registry_->get_all_cards_by_priority()),
              testing::Not(testing::Contains(kGeminiEphemeralModule)));

  HomeModulesCardRegistryIOS::ClearTipsPrefs(&profile_pref_service_,
                                             &local_state_pref_service_);
  registry_ = HomeModulesCardRegistry::Create(&profile_pref_service_,
                                              &local_state_pref_service_);
  EXPECT_THAT(ExtractCardNames(registry_->get_all_cards_by_priority()),
              testing::Contains(kGeminiEphemeralModule));

  // Verify `ComputeCardResult` transitions from `kTop` to `kNotShown` after
  // `NotifyCardInteracted`.
  const auto& cards = registry_->get_all_cards_by_priority();
  auto it = std::find_if(cards.begin(), cards.end(), [](const auto& card) {
    return std::string_view(card->card_name()) == kGeminiEphemeralModule;
  });
  ASSERT_NE(it, cards.end());
  AllCardSignals signals = CreateAllCardSignals(
      it->get(), {
                     /* kAIModeNotUsedRecently */ 1.0f,
                     /* kGeminiAccountAndPolicyEligible */ 1.0f,
                     /* kGeminiLocationEligible */ 1.0f,
                     /* kGeminiNotUsedRecently */ 1.0f,
                     /* kIsNewUser */ 0.0f,
                 });
  CardSelectionSignals selection_signals(&signals, kGeminiEphemeralModule);
  EXPECT_EQ(EphemeralHomeModuleRank::kTop,
            (*it)->ComputeCardResult(selection_signals).position);

  registry_->NotifyCardInteracted(kGeminiEphemeralModule);
  EXPECT_EQ(EphemeralHomeModuleRank::kNotShown,
            (*it)->ComputeCardResult(selection_signals).position);
}

}  // namespace segmentation_platform::home_modules
