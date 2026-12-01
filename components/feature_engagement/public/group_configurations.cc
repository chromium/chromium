// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/feature_engagement/public/group_configurations.h"

#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "components/feature_engagement/public/configuration.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/group_constants.h"

namespace feature_engagement {

std::optional<GroupConfig> GetClientSideGroupConfig(
    const base::Feature* group) {
#if BUILDFLAG(IS_IOS)
  if (kiOSFullscreenPromosGroup.name == group->name) {
    GroupConfig config = GroupConfig();
    config.valid = true;
    config.session_rate = Comparator(EQUAL, 0);
    // Only show a fullscreen promo once every two days.
    config.trigger =
        EventConfig("fullscreen_promos_group_trigger", Comparator(LESS_THAN, 1),
                    /*window=*/2, /*storage=*/1000);
    // Only show a fullscreen promo three times every seven days.
    config.event_configs.insert(EventConfig("fullscreen_promos_group_trigger",
                                            Comparator(LESS_THAN, 3),
                                            /*window=*/7, /*storage=*/1000));
    return config;
  }

  if (kiOSDefaultBrowserPromosGroup.name == group->name) {
    GroupConfig config = GroupConfig();
    config.valid = true;
    config.session_rate = Comparator(EQUAL, 0);
    // Default browser promos should be at least 14 days apart.
    config.trigger =
        EventConfig(events::kDefaultBrowserPromosGroupTrigger,
                    Comparator(LESS_THAN, 1), /*window=*/14, /*storage=*/365);
    // Default Browser promos shouldn't be shown if the Post Restore Default
    // Browser Promo has been shown in the past 7 days.
    config.event_configs.insert(
        EventConfig("post_restore_default_browser_promo_trigger",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/365));

    // Default Browser promos can be shown only after Chrome has been opened 7
    // or more times.
    config.event_configs.insert(
        EventConfig(events::kChromeOpened, Comparator(GREATER_THAN_OR_EQUAL, 7),
                    /*window=*/365, /*storage=*/365));

    // Default Browser promos should be shown after 3 or more days since FRE.
    config.event_configs.insert(EventConfig(events::kIOSDefaultBrowserFREShown,
                                            Comparator(EQUAL, 0), /*window=*/3,
                                            /*storage=*/365));
    return config;
  }

  if (kiOSTailoredDefaultBrowserPromosGroup.name == group->name) {
    GroupConfig config = GroupConfig();
    config.valid = true;
    config.session_rate = Comparator(EQUAL, 0);

    // Only one of the tailored promos ever can be shown.
    config.trigger = EventConfig(
        "tailored_default_browser_promos_group_trigger", Comparator(EQUAL, 0),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kiOSTailoredNonModalDefaultBrowserPromosGroup.name == group->name) {
    GroupConfig config = GroupConfig();
    config.valid = true;
    config.session_rate = kNoRestrictions;

    // No more than 1 promo across all variants per day.
    config.trigger =
        EventConfig("tailored_non_modal_default_browser_promos_group_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/365);

    // No more than 4 promos across all variants per 6 months
    config.event_configs.insert(
        EventConfig("tailored_non_modal_default_browser_promos_group_trigger",
                    Comparator(LESS_THAN, 4), /*window=*/180, /*storage=*/365));

    // Non-modal Default Browser promos wait at least 1 day after FRE.
    config.event_configs.insert(EventConfig(events::kIOSDefaultBrowserFREShown,
                                            Comparator(EQUAL, 0), /*window=*/1,
                                            /*storage=*/365));

    // Non-modal Default Browser promos should wait at least 1 day after a
    // fullscreen DB promo.
    config.event_configs.insert(
        EventConfig(events::kDefaultBrowserPromosGroupTrigger,
                    Comparator(EQUAL, 0), /*window=*/1, /*storage=*/365));

    return config;
  }

  if (kiOSNonModalSigninPromosGroup.name == group->name) {
    GroupConfig config = GroupConfig();
    config.valid = true;
    config.session_rate = kNoRestrictions;

    // No more than 1 promo across all variants per day.
    config.trigger =
        EventConfig("non_modal_signin_promos_group_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/365);

    // No more than 2 promos across all variants per 6 months
    config.event_configs.insert(
        EventConfig("non_modal_signin_promos_group_trigger",
                    Comparator(LESS_THAN, 2), /*window=*/180, /*storage=*/365));

    return config;
  }
  if (kiOSHomepageNewBadgesGroup.name == group->name) {
    GroupConfig config;
    config.valid = true;
    config.session_rate = kNoRestrictions;
    // Group Rule: Only allow 1 badge from this group per day.
    config.trigger =
        EventConfig("homepage_new_badges_group_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/365);
    // Group Rule: Don't show until the holdback period has elapsed.
    config.event_configs.insert(EventConfig(
        events::kIOSFREBadgeHoldbackPeriodElapsed,
        Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/kMaxWindowPeriod,
        /*storage=*/kMaxStoragePeriod));
    return config;
  }
#endif  // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_ANDROID)
  if (kClankDefaultBrowserPromosGroup.name == group->name) {
    // Default browser promos in this group can only be shown once every seven
    // days. Per-session limits are set on each promo instead of on the group,
    // leaving the Magic Stack card unaffected by other IPHs in the session.
    GroupConfig config = GroupConfig();
    config.valid = true;
    config.session_rate = kNoRestrictions;
    config.trigger = EventConfig("default_browser_promos_group_trigger",
                                 Comparator(EQUAL, 0), /*window=*/7,
                                 /*storage=*/kMaxStoragePeriod);
    // Default Browser promos in this groups can be shown only if the Role
    // Manager promo is not shown in the 7 days period.
    config.event_configs.insert(EventConfig(
        "role_manager_default_browser_promos_shown", Comparator(EQUAL, 0),
        /*window=*/7, /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kClankNewTabPageThemeCustomizationPromosGroup.name == group->name) {
    // Shared cooldown group for Clank NTP theme customization user education
    // surfaces (the 3-dot app menu IPH
    // `kIPHNewTabPageThemeCustomizationFeature` and the Magic Stack card
    // `kIPHNewTabPageThemeCustomizationMagicStackFeature`).
    // * Session rate restrictions are delegated to each individual feature's
    //   `FeatureConfig` (`kNoRestrictions` on the group so it does not override
    //   the Magic Stack card's `kNoRestrictions`).
    // * At most one promo from this group can be shown across a 7-day window.
    GroupConfig config = GroupConfig();
    config.valid = true;
    config.session_rate = kNoRestrictions;
    config.trigger = EventConfig(
        "ntp_theme_customization_promos_group_triggered", Comparator(EQUAL, 0),
        /*window=*/7, /*storage=*/kMaxStoragePeriod);
    // Also block the group if either member surface's individual trigger event
    // was recorded within the last 7 days (both for backwards compatibility
    // with `ntp_theme_customization_iph_triggered` prior to group enrollment
    // and in case `ntp_theme_customization_magic_stack_triggered` is recorded
    // directly via `Tracker::NotifyEvent`).
    config.event_configs.insert(
        EventConfig("ntp_theme_customization_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/7,
                    /*storage=*/kMaxStoragePeriod));
    config.event_configs.insert(
        EventConfig("ntp_theme_customization_magic_stack_triggered",
                    Comparator(EQUAL, 0), /*window=*/7,
                    /*storage=*/kMaxStoragePeriod));
    return config;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  if (kIPHDummyGroup.name == group->name) {
    // Only used for tests. Various magic tricks are used below to ensure this
    // config is invalid and unusable.
    GroupConfig config = GroupConfig();
    config.valid = true;
    config.session_rate = Comparator(LESS_THAN, 0);
    config.trigger =
        EventConfig("dummy_group_iph_trigger", Comparator(LESS_THAN, 0),
                    /*window=*/1, /*storage=*/1);
    return config;
  }

  return std::nullopt;
}

}  // namespace feature_engagement
