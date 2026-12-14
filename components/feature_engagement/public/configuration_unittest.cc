// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/feature_engagement/public/configuration.h"

#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>

#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "build/build_config.h"
#include "components/feature_engagement/public/feature_configurations.h"
#include "components/feature_engagement/public/feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_IOS)
#include "components/feature_engagement/public/group_configurations.h"
#include "components/feature_engagement/public/group_list.h"
#endif  // !BUILDFLAG(IS_IOS)

namespace feature_engagement {

TEST(ComparatorTest, Any) {
  EXPECT_TRUE(Comparator(ANY, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(ANY, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(ANY, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(ANY, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(ANY, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(ANY, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(ANY, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, AnyRelaxed) {
  EXPECT_TRUE(Comparator(ANY_RELAXED, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(ANY_RELAXED, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, LessThan) {
  EXPECT_FALSE(Comparator(LESS_THAN, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(LESS_THAN, 1).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(LESS_THAN, 1).MeetsCriteria(1));
  EXPECT_FALSE(Comparator(LESS_THAN, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(LESS_THAN, 10).MeetsCriteria(9));
  EXPECT_FALSE(Comparator(LESS_THAN, 10).MeetsCriteria(10));
  EXPECT_FALSE(Comparator(LESS_THAN, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, GreaterThan) {
  EXPECT_FALSE(Comparator(GREATER_THAN, 0).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(GREATER_THAN, 1).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(GREATER_THAN, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(GREATER_THAN, 1).MeetsCriteria(2));
  EXPECT_FALSE(Comparator(GREATER_THAN, 10).MeetsCriteria(9));
  EXPECT_FALSE(Comparator(GREATER_THAN, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(GREATER_THAN, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, LessThanOrEqual) {
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 1).MeetsCriteria(1));
  EXPECT_FALSE(Comparator(LESS_THAN_OR_EQUAL, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(LESS_THAN_OR_EQUAL, 10).MeetsCriteria(10));
  EXPECT_FALSE(Comparator(LESS_THAN_OR_EQUAL, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, GreaterThanOrEqual) {
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 0).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(GREATER_THAN_OR_EQUAL, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 1).MeetsCriteria(2));
  EXPECT_FALSE(Comparator(GREATER_THAN_OR_EQUAL, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(GREATER_THAN_OR_EQUAL, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, Equal) {
  EXPECT_TRUE(Comparator(EQUAL, 0).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(EQUAL, 1).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(EQUAL, 1).MeetsCriteria(1));
  EXPECT_FALSE(Comparator(EQUAL, 1).MeetsCriteria(2));
  EXPECT_FALSE(Comparator(EQUAL, 10).MeetsCriteria(9));
  EXPECT_TRUE(Comparator(EQUAL, 10).MeetsCriteria(10));
  EXPECT_FALSE(Comparator(EQUAL, 10).MeetsCriteria(11));
}

TEST(ComparatorTest, NotEqual) {
  EXPECT_FALSE(Comparator(NOT_EQUAL, 0).MeetsCriteria(0));
  EXPECT_TRUE(Comparator(NOT_EQUAL, 1).MeetsCriteria(0));
  EXPECT_FALSE(Comparator(NOT_EQUAL, 1).MeetsCriteria(1));
  EXPECT_TRUE(Comparator(NOT_EQUAL, 1).MeetsCriteria(2));
  EXPECT_TRUE(Comparator(NOT_EQUAL, 10).MeetsCriteria(9));
  EXPECT_FALSE(Comparator(NOT_EQUAL, 10).MeetsCriteria(10));
  EXPECT_TRUE(Comparator(NOT_EQUAL, 10).MeetsCriteria(11));
}

TEST(FeatureConfigurationsTest, ClientSideConfigsSetTriggerAndUsed) {
  // Pre-existing configs that landed without `config.used`. Adding new entries
  // requires `[UserEducation.MissingUsedException]=<bug or design doc>` in the
  // CL description; if a feature has no meaningful used event, configure
  // `config.used` with `kAlwaysTrue` and `window=0` instead.
  static constexpr auto kMissingUsedExceptions =
      base::MakeFixedFlatSet<std::string_view>({
          // keep-sorted start
          "IPH_AimActivationHint",
          "IPH_AppRatingPrompt",
          "IPH_AutofillDisabledVirtualCardSuggestion",
          "IPH_ContextualPageActions_ActionChip",
          "IPH_DefaultBrowserPromoMagicStack",
          "IPH_PasswordsManagementBubbleAfterSave",
          "IPH_PasswordsManagementBubbleDuringSignin",
          "IPH_PerformanceInterventionDialogFeature",
          "IPH_PriceTrackingEmailConsentFeature",
          "IPH_PriceTrackingPageActionIconLabelFeature",
          "IPH_ReaderModeDistillInApp",
          "IPH_ShoppingCollectionFeature",
          "IPH_TabGroupShareUpdate",
          "IPH_TabGroupShareVersionUpdate",
          "IPH_TabGroupsRemoteGroup",
          "IPH_iOSGeminiImageRemixFeature",
          "IPH_iOSLensOverlayEscapeHatchTip",
          "IPH_iOSPromoAllTabs",
          "IPH_iOSPromoGenericDefaultBrowser",
          "IPH_iOSPromoMadeForIOS",
          "IPH_iOSPromoStaySafe",
          "IPH_iOSSwitchAccountsWithNTPAccountParticleDiscFeature",
          // keep-sorted end
      });

  for (const base::Feature* feature : GetAllFeatures()) {
    std::optional<FeatureConfig> config = GetClientSideFeatureConfig(feature);
    if (!config.has_value()) {
      continue;
    }
    EXPECT_TRUE(config->valid) << feature->name;
    EXPECT_NE(config->trigger, EventConfig()) << feature->name;
    EXPECT_FALSE(config->trigger.name.empty()) << feature->name;

    if (kMissingUsedExceptions.contains(feature->name)) {
      EXPECT_EQ(config->used, EventConfig())
          << feature->name
          << " now configures `used`; remove it from kMissingUsedExceptions.";
    } else {
      EXPECT_NE(config->used, EventConfig())
          << feature->name
          << " must configure `config.used` (for features with no meaningful "
             "used event, set `config.used` with `kAlwaysTrue` and window 0; "
             "see components/feature_engagement/README.md#FeatureConfig).";
      EXPECT_FALSE(config->used.name.empty()) << feature->name;
    }
  }
}

#if !BUILDFLAG(IS_IOS)
// Tests that client-side feature and group configs on non-iOS platforms do not
// request `StorageType::DEVICE`, which only takes effect when on-device storage
// is enabled (currently iOS-only).
TEST(FeatureConfigurationsTest,
     ClientSideConfigsDoNotUseDeviceStorageOnNonIOS) {
  for (const base::Feature* feature : GetAllFeatures()) {
    std::optional<FeatureConfig> config = GetClientSideFeatureConfig(feature);
    if (!config.has_value()) {
      continue;
    }
    EXPECT_NE(config->storage_type, StorageType::DEVICE) << feature->name;
    EXPECT_NE(config->used.storage_type, StorageType::DEVICE) << feature->name;
    EXPECT_NE(config->trigger.storage_type, StorageType::DEVICE)
        << feature->name;
    for (const EventConfig& event_config : config->event_configs) {
      EXPECT_NE(event_config.storage_type, StorageType::DEVICE)
          << feature->name << " / " << event_config.name;
    }
  }

  for (const base::Feature* group : GetAllGroups()) {
    std::optional<GroupConfig> config = GetClientSideGroupConfig(group);
    if (!config.has_value()) {
      continue;
    }
    EXPECT_NE(config->trigger.storage_type, StorageType::DEVICE) << group->name;
    for (const EventConfig& event_config : config->event_configs) {
      EXPECT_NE(event_config.storage_type, StorageType::DEVICE)
          << group->name << " / " << event_config.name;
    }
  }
}
#endif  // !BUILDFLAG(IS_IOS)

// Tests that default and 4-argument `EventConfig` constructors leave
// `storage_type` unset.
TEST(EventConfigTest, StorageTypeUnsetByDefault) {
  EventConfig default_config;
  EXPECT_EQ(default_config.storage_type, std::nullopt);

  EventConfig four_arg_config("event", Comparator(EQUAL, 0), 7, 30);
  EXPECT_EQ(four_arg_config.storage_type, std::nullopt);
}

// Tests that the 5-argument `EventConfig` constructor populates `storage_type`.
TEST(EventConfigTest, FiveArgConstructorSetsStorageType) {
  EventConfig profile_config("event", Comparator(LESS_THAN, 3), 7, 30,
                             StorageType::PROFILE);
  EXPECT_EQ(profile_config.name, "event");
  EXPECT_EQ(profile_config.comparator, Comparator(LESS_THAN, 3));
  EXPECT_EQ(profile_config.window, 7u);
  EXPECT_EQ(profile_config.storage, 30u);
  EXPECT_EQ(profile_config.storage_type, StorageType::PROFILE);

  EventConfig device_config("event", Comparator(LESS_THAN, 3), 7, 30,
                            StorageType::DEVICE);
  EXPECT_EQ(device_config.storage_type, StorageType::DEVICE);
}

// Tests that `EventConfig` equality and `std::set` ordering distinguish rules
// that differ only in `storage_type`.
TEST(EventConfigTest, EqualityAndSetOrderingDistinguishStorageType) {
  EventConfig unset_config("shared_event", Comparator(EQUAL, 0), 7, 30);
  EventConfig profile_config("shared_event", Comparator(EQUAL, 0), 7, 30,
                             StorageType::PROFILE);
  EventConfig device_config("shared_event", Comparator(EQUAL, 0), 7, 30,
                            StorageType::DEVICE);

  EXPECT_NE(unset_config, profile_config);
  EXPECT_NE(unset_config, device_config);
  EXPECT_NE(profile_config, device_config);

  std::set<EventConfig> configs;
  configs.insert(unset_config);
  configs.insert(profile_config);
  configs.insert(device_config);
  EXPECT_EQ(configs.size(), 3u);

  // Inserting an identical rule does not add a duplicate.
  configs.insert(EventConfig("shared_event", Comparator(EQUAL, 0), 7, 30,
                             StorageType::DEVICE));
  EXPECT_EQ(configs.size(), 3u);
}

// Tests that `operator<<` prints `storage_type` on `EventConfig` only when
// explicitly set, and always prints `storage_type` on `FeatureConfig`.
TEST(EventConfigTest, StreamOperatorPrintsStorageType) {
  std::ostringstream unset_stream;
  unset_stream << EventConfig("event", Comparator(EQUAL, 0), 7, 30);
  EXPECT_EQ(unset_stream.str().find("storage_type"), std::string::npos);

  std::ostringstream profile_stream;
  profile_stream << EventConfig("event", Comparator(EQUAL, 0), 7, 30,
                                StorageType::PROFILE);
  EXPECT_NE(profile_stream.str().find("storage_type: PROFILE"),
            std::string::npos);

  std::ostringstream device_stream;
  device_stream << EventConfig("event", Comparator(EQUAL, 0), 7, 30,
                               StorageType::DEVICE);
  EXPECT_NE(device_stream.str().find("storage_type: DEVICE"),
            std::string::npos);

  FeatureConfig feature_config;
  std::ostringstream feature_profile_stream;
  feature_profile_stream << feature_config;
  EXPECT_NE(feature_profile_stream.str().find("storage_type: PROFILE"),
            std::string::npos);

  feature_config.storage_type = StorageType::DEVICE;
  std::ostringstream feature_device_stream;
  feature_device_stream << feature_config;
  EXPECT_NE(feature_device_stream.str().find("storage_type: DEVICE"),
            std::string::npos);
}

// Tests that `FeatureConfig` equality distinguishes `storage_type`.
TEST(FeatureConfigTest, EqualityDistinguishesStorageType) {
  FeatureConfig profile_config;
  profile_config.storage_type = StorageType::PROFILE;

  FeatureConfig device_config;
  device_config.storage_type = StorageType::DEVICE;

  EXPECT_NE(profile_config, device_config);

  device_config.storage_type = StorageType::PROFILE;
  EXPECT_EQ(profile_config, device_config);
}

}  // namespace feature_engagement
