// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/feature_engagement/public/feature_configurations.h"

#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "components/feature_engagement/public/configuration.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/public/group_constants.h"

#if BUILDFLAG(IS_IOS)
#include "base/metrics/field_trial_params.h"
#include "components/feature_engagement/public/ios_promo_feature_configuration.h"
#endif  // BUILDFLAG(IS_IOS)

namespace {
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
const int k10YearsInDays = 365 * 10;
#endif
#if BUILDFLAG(IS_IOS)
const uint32_t kSwipeBackForwardFirstRunRecencyInDays = 60;
#endif
}  // namespace

namespace feature_engagement {

FeatureConfig CreateAlwaysTriggerConfig(const base::Feature* feature) {
  // Trim "IPH_" prefix from the feature name to use for trigger and used
  // events.
  const char* prefix = "IPH_";
  std::string stripped_feature_name = feature->name;
  if (base::StartsWith(stripped_feature_name, prefix,
                       base::CompareCase::SENSITIVE)) {
    stripped_feature_name = stripped_feature_name.substr(strlen(prefix));
  }

  // A config that always meets condition to trigger IPH.
  FeatureConfig config;
  config.valid = true;
  config.availability = kAlwaysAvailable;
  config.session_rate = kNoRestrictions;
  config.trigger =
      EventConfig(stripped_feature_name + "_trigger", kAlwaysTrue, 90, 90);
  config.used =
      EventConfig(stripped_feature_name + "_used", kAlwaysTrue, 90, 90);
  return config;
}

#if BUILDFLAG(IS_IOS)
std::optional<FeatureConfig> CreateNewUserGestureInProductHelpConfig(
    const base::Feature& feature,
    const char* action_event,
    const char* trigger_event,
    const char* used_event,
    const char* dismiss_button_tap_event,
    std::optional<uint32_t> first_run_recency_in_days = std::nullopt) {
  // Maximum storage days for iOS gesture IPHs in days. Note that they only
  // triggered for users who installed Chrome on iOS in the last specific number
  // of days, so this could be used as the maximum storage period of respective
  // events.
  const int kTotalMaxOccurrences = 2;
  const uint32_t kMaxStorageDays = 61;
  // The IPH only shows once a week, and honors `kTotalMaxOccurrences`.
  const int kDaysBetweenOccurrences = 7;

  FeatureConfig config;
  config.valid = true;
  config.availability = kAlwaysAvailable;
  config.session_rate = Comparator(EQUAL, 0);
  // The user hasn't done the action suggested by the IPH.
  config.used =
      EventConfig(used_event, Comparator(EQUAL, 0), /*window=*/kMaxStorageDays,
                  /*storage=*/kMaxStorageDays);
  // The IPH shows at most once per `kDaysBetweenOccurrences`.
  config.trigger = EventConfig(trigger_event, Comparator(EQUAL, 0),
                               /*window=*/kDaysBetweenOccurrences,
                               /*storage=*/kDaysBetweenOccurrences);
  config.event_configs.insert(
      EventConfig(trigger_event, Comparator(LESS_THAN, kTotalMaxOccurrences),
                  /*window=*/kMaxStorageDays, /*storage=*/kMaxStorageDays));
  // The IPH only shows when user performs the action that should trigger the
  // IPH at least twice since the last time the IPH shows, or since installation
  // if it hasn't.
  config.event_configs.insert(EventConfig(
      action_event, Comparator(GREATER_THAN_OR_EQUAL, 2),
      /*window=*/kDaysBetweenOccurrences, /*storage=*/kDaysBetweenOccurrences));
  // The user hasn't explicitly dismissed the same IPH before.
  config.event_configs.insert(EventConfig(dismiss_button_tap_event,
                                          Comparator(EQUAL, 0),
                                          /*window=*/kMaxStorageDays,
                                          /*storage=*/kMaxStorageDays));
  if (first_run_recency_in_days.has_value()) {
    config.event_configs.insert(EventConfig(
        events::kIOSFirstRunComplete, Comparator(GREATER_THAN_OR_EQUAL, 1),
        /*window=*/first_run_recency_in_days.value(), /*storage=*/360));
  }

  return config;
}
#endif

std::optional<FeatureConfig> GetClientSideFeatureConfig(
    const base::Feature* feature) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  if (kIPHPasswordsManagementBubbleAfterSaveFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.trigger = EventConfig("password_saved", Comparator(LESS_THAN, 1),
                                 /*window=*/360, /*storage=*/360);
    config.session_rate = kNoRestrictions;
    config.availability = kAlwaysAvailable;
    return config;
  }

  if (kIPHPasswordsManagementBubbleDuringSigninFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.trigger =
        EventConfig("signin_flow_detected", Comparator(LESS_THAN, 1),
                    /*window=*/360, /*storage=*/360);
    config.session_rate = kNoRestrictions;
    config.availability = kAlwaysAvailable;
    return config;
  }

  if (kIPHProfileSwitchFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Show the promo once a year if the profile menu was not opened.
    config.trigger = EventConfig("profile_switch_trigger", Comparator(EQUAL, 0),
                                 /*window=*/360, /*storage=*/360);
    config.used = EventConfig("profile_menu_shown", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHReadingListInSidePanelFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Show the promo once a year if the side panel was not opened.
    config.trigger = EventConfig("side_panel_trigger", Comparator(EQUAL, 0),
                                 /*window=*/360, /*storage=*/360);
    config.used = EventConfig("side_panel_shown", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHSidePanelGenericPinnableFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    // Show the promo once a year if the side panel was not opened.
    config.trigger =
        EventConfig("side_panel_pinnable_trigger", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.used = EventConfig(events::kSidePanelPinned, Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHGMCCastStartStopFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("gmc_start_stop_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/180, /*storage=*/180);
    config.used =
        EventConfig("media_route_stopped_from_gmc", Comparator(EQUAL, 0),
                    /*window=*/180, /*storage=*/180);
    return config;
  }

  if (kIPHGMCLocalMediaCastingFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger =
        EventConfig("gmc_local_media_cast_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/180, /*storage=*/180);
    config.used =
        EventConfig("media_route_started_from_gmc", Comparator(EQUAL, 0),
                    /*window=*/180, /*storage=*/180);

    return config;
  }

  if (kIPHDesktopSharedHighlightingFeature.name == feature->name) {
    // A config that allows the shared highlighting desktop IPH to be shown
    // when a user receives a highlight:
    // * Once per 7 days
    // * Up to 5 times but only if unused in the last 7 days.
    // * Used fewer than 2 times

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("iph_desktop_shared_highlighting_trigger",
                    Comparator(LESS_THAN, 5), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("iph_desktop_shared_highlighting_used",
                    Comparator(LESS_THAN, 2), /*window=*/360, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("iph_desktop_shared_highlighting_trigger",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    return config;
  }

  if (kIPHBatterySaverModeFeature.name == feature->name) {
    // Show promo once a year when the battery saver toolbar icon is visible.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("battery_saver_info_triggered", Comparator(LESS_THAN, 1),
                    /*window=*/360, /*storage=*/360);
    config.used = EventConfig("battery_saver_info_shown", Comparator(EQUAL, 0),
                              /*window=*/7, /*storage=*/360);
    return config;
  }

  if (kIPHMemorySaverModeFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Show the promo max 3 times, once per week.
    config.trigger =
        EventConfig("high_efficiency_prompt_in_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/7, /*storage=*/360);
    // This event is never logged but is included for consistency.
    config.used =
        EventConfig("high_efficiency_prompt_in_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.event_configs.insert(EventConfig("high_efficiency_prompt_in_trigger",
                                            Comparator(LESS_THAN, 1),
                                            /*window=*/360,
                                            /*storage=*/360));
    return config;
  }

  if (kIPHPerformanceInterventionDialogFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    // Show intervention dialog at most 3 times per day and no more than 21
    // times per week.
    config.trigger =
        EventConfig("performance_intervention_dialog_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/1, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("performance_intervention_dialog_trigger",
                    Comparator(LESS_THAN, 21), /*window=*/7, /*storage=*/360));
    return config;
  }

  if (kIPHPowerBookmarksSidePanelFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("iph_power_bookmarks_side_panel_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("power_bookmarks_side_panel_shown", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHPriceInsightsPageActionIconLabelFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Show the label once per day, 3 times max in 28 days.
    config.trigger =
        EventConfig("price_insights_page_action_icon_label_in_trigger",
                    kAlwaysTrue, /*window=*/0, /*storage=*/360);
    config.used = EventConfig("price_insights_page_action_icon_label_used",
                              kAlwaysTrue, /*window=*/0, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("price_insights_page_action_icon_label_in_trigger",
                    kAlwaysTrue, /*window=*/0, /*storage=*/360));
    return config;
  }

  if (kIPHPriceTrackingEmailConsentFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    // Show the IPH up to 3 times per month.
    config.trigger =
        EventConfig("price_tracking_email_consent_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/30, /*storage=*/360);
    return config;
  }

  if (kIPHPriceTrackingInSidePanelFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Show the promo once a year if the price tracking IPH was not triggered.
    config.trigger =
        EventConfig("iph_price_tracking_side_panel_trigger",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("price_tracking_side_panel_shown", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHPriceTrackingPageActionIconLabelFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Show the promo once per day.
    config.trigger =
        EventConfig("price_tracking_page_action_icon_label_in_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360);
    return config;
  }

  if (kIPHShoppingCollectionFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    // Show the IPH 3 times per year.
    config.trigger =
        EventConfig("shopping_collection_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHSmartTabSharingTryItFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Show the promo max 3 times total (per year), once per week.
    config.trigger =
        EventConfig("smart_tab_sharing_try_it_trigger", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/7);
    config.event_configs.insert(EventConfig("smart_tab_sharing_try_it_trigger",
                                            Comparator(LESS_THAN, 3),
                                            /*window=*/360,
                                            /*storage=*/360));
    config.used =
        EventConfig("smart_tab_sharing_try_it_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHSmartTabSharingDefaultOnFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Show the promo max 3 times total (per year), once per week.
    // Repeated activation of smart tab sharing is also required.
    config.trigger =
        EventConfig("smart_tab_sharing_default_on_trigger",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/7);
    config.event_configs.insert(
        EventConfig("smart_tab_sharing_default_on_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    config.event_configs.insert(EventConfig(
        "smart_tab_sharing_activated", Comparator(GREATER_THAN_OR_EQUAL, 3),
        /*window=*/360, /*storage=*/360));
    config.used =
        EventConfig("smart_tab_sharing_default_on_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (kIPHExtensionsMenuFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);

    // Show promo up to three times a year or until the extensions menu is
    // opened while any extension has access to the current site.
    config.trigger =
        EventConfig("extensions_menu_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("extensions_menu_opened_while_extension_has_access",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHExtensionsRequestAccessButtonFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);

    // Show promo up to three times a year or until the request access button
    // is clicked.
    config.trigger =
        EventConfig("extensions_request_access_button_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("extensions_request_access_button_clicked",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    return config;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  if (kIPHCompanionSidePanelFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;

    // Show the promo up to 3 times a year.
    config.trigger =
        EventConfig("iph_companion_side_panel_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("companion_side_panel_accessed_via_toolbar_button",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHCompanionSidePanelRegionSearchFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    // Show the promo up to 3 times a year.
    config.trigger =
        EventConfig("iph_companion_side_panel_region_search_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("companion_side_panel_region_search_button_clicked",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHPasswordsWebAppProfileSwitchFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("iph_passwords_web_app_profile_switch_triggered",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("web_app_profile_menu_shown", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHPasswordManagerShortcutFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("iph_password_manager_shortcut_triggered",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("password_manager_shortcut_created", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHPasswordSharingFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger =
        EventConfig("password_sharing_iph_triggered", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("password_share_button_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHDiscardRingFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig("discard_ring_trigger", Comparator(EQUAL, 0),
                                 /*window=*/360, /*storage=*/360);
    // This event is never logged but is included for consistency.
    config.used = EventConfig("discard_ring_used", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHDownloadEsbPromoFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    // Because this is a custom configuration being used in desktop user ed, use
    // a non-default availability so the configurator doesn't try to write its
    // own.
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 0);
    config.session_rate = kNoRestrictions;
    // Don't show if user has already seen an IPH this session.
    // Show the promo max once a year if the user hasn't interacted with
    // a dangerous download within the last 21 days.
    config.trigger =
        EventConfig("download_bubble_esb_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("enable_enhanced_protection", Comparator(EQUAL, 0),
                    /*window=*/21, /*storage=*/360);
    config.event_configs.insert(EventConfig(
        "download_bubble_dangerous_download_detected",
        Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/21, /*storage=*/360));
    return config;
  }
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (kEsbDownloadRowPromoFeature.name == feature->name) {
    // A config that allows a promotion row referring users to enable Enhanced
    // Safe Browsing (ESB), to be shown on the Downloads manager page. It
    // can be viewed at most 7 times without interaction across a 90 day period.
    // If the user clicks, then we aritificially increment the viewed event by 4
    // so that the row can be seen at most 2 more times.
    //
    // The trigger management can be found in
    // c/b/ui/webui/downloads/downloads_dom_handler.cc
    FeatureConfig config;
    config.valid = true;
    // Because this is a custom configuration being used in desktop user ed, use
    // a non-default availability so the configurator doesn't try to write its
    // own.
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 0);
    config.session_rate = kNoRestrictions;

    // This isn't an IPH so we don't suppress other engagement features.
    SessionRateImpact session_rate_impact;
    session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.session_rate_impact = session_rate_impact;

    // This isn't an IPH so we don't want to block or be blocked by any other
    // engagement features.
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;

    config.trigger = EventConfig("dangerous_download_esb_promo_row_trigger",
                                 kAlwaysTrue, 360, 360);
    config.used =
        EventConfig("enable_enhanced_protection", Comparator(EQUAL, 0),
                    /*window=*/21, /*storage=*/90);
    config.event_configs.insert(EventConfig("esb_download_promo_row_viewed",
                                            Comparator(LESS_THAN, 7),
                                            /*window=*/90, /*storage=*/90));
    config.event_configs.insert(EventConfig("esb_download_promo_row_clicked",
                                            Comparator(LESS_THAN, 3),
                                            /*window=*/90, /*storage=*/90));

    return config;
  }
#endif

  if (kIPHBackNavigationMenuFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig("back_navigation_menu_iph_is_triggered",
                                 Comparator(LESS_THAN_OR_EQUAL, 4),
                                 /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("back_navigation_menu_is_opened", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/360);
    config.snooze_params.snooze_interval = 7;
    config.snooze_params.max_limit = 4;
    return config;
  }

  if (kIPHComposeNewBadgeFeature.name == feature->name) {
    // A config that allows the new badge displayed in the Compose feature nudge
    // to be shown at most 4 times in a 10-day window and only while the user
    // has opened the Compose feature less than 3 times.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("compose_new_badge_triggered", Comparator(LESS_THAN, 4),
                    /*window=*/10, /*storage=*/360);
    config.used = EventConfig("compose_activated", Comparator(LESS_THAN, 3),
                              /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHComposeMSBBSettingsFeature.name == feature->name) {
    // A config that allows a toast to be displayed in the Settings page when
    // opened via the Compose MSBB feature
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger = EventConfig("compose_msbb_settings_feature_trigger",
                                 kAlwaysTrue, 90, 90);
    config.used =
        EventConfig("compose_msbb_settings_feature_used", kAlwaysTrue, 90, 90);
    return config;
  }

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_LINUX) ||
  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
  if (kIPHiOSPasswordPromoDesktopFeature.name == feature->name) {
    // A config for allowing other IPH's to explicitly block the iOS password
    // promo bubble on desktop if needed. Blocked and blocking by default, so
    // won't appear at the same time as other IPH, but without any session rate
    // impact.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::ALL;
    config.blocking.type = Blocking::Type::ALL;
    config.used =
        EventConfig("ios_password_promo_bubble_on_desktop_interacted_with",
                    kAlwaysTrue, /*window=*/0, /*storage=*/0);
    config.trigger = EventConfig("ios_password_promo_bubble_on_desktop_shown",
                                 kAlwaysTrue, /*window=*/0, /*storage=*/0);
    return config;
  }

  if (kIPHiOSAddressPromoDesktopFeature.name == feature->name) {
    // A config for allowing other IPH's to explicitly block the iOS address
    // promo bubble on desktop if needed. Blocked and blocking by default, so
    // won't appear at the same time as other IPH, but without any session rate
    // impact.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::ALL;
    config.blocking.type = Blocking::Type::ALL;
    config.used =
        EventConfig("ios_address_promo_bubble_on_desktop_interacted_with",
                    kAlwaysTrue, /*window=*/0, /*storage=*/0);
    config.trigger = EventConfig("ios_address_promo_bubble_on_desktop_shown",
                                 kAlwaysTrue, /*window=*/0, /*storage=*/0);
    return config;
  }

  if (kIPHiOSPaymentPromoDesktopFeature.name == feature->name) {
    // A config for allowing other IPH's to explicitly block the iOS payment
    // promo bubble on desktop if needed. Blocked and blocking by default, so
    // won't appear at the same time as other IPH, but without any session rate
    // impact.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::ALL;
    config.blocking.type = Blocking::Type::ALL;
    config.used =
        EventConfig("ios_payment_promo_bubble_on_desktop_interacted_with",
                    kAlwaysTrue, /*window=*/0, /*storage=*/0);
    config.trigger = EventConfig("ios_payment_promo_bubble_on_desktop_shown",
                                 kAlwaysTrue, /*window=*/0, /*storage=*/0);
    return config;
  }

  if (kIPHiOSLensPromoDesktopFeature.name == feature->name) {
    // Config for allowing other IPH's to explicitly block the iOS lens
    // promo bubble on desktop if needed. Blocked and blocking by default, so
    // won't appear at the same time as other IPH, but without any session rate
    // impact.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::ALL;
    config.blocking.type = Blocking::Type::ALL;
    config.used =
        EventConfig("ios_lens_promo_bubble_on_desktop_interacted_with",
                    kAlwaysTrue, /*window=*/0, /*storage=*/0);
    config.trigger = EventConfig("ios_lens_promo_bubble_on_desktop_shown",
                                 kAlwaysTrue, /*window=*/0, /*storage=*/0);
    return config;
  }

  if (kIPHiOSEnhancedBrowsingDesktopFeature.name == feature->name) {
    // Config for allowing other IPH's to explicitly block the iOS enhanced
    // browsing promo bubble on desktop if needed. Blocked and blocking by
    // default, so won't appear at the same time as other IPH, but without any
    // session rate impact.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::ALL;
    config.blocking.type = Blocking::Type::ALL;
    config.used = EventConfig(
        "ios_enhanced_browsing_promo_bubble_on_desktop_interacted_with",
        kAlwaysTrue, /*window=*/0, /*storage=*/0);
    config.trigger =
        EventConfig("ios_enhanced_browsing_promo_bubble_on_desktop_shown",
                    kAlwaysTrue, /*window=*/0, /*storage=*/0);
    return config;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
  // CONFIGURATION_ANDROID_START
  if (kIPHAccountSettingsAvatarCustomization.name == feature->name) {
    // "You can now easily update your profile picture", anchored to the avatar
    // of the Account settings, which opens the Google Account profile picture
    // picker.
    // * At most 3 times in its lifetime, with a 7-day cooldown.
    // * Never once the user has tapped the avatar.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("account_settings_avatar_customization_trigger",
                    Comparator(LESS_THAN, 3),
                    /*window=*/k10YearsInDays,
                    /*storage=*/k10YearsInDays);
    config.event_configs.insert(
        EventConfig("account_settings_avatar_customization_trigger",
                    Comparator(EQUAL, 0), /*window=*/7,
                    /*storage=*/k10YearsInDays));
    config.used = EventConfig("account_settings_avatar_customization_used",
                              Comparator(EQUAL, 0),
                              /*window=*/k10YearsInDays,
                              /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHAndroidBottomBarAddressBar.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;

    // IPH can show even if other IPHs have shown this session.
    config.session_rate = kNoRestrictions;

    // Show at most 3 times in 360 days, and at most once per 7 days.
    config.trigger =
        EventConfig("android_bottom_bar_address_bar_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("android_bottom_bar_address_bar_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/7, /*storage=*/360));

    // Require that the bottom bar education flow has been shown at least once.
    config.event_configs.insert(EventConfig(
        "android_bottom_bar_education_trigger",
        Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/360, /*storage=*/360));

    // Stop showing once the user interacts with the address bar long-press
    // menu.
    config.used =
        EventConfig("bottom_toolbar_menu_triggered", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHAndroidBottomBarEducation.name == feature->name) {
    FeatureConfig config;
    config.valid = true;

    // IPH is always available at start-up.
    config.availability = kAlwaysAvailable;

    // IPH only shows if no other IPH has shown this session.
    config.session_rate = Comparator(EQUAL, 0);

    // Count toward the session rate, so session-limited IPHs (e.g. NTP theme
    // customization) don't show in the same session as the education bubble
    // or opt-in dialog, including after the opt-in activity recreate.
    config.session_rate_impact.type = SessionRateImpact::Type::ALL;

    // IPH only shows once per 360 days.
    config.trigger =
        EventConfig("android_bottom_bar_education_trigger",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);

    // IPH will not show if the user has completed the flow previously.
    config.used =
        EventConfig("android_bottom_bar_education_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);

    // Keep storage for this event even before
    // IPH_AndroidBottomBarGlicStandalone is enabled, so onboarding that already
    // introduced Gemini still suppresses the standalone tooltip later.
    config.event_configs.insert(
        EventConfig("android_bottom_bar_education_glic_shown", kAlwaysTrue,
                    /*window=*/0, /*storage=*/360));
    return config;
  }

  if (kIPHAndroidBottomBarEducationTooltips.name == feature->name) {
    FeatureConfig config;
    config.valid = true;

    config.availability = kAlwaysAvailable;

    // Not limited by session rate: the tour starts right after the opt-in
    // dialog, which already counted toward this session.
    config.session_rate = kNoRestrictions;

    // The tour is the payoff of an explicit opt-in, so don't let another IPH
    // that happens to be showing push it to a later visit.
    config.blocked_by.type = BlockedBy::Type::NONE;

    // It must block any other features from showing while the tooltips
    // are active.
    config.blocking.type = Blocking::Type::ALL;

    // Count toward the session rate, so session-limited IPHs don't show in
    // the same session as the tour.
    config.session_rate_impact.type = SessionRateImpact::Type::ALL;

    // IPH only shows once per 360 days.
    config.trigger =
        EventConfig("android_bottom_bar_education_tooltips_trigger",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);

    // The tour is a one-time walkthrough of several bottom bar buttons that
    // starts right after the user opts in, so no single action makes it
    // redundant, and the trigger already limits it to once per 360 days.
    config.used =
        EventConfig("android_bottom_bar_education_tooltips_used", kAlwaysTrue,
                    /*window=*/0, /*storage=*/360);

    // Only triggers after the user accepts the opt-in dialog. The tour
    // normally starts right after the activity recreate; the 360-day window
    // lets a user who opted in but missed it still get it on a later visit.
    config.event_configs.insert(
        EventConfig("android_bottom_bar_education_opt_in_accepted",
                    Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/360,
                    /*storage=*/360));

    return config;
  }

  if (kIPHAndroidBottomBarGlicStandalone.name == feature->name) {
    FeatureConfig config;
    config.valid = true;

    // IPH is always available at start-up.
    config.availability = kAlwaysAvailable;

    // IPH only shows if no other IPH has shown this session.
    config.session_rate = Comparator(EQUAL, 0);

    // IPH only shows once per 360 days.
    config.trigger = EventConfig("android_bottom_bar_glic_standalone_trigger",
                                 Comparator(EQUAL, 0),
                                 /*window=*/360, /*storage=*/360);

    // IPH will not show if the user has already used Gemini on Android.
    config.used = EventConfig("glic_android_used", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);

    // Require that the bottom bar education flow has already been shown.
    config.event_configs.insert(EventConfig(
        "android_bottom_bar_education_trigger",
        Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/360, /*storage=*/360));

    // Do not show if onboarding already showed the Gemini bubble or tooltip.
    config.event_configs.insert(EventConfig(
        "android_bottom_bar_education_glic_shown", Comparator(EQUAL, 0),
        /*window=*/360, /*storage=*/360));
    return config;
  }

  if (kIPHAimActivationHint.name == feature->name) {
    // A config that changes the omnibox hint text to activate the AI Mode chip
    // on Android Desktop via keystrokes.
    // * Show at most 3 times per day.
    // * Show at most 15 times total.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("aim_activation_hint_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/1, /*storage=*/360);
    config.event_configs.insert(EventConfig("aim_activation_hint_trigger",
                                            Comparator(LESS_THAN, 15),
                                            /*window=*/360, /*storage=*/360));
    return config;
  }

  if (kIPHAndroidVerticalTabsNewLabel.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;

    // This is a "New" label, we always want it to show and we don't want it to
    // be blocked by or block any other IPH, or contribute to session rate.
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;

    // "New" label only shows 3 times in its lifetime
    config.trigger = EventConfig(
        "android_vertical_tabs_new_label_trigger", Comparator(LESS_THAN, 3),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);

    // "New" label never shows once Vertical Tabs have been used at least once.
    config.used =
        EventConfig("android_vertical_tabs_promo_used", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHOnStartupSettingsNewLabel.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;

    // This is a "New" label, we always want it to show and we don't want it to
    // be blocked by or block any other IPH, or contribute to session rate.
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;

    // "New" label shows fewer than 6 times in its lifetime.
    config.trigger = EventConfig(
        "on_startup_settings_new_label_trigger", Comparator(LESS_THAN, 6),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);

    // "New" label never shows once the On startup page has been opened.
    config.used =
        EventConfig("settings_on_startup_opened", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPH_BlueBubbleCooldownGroup.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    // The blue bubble IPH cooldown relies on the session rate to determine
    // whether it is OK for an IPH to show (at most 1 per session).
    config.session_rate = Comparator(EQUAL, 0);
    config.session_rate_impact.type = SessionRateImpact::Type::EXPLICIT;
    config.session_rate_impact.affected_features =
        std::vector<std::string>{kIPH_BlueBubbleCooldownGroup.name};
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    // Use an always-true condition here because the cooldown rule is only
    // decided by the session rate.
    config.trigger = EventConfig("blue_bubble_cooldown_group_trigger",
                                 kAlwaysTrue, /*window=*/0, /*storage=*/360);
    // Required for valid config; never fired (count == 0), so EQUAL 0 never
    // blocks.
    config.used = EventConfig("cooldown_group_used", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPH_InterruptiveIphCooldownGroup.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    // Use a no-restrictions condition here because the cooldown rule is only
    // decided by the trigger condition.
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::EXPLICIT;
    config.session_rate_impact.affected_features =
        std::vector<std::string>{kIPH_InterruptiveIphCooldownGroup.name};
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    // The interruptive IPH cooldown relies on the trigger condition to
    // determine whether it is OK for an IPH to show (at most 1 every 3 days).
    config.trigger =
        EventConfig("interruptive_iph_cooldown_group_trigger",
                    Comparator(EQUAL, 0), /*window=*/3, /*storage=*/360);
    // Required for valid config; never fired (count == 0), so EQUAL 0 never
    // blocks.
    config.used = EventConfig("cooldown_group_used", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHFuseboxAttachmentFeature.name == feature->name) {
    // A config that allows measurement for user engagement on the fusebox
    // attachment button by checking:
    // * Interacted with attachment popup at least 1 time in 90 days.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger = EventConfig("fusebox_attachment_popup_shown", kAlwaysTrue,
                                 /*window=*/0, /*storage=*/0);
    config.used = EventConfig("fusebox_attachment_popup_interacted_with",
                              kAlwaysTrue, /*window=*/0, /*storage=*/0);
    config.event_configs.insert(EventConfig("fusebox_attachment_popup_used",
                                            Comparator(GREATER_THAN, 0),
                                            /*window=*/28, /*storage=*/360));
    return config;
  }

  if (kIPHFuseboxPlusButtonHintFeature.name == feature->name) {
    // Shows the IPH callout on the fusebox (+) button for users who have
    // not yet engaged with the fusebox attachment menu (after a 7-day
    // availability delay, at most 3 times in its lifetime, with a 7-day
    // cooldown between impressions).
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 7);
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "fusebox_plus_button_hint_trigger", Comparator(LESS_THAN, 3),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.event_configs.insert(
        EventConfig("fusebox_plus_button_hint_trigger", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/k10YearsInDays));
    config.used =
        EventConfig("fusebox_attachment_popup_used", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHAccountSettingsHistorySync.name == feature->name) {
    // A config that allows the history sync opt-in toggle IPH to be shown
    // only once when a user who is signed-in but not syncing history and tabs
    // visits the account settings page.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("instance_switcher_iph_trigger", Comparator(LESS_THAN, 1),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("instance_switcher_used", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHExtensionsManageToolbarFeature.name == feature->name) {
    // Allows an IPH to be shown after a user installs an extension to inform
    // them where it can be managed.
    // Constraints:
    // - Show at most once per year (360 days).
    // - Only show if the user hasn't already clicked the extensions menu
    //   button (puzzle piece) on their own.
    // - session_rate is set to EQUAL, 0 to ensure we don't show this if another
    //   IPH was already shown in the same session.
    std::optional<FeatureConfig> config = FeatureConfig();
    config->valid = true;
    config->availability = kAlwaysAvailable;
    config->session_rate = Comparator(EQUAL, 0);
    config->trigger =
        EventConfig("manage_extensions_toolbar_iph_triggered",
                    Comparator(LESS_THAN, 1), /*window=*/360, /*storage=*/360);
    // Only show if the user hasn't already clicked the extension menu button.
    config->used =
        EventConfig("extensions_menu_button_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHExtensionsManageAppMenuFeature.name == feature->name) {
    // Allows an IPH to be shown after a user unpins the extensions menu to
    // inform them where it can be managed.
    // Constraints:
    // - Show at most once per year (360 days).
    // - Only show if the user hasn't already clicked open the Chrome app menu
    //   button on their own.
    // - session_rate is set to EQUAL, 0 to ensure we don't show this if another
    //   IPH was already shown in the same session.
    std::optional<FeatureConfig> config = FeatureConfig();
    config->valid = true;
    config->availability = kAlwaysAvailable;
    config->session_rate = Comparator(EQUAL, 0);
    config->trigger =
        EventConfig("manage_extensions_app_menu_iph_triggered",
                    Comparator(LESS_THAN, 1), /*window=*/360, /*storage=*/360);
    // Only show if the user hasn't already clicked the "Extensions" section in
    // the Chrome app menu.
    config->used =
        EventConfig("extensions_row_in_app_menu_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHAndroidTabDeclutter.name == feature->name) {
    // Allows an IPH for tab declutter for the tab switcher button:
    // * Only once per week.
    // * Up to 3 times per year.
    // * And only as long as the user has never manually accessed their
    //   archived tabs.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("android_tab_declutter_iph_triggered", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/7);
    config.event_configs.insert(
        EventConfig("android_tab_declutter_iph_triggered",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    config.used =
        EventConfig("android_tab_declutter_button_clicked",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHAndroidVerticalTabsPromoFeature.name == feature->name) {
    // A config that allows the Vertical Tabs promo IPH on Android tab strip:
    // * Only once per week.
    // * Up to 3 times per year.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("android_vertical_tabs_promo_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("android_vertical_tabs_promo_iph_triggered",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    config.used =
        EventConfig("android_vertical_tabs_promo_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHIncognitoIndicatorCloseAllWindows.name == feature->name) {
    // Allows an IPH to inform users they can close all Incognito windows:
    // - Only once per week.
    // - Up to 3 times per year.
    // - Only as long as the user has not manually clicked the Incognito
    // indicator in the last year.
    // - session_rate is set to EQUAL, 0 to ensure we don't show this if another
    //   IPH was already shown in the same session.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("incognito_indicator_close_all_windows_trigger",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("incognito_indicator_close_all_windows_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    config.used =
        EventConfig("incognito_indicator_close_all_windows_used",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHTabGroupSyncAppMenuFeature.name == feature->name) {
    // Allows an IPH telling the user they can find all their tab groups in
    // the "Tab groups" app menu entry:
    // * Only when no other session IPHs have been shown.
    // * At most once every 14 days, up to 2 times total.
    // * Only if the user has never opened the "Tab groups" app menu submenu.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("tab_group_sync_app_menu_iph_triggered",
                    Comparator(LESS_THAN, 2), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);
    config.event_configs.insert(
        EventConfig("tab_group_sync_app_menu_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/14,
                    /*storage=*/kMaxStoragePeriod));
    config.used = EventConfig("tab_group_sync_app_menu_opened",
                              Comparator(EQUAL, 0), /*window=*/kMaxWindowPeriod,
                              /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHTabGroupSyncOnStripFeature.name == feature->name) {
    // A config that allows the TabGroupSync IPH to be shown up to 3 times per
    // year.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("tab_group_sync_on_strip_iph_triggered",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("tab_groups_surface_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHTabGroupShareNoticeFeature.name == feature->name) {
    // Allows an IPH for showing the tab group share notice. This will only be
    // shown once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "tab_group_share_notice_iph_triggered", Comparator(LESS_THAN, 1),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("tab_group_share_notice_dismissed", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHTabGroupShareNotificationBubbleOnStripFeature.name == feature->name) {
    // A config to show IPH for TabGroupShare notification bubble when a shared
    // group is updated by a group member. This will only be shown the first
    // time the notification bubble is displayed.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger = EventConfig(
        "tab_group_share_notification_bubble_on_strip_iph_triggered",
        Comparator(LESS_THAN, 1), /*window=*/360, /*storage=*/360);
    config.used = EventConfig("tab_group_share_notification_bubble_clicked",
                              Comparator(EQUAL, 0), /*window=*/k10YearsInDays,
                              /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHTabGroupShareUpdateFeature.name == feature->name) {
    // Allows an IPH for showing the tab group share update explanation the
    // first time the activity bubble appears. This will only be shown once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "tab_group_share_update_iph_triggered", Comparator(LESS_THAN, 1),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHTabGroupShareVersionUpdateFeature.name == feature->name) {
    // Allows an IPH for showing that shared tab groups have been
    // re-enabled. This IPH can be shown up to 1 times total (10 year max
    // in place of unlimited window).
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("tab_group_share_version_update_iph_triggered",
                    Comparator(LESS_THAN, 1), /*window=*/k10YearsInDays,
                    /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHTabGroupCreationDialogSyncTextFeature.name == feature->name) {
    // A config that allows the sync text IPH on the TabGroupCreationDialog to
    // be shown up to 3 times total (10 year max in place of unlimited window).
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger = EventConfig(
        "tab_group_creation_dialog_sync_text_iph_triggered",
        Comparator(LESS_THAN, 3), /*window=*/3600, /*storage=*/3600);
    config.used =
        EventConfig("tab_group_creation_dialog_shown", Comparator(LESS_THAN, 3),
                    /*window=*/3600, /*storage=*/3600);
    return config;
  }

  if (kIPHAppRatingPromptFeature.name == feature->name) {
    // A config that allows the App Rating Prompt IPH to be shown only if
    // no other startup promos have been shown in the last 3 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Ensure no other startup promos were shown in the last 72 hours (3 days).
    config.trigger =
        EventConfig("android_startup_promo_shown", Comparator(EQUAL, 0),
                    /*window=*/3, /*storage=*/360);
    return config;
  }

  if (kIPHAppSpecificHistory.name == feature->name) {
    // A config that allows the AppSpecificHistory IPH to be shown once
    // a week, up to 3 times, unless the button is clicked at least once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("app_specific_history_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    config.event_configs.insert(EventConfig("app_specific_history_iph_trigger",
                                            Comparator(LESS_THAN, 1),
                                            /*window=*/7, /*storage=*/360));
    config.used =
        EventConfig("history_toolbar_search_menu_item_clicked",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHSiteControlsFeature.name == feature->name) {
    // A config that allows the site controls IPH to be shown at most once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("site_controls_iph_trigger", Comparator(LESS_THAN, 1),
                    /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("site_controls_menu_item_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHBottomToolbarTipFeature.name == feature->name) {
    // A config that allows the Bottom Toolbar IPH to be shown once
    // a week, up to 3 times, unless the user interacts with Bottom Toolbar
    // controls.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);

    config.trigger =
        EventConfig("bottom_toolbar_iph_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/360, /*storage=*/360);
    config.event_configs.insert(EventConfig("bottom_toolbar_iph_trigger",
                                            Comparator(LESS_THAN, 1),
                                            /*window=*/7, /*storage=*/360));
    config.used =
        EventConfig("bottom_toolbar_menu_triggered", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHCCTHistory.name == feature->name) {
    // A config that allows the CCTHistory IPH to be shown once
    // a week, up to 3 times, unless the button is clicked at least once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("cct_history_iph_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/360, /*storage=*/360);
    config.event_configs.insert(EventConfig("cct_history_iph_trigger",
                                            Comparator(LESS_THAN, 1),
                                            /*window=*/7, /*storage=*/360));
    config.used =
        EventConfig("cct_history_menu_item_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHCCTMinimized.name == feature->name) {
    // A config that allows the Custom Tab minimize button IPH to be shown once
    // a day, up to 3 times, unless the button is clicked at least once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("cct_minimized_iph_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/360, /*storage=*/360);
    config.event_configs.insert(EventConfig("cct_minimized_iph_trigger",
                                            Comparator(LESS_THAN, 1),
                                            /*window=*/1, /*storage=*/360));
    config.used =
        EventConfig("cct_minimize_button_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHDataSaverDetailFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("data_saver_detail_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/360);
    config.used =
        EventConfig("data_saver_overview_opened", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/360);
    config.event_configs.insert(EventConfig(
        "data_saved_page_load", Comparator(GREATER_THAN_OR_EQUAL, 10),
        /*window=*/90, /*storage=*/360));
    return config;
  }
  if (kIPHDataSaverPreviewFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("data_saver_preview_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/360);
    config.used = EventConfig("data_saver_preview_opened",
                              Comparator(LESS_THAN_OR_EQUAL, 1), /*window=*/90,
                              /*storage=*/360);
    return config;
  }
  if (kIPHPreviewsOmniboxUIFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("previews_verbose_iph_triggered_2",
                    Comparator(LESS_THAN, 2), /*window=*/90, /*storage=*/360);
    config.used =
        EventConfig("previews_verbose_status_opened", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("preview_page_load", Comparator(GREATER_THAN_OR_EQUAL, 1),
                    /*window=*/90, /*storage=*/360));
    return config;
  }
  if (kIPHDownloadHomeFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 14);
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("download_home_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/360);
    config.used = EventConfig("download_home_opened", Comparator(EQUAL, 0),
                              /*window=*/90, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("download_completed", Comparator(GREATER_THAN_OR_EQUAL, 1),
                    /*window=*/90, /*storage=*/360));
    config.snooze_params.snooze_interval = 7;
    config.snooze_params.max_limit = 3;
    return config;
  }
  if (kIPHDownloadIndicatorFeature.name == feature->name) {
    // A config that allows the DownloadIndicator IPH to be shown up to 2 times,
    // but only if download home hasn't been opened in the last 90 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("download_indicator_iph_trigger", Comparator(LESS_THAN, 2),
                    /*window=*/360, /*storage=*/360);
    config.used = EventConfig("download_home_opened", Comparator(EQUAL, 0),
                              /*window=*/90, /*storage=*/360);
    return config;
  }
  if (kIPHContextualPageActionsQuietVariantFeature.name == feature->name) {
    // A config that allows the contextual page action IPH to be shown:
    // * Once per day. 3 times max in 90 days
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("contextual_page_actions_quiet_variant_iph_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360);
    config.used =
        EventConfig("contextual_page_actions_quiet_variant_used",
                    Comparator(EQUAL, 0), /*window=*/90, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("contextual_page_actions_quiet_variant_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360));
    return config;
  }
  if (kIPHContextualPageActionsActionChipFeature.name == feature->name) {
    // A config that allows the Contextual Page Action Chip to be shown:
    // * 3 times per session.
    // * 5 times per day.
    // * 10 times per week.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 3);
    config.trigger =
        EventConfig("contextual_page_actions_action_chip_iph_trigger",
                    Comparator(LESS_THAN, 5), /*window=*/1, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("contextual_page_actions_action_chip_iph_trigger",
                    Comparator(LESS_THAN, 10), /*window=*/7, /*storage=*/360));
    return config;
  }
  if (kIPHAdaptiveButtonInTopToolbarCustomizationPageSummaryWebFeature.name ==
      feature->name) {
    // A config that allows the web page summary toolbar button IPH to be shown:
    // * Once per day. 3 times max in 90 days
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("adaptive_toolbar_page_summary_web_iph_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360);
    config.used =
        EventConfig("adaptive_toolbar_page_summary_web_used",
                    Comparator(EQUAL, 0), /*window=*/90, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_page_summary_web_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360));
    return config;
  }
  if (kIPHAdaptiveButtonInTopToolbarCustomizationPageSummaryPdfFeature.name ==
      feature->name) {
    // A config that allows the pdf page summary toolbar button IPH to be shown:
    // * Once per day. 3 times max in 90 days
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("adaptive_toolbar_page_summary_pdf_iph_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360);
    config.used =
        EventConfig("adaptive_toolbar_page_summary_pdf_used",
                    Comparator(EQUAL, 0), /*window=*/90, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_page_summary_pdf_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360));
    return config;
  }

  if (kIPHAdaptiveButtonPinGlicToolbarButtonFeature.name == feature->name) {
    // A config that defines when the Glic adaptive toolbar button should be
    // auto-pinned:
    // * If no other adaptive toolbar button has been used in the last 7 days.
    // * If the Glic button itself hasn't been used.
    // * Only once in its lifetime.
    // * Other IPHs do not impact triggering.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    config.trigger =
        EventConfig("adaptive_toolbar_glic_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("adaptive_toolbar_customization_glic_clicked",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_customization_new_tab_opened",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_customization_open_in_browser_opened",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_customization_share_opened",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_customization_voice_search_opened",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_customization_translate_opened",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_customization_read_aloud_clicked",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    config.event_configs.insert(
        EventConfig("adaptive_toolbar_customization_add_to_bookmarks_opened",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    return config;
  }
  if (kIPHMenuAddToGroup.name == feature->name) {
    // Allows an IPH for the main app menu 'Add to Group' entry:
    // * Only once per year.
    // * If the user has used chrome for more than 14 days.
    // * And only if the menu option hasn't been opened in that time.
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 14);
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("menu_add_to_group_iph_triggered", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.used = EventConfig("menu_add_to_group_clicked", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHMostVisitedTilesCustomizationPinFeature.name == feature->name) {
    // Allows an IPH for the MVT customization "Pin this shortcut" feature.
    // * Only once in its lifetime.
    // * (Per trigger logic) Only if the user has no Custom Tiles.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "most_visited_tiles_customization_pin_triggered", Comparator(EQUAL, 0),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used = EventConfig("most_visited_tiles_customization_pin_clicked",
                              Comparator(EQUAL, 0), /*window=*/k10YearsInDays,
                              /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHNtpFuseboxAnimationFeature.name == feature->name) {
    // A config for the NTP Fusebox animation that animates the (+) button and
    // cycles the search box hint text.
    // Triggers at most once per day and up to 5 times lifetime without
    // blocking, being blocked by, or impacting other IPH features.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.trigger =
        EventConfig("ntp_fusebox_animation_triggered", Comparator(LESS_THAN, 5),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.event_configs.insert(
        EventConfig("ntp_fusebox_animation_triggered", Comparator(EQUAL, 0),
                    /*window=*/1, /*storage=*/k10YearsInDays));
    config.used = EventConfig("ntp_fusebox_animation_used", kAlwaysTrue,
                              /*window=*/0, /*storage=*/0);
    return config;
  }

  if (kIPHNewTabPageThemeCustomizationFeature.name == feature->name) {
    // Allows an IPH for the theme customization entry point.
    // Once per 7 days, 3 times as maximum for lifetime.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "ntp_theme_customization_iph_triggered", Comparator(LESS_THAN, 3),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("ntp_theme_customization_iph_used", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);

    config.event_configs.insert(EventConfig(
        "ntp_theme_customization_iph_triggered", Comparator(LESS_THAN, 1),
        /*window=*/7, /*storage=*/k10YearsInDays));
    // Enrolled in `kClankNewTabPageThemeCustomizationPromosGroup` so that
    // showing either this 3-dot menu IPH or the NTP theme customization promo
    // Magic Stack card enforces a shared 7-day cooldown across both surfaces.
    config.groups.push_back(kClankNewTabPageThemeCustomizationPromosGroup.name);
    return config;
  }
  if (kIPHNewTabPageThemeCustomizationMagicStackFeature.name == feature->name) {
    // A config that allows the NTP theme customization promo Magic Stack card
    // to be shown:
    // * Up to 10 times over the user's lifetime (matching the Segmentation
    //   Platform's kSingleEphemeralCardMaxImpressions limit for this card).
    // * Without per-session IPH rate or blocking restrictions, as card ranking
    //   and session frequency are managed by the Magic Stack and Segmentation
    //   Platform.
    // * Only when neither this Magic Stack card nor the 3-dot menu NTP theme
    //   customization IPH has been triggered in the last 7 days (enforced via
    //   `kClankNewTabPageThemeCustomizationPromosGroup`).
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    config.trigger =
        EventConfig("ntp_theme_customization_magic_stack_triggered",
                    Comparator(LESS_THAN, 10),
                    /*window=*/k10YearsInDays,
                    /*storage=*/k10YearsInDays);
    // Whether the user has already customized their NTP theme
    // (`has_customized_ntp_background`) or interacted with the promo card
    // (`kNtpThemePromoInteractedPref`) is tracked and enforced directly by the
    // Segmentation Platform in `NtpThemePromo::ComputeCardResult`, so the FET
    // `used` precondition is always satisfied (`kAlwaysTrue` with window 0).
    config.used =
        EventConfig("ntp_theme_customization_magic_stack_used", kAlwaysTrue,
                    /*window=*/0, /*storage=*/k10YearsInDays);
    config.groups.push_back(kClankNewTabPageThemeCustomizationPromosGroup.name);

    return config;
  }
  if (kIPHPageSummaryWebMenuFeature.name == feature->name) {
    // A config that allows the web page summary menu item IPH to be shown:
    // * Once per day. 3 times max in 90 days
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("menu_item_page_summary_web_iph_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360);
    config.used =
        EventConfig("menu_item_page_summary_web_used", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("menu_item_page_summary_web_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360));
    return config;
  }
  if (kIPHPageSummaryPdfMenuFeature.name == feature->name) {
    // A config that allows the pdf page summary menu item IPH to be shown:
    // * Once per day. 3 times max in 90 days
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("menu_item_page_summary_pdf_iph_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/360);
    config.used =
        EventConfig("menu_item_page_summary_pdf_used", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("menu_item_page_summary_pdf_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360));
    return config;
  }

  // A generic feature that always returns true.
  if (kIPHGenericAlwaysTriggerHelpUiFeature.name == feature->name) {
    return CreateAlwaysTriggerConfig(feature);
  }

  if (kIPHGlicPromoAndroidFeature.name == feature->name) {
    // A config that allows the GLIC promo IPH to be shown.
    // * Only once in its lifetime.
    // * Only as long as the user hasn't opened the glic feature on Android.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("glic_promo_android_iph_trigger", Comparator(LESS_THAN, 1),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("glic_android_used", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHLowUserEngagementDetectorFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 14);
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    config.trigger = EventConfig("low_user_engagement_detector_trigger",
                                 kAlwaysTrue, 90, 90);
    config.used =
        EventConfig("low_user_engagement_detector_used", kAlwaysTrue, 90, 90);
    config.event_configs.insert(EventConfig("foreground_session_destroyed",
                                            Comparator(LESS_THAN_OR_EQUAL, 3),
                                            /*window=*/14, /*storage=*/14));
    return config;
  }

  if (kIPHFeedHeaderMenuFeature.name == feature->name) {
    // A config that allows the feed header menu IPH to be shown only once when
    // the user starts using a version of the feed that uploads click and view
    // actions.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;

    config.session_rate = kNoRestrictions;
    SessionRateImpact session_rate_impact;
    session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.session_rate_impact = session_rate_impact;

    // Keep the IPH trigger event for 10 years, which is a relatively long time
    // period that we could consider as being "forever".
    config.trigger =
        EventConfig("iph_feed_header_menu_triggered", Comparator(LESS_THAN, 1),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    // Set a dummy config for the used event to be consistent with the other
    // IPH configurations. The used event is never recorded by the feature code
    // because the trigger event is already reported the first time the feed is
    // being used, which corresponds to a used event.
    config.used =
        EventConfig("iph_feed_header_menu_used", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHFeedSwipeRefresh.name == feature->name) {
    // A config that allows the feed swipe refresh message IPH to be shown:
    // * Once per 15 days
    // * Up to 2 times but only if unused in the last 15 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("feed_swipe_refresh_iph_trigger", Comparator(LESS_THAN, 2),
                    /*window=*/90, /*storage=*/90);
    config.used = EventConfig("feed_swipe_refresh_shown", Comparator(EQUAL, 0),
                              /*window=*/90, /*storage=*/90);
    config.event_configs.insert(EventConfig("feed_swipe_refresh_iph_trigger",
                                            Comparator(EQUAL, 0), /*window=*/15,
                                            /*storage=*/90));
    return config;
  }
  if (kIPHShoppingListMenuItemFeature.name == feature->name) {
    // Allows a shopping list menu item IPH to be displayed at most:
    // * Once per week.
    // * Up to 3 times per year.
    // * And only as long as the user has never initiated price tracking from
    // the menu or the toolbar button.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 1);
    config.trigger =
        EventConfig("shopping_list_menu_item_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/7);
    config.event_configs.insert(
        EventConfig("shopping_list_menu_item_iph_triggered",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    config.event_configs.insert(
        EventConfig("shopping_list_track_price_from_toolbar",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360));
    config.used =
        EventConfig("shopping_list_track_price_from_menu", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHTabGroupsDragAndDropFeature.name == feature->name) {
    // IPH for drag & drop promo in the Tab Switcher.
    // * Drag & drop has not been used previously in the last 360 days.
    // * Iff IPH has been shown 0 times in 30 days AND less than 2 times in 90
    // days window.
    // * Once per session.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("iph_tabgroups_drag_and_drop", Comparator(EQUAL, 0),
                    /*window=*/30, /*storage=*/360);
    config.event_configs.insert(EventConfig("iph_tabgroups_drag_and_drop",
                                            Comparator(LESS_THAN, 2),
                                            /*window=*/90, /*storage=*/360));
    config.used =
        EventConfig("tab_drag_and_drop_to_group", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHTabGroupsRemoteGroupFeature.name == feature->name) {
    // Allows an IPH for highlighting a remote tab group when:
    // * Only once per day.
    // * Up to 3 times per year.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("tab_groups_remote_group_triggered", Comparator(EQUAL, 0),
                    /*window=*/1, /*storage=*/1);
    config.event_configs.insert(EventConfig("tab_groups_remote_group_triggered",
                                            Comparator(LESS_THAN, 3),
                                            /*window=*/360,
                                            /*storage=*/360));
    return config;
  }
  if (kIPHTabGroupsSurfaceFeature.name == feature->name) {
    // Allows an IPH for the tab groups surface through hub toolbar when:
    // * Only once per week.
    // * Up to 3 times per year.
    // * And only as long as the user has never manually opened the tab groups
    // surface from the hub toolbar.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("tab_groups_surface_triggered", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/7);
    config.event_configs.insert(EventConfig("tab_groups_surface_triggered",
                                            Comparator(LESS_THAN, 3),
                                            /*window=*/360, /*storage=*/360));
    config.used =
        EventConfig("tab_groups_surface_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHTabGroupsSurfaceOnHideFeature.name == feature->name) {
    // Allows an IPH for the tab groups surface when hiding a tab group when:
    // * Only once per year.
    // * And only as long as the user has never manually opened the tab groups
    // surface from the hub toolbar.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("tab_groups_surface_on_hide_triggered",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("tab_groups_surface_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHTabSwitcherAddToGroup.name == feature->name) {
    // Allows an IPH for the 'Add to Group' 3-dot menu entry:
    // * Only once per year.
    // * If the user has used chrome for more than 14 days.
    // * And only if the menu option hasn't been opened in that time.
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 14);
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("tab_switcher_add_to_group_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("tab_switcher_add_to_group_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }
  if (kIPHTabPickerSelectTabsFeature.name == feature->name) {
    // Shows an educational callout inside the Tab Picker prompting first-time
    // users to select one or more tabs to attach to their query (after a 7-day
    // availability delay, at most 3 times in its lifetime, with a 7-day
    // cooldown between impressions).
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 7);
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig("tab_picker_select_tabs_iph_triggered",
                                 Comparator(LESS_THAN, 3), kMaxStoragePeriod,
                                 kMaxStoragePeriod);
    config.event_configs.insert(EventConfig(
        "tab_picker_select_tabs_iph_triggered", Comparator(EQUAL, 0),
        /*window=*/7, /*storage=*/kMaxStoragePeriod));
    config.used =
        EventConfig("fusebox_tab_picker_tab_attached", Comparator(EQUAL, 0),
                    kMaxStoragePeriod, kMaxStoragePeriod);
    return config;
  }
  if (kIPHTabSwitcherButtonFeature.name == feature->name) {
    // Adjusted to be less spammy for users that may know what the tab switcher
    // is. Show after 14 days of Chrome being installed, once every 90 days,
    // unless the user has used the tab switcher button in the last year.
    // Hopefully a year will be long enough that infrequent users of a given
    // Chrome channel should almost never see it.
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 14);
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("tab_switcher_iph_triggered", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/90);
    config.used =
        EventConfig("tab_switcher_button_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.snooze_params.snooze_interval = 7;
    config.snooze_params.max_limit = 3;
    return config;
  }
  if (kIPHTabSwitcherButtonSwitchIncognitoFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("tab_switcher_switch_incognito_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/90, /*storage=*/90);
    config.used =
        EventConfig("tab_switcher_button_long_clicked", Comparator(EQUAL, 0),
                    /*window=*/14, /*storage=*/90);
    config.snooze_params.snooze_interval = 7;
    config.snooze_params.max_limit = 3;
    return config;
  }


  if (kIPHSharedHighlightingReceiverFeature.name == feature->name) {
    // A config that allows the shared highlighting message IPH to be shown
    // when a user receives a highlight:
    // * Once per 7 days
    // * Up to 5 times but only if unused in the last 7 days.
    // * Used fewer than 2 times

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("iph_shared_highlighting_receiver_trigger",
                    Comparator(LESS_THAN, 5), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("iph_shared_highlighting_used", Comparator(LESS_THAN, 2),
                    /*window=*/360, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("iph_shared_highlighting_receiver_trigger",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    return config;
  }

  if (kIPHSharingHubWebnotesStylizeFeature.name == feature->name) {
    // A config that allows the Webnotes Stylize IPH to be shown up to 6 times,
    // but only if the feature home hasn't been used in the last 360 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("sharing_hub_webnotes_stylize_iph_trigger",
                    Comparator(LESS_THAN, 6), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("sharing_hub_webnotes_stylize_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHAutoDarkOptOutFeature.name == feature->name) {
    // A config that allows the auto dark dialog to be shown when a user
    // disables the feature for a site in the app menu when:
    // * They have not yet opened auto dark settings.
    // * The dialog has been shown 0 times before.
    // * They have done so at least 3 times.
    // TODO(crbug.com/40198496): Update this config from test values; Will
    // likely depend on giving feedback instead of opening settings, since the
    // primary purpose  of the dialog has changed.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.used = EventConfig("auto_dark_settings_opened", Comparator(EQUAL, 0),
                              /*window=*/90, /*storage=*/90);
    config.trigger =
        EventConfig("auto_dark_opt_out_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/90, /*storage=*/90);
    config.event_configs.insert(EventConfig(
        "auto_dark_disabled_in_app_menu", Comparator(GREATER_THAN_OR_EQUAL, 3),
        /*window=*/90, /*storage=*/90));
    return config;
  }

  if (kIPHAutoDarkUserEducationMessageFeature.name == feature->name) {
    // A config that allows the auto dark message to be shown:
    // * Until the user opens auto dark settings
    // * 2 times per week
    // * Up to 6 times (3 weeks)
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.used = EventConfig("auto_dark_settings_opened", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    config.trigger =
        EventConfig("auto_dark_user_education_message_trigger",
                    Comparator(LESS_THAN, 2), /*window=*/7, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("auto_dark_user_education_message_trigger",
                    Comparator(LESS_THAN, 6), /*window=*/360, /*storage=*/360));
    return config;
  }

  if (kIPHAutoDarkUserEducationMessageOptInFeature.name == feature->name) {
    // A config that allows the auto dark message to be shown:
    // * Until the user opens auto dark settings
    // * 2 times per week
    // * Up to 6 times (3 weeks)
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.used = EventConfig("auto_dark_settings_opened", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    config.trigger =
        EventConfig("auto_dark_user_education_message_opt_in_trigger",
                    Comparator(LESS_THAN, 2), /*window=*/7, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("auto_dark_user_education_message_opt_in_trigger",
                    Comparator(LESS_THAN, 6), /*window=*/360, /*storage=*/360));
    return config;
  }

  if (kIPHBookmarkBarVisibilityFeature.name == feature->name) {
    // Allows an IPH telling the user they can show the Bookmark Bar on Android:
    // * Only when no other session IPHs have been shown.
    // * At most once per 7 days.
    // * If the user has not opened the appearance settings page in the last
    //   360 days.
    // * Up to 3 times total (over 10 years).
    IPHBookmarkBarVisibilityVariant variant =
        kIPHBookmarkBarVisibilityVariantParam.Get();
    bool is_tracking_only =
        (variant == IPHBookmarkBarVisibilityVariant::kMediumTrackingOnly ||
         variant == IPHBookmarkBarVisibilityVariant::kHighTrackingOnly);
    std::string trigger_event =
        is_tracking_only ? "bookmark_bar_visibility_iph_triggered_tracking_only"
                         : "bookmark_bar_visibility_iph_triggered";
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(trigger_event, Comparator(EQUAL, 0),
                                 /*window=*/7, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig("settings_appearance_opened", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.event_configs.insert(EventConfig(
        trigger_event, Comparator(LESS_THAN, 3), /*window=*/kMaxWindowPeriod,
        /*storage=*/kMaxStoragePeriod));
    config.tracking_only = is_tracking_only;
    return config;
  }

  if (kIPHInstanceSwitcherFeature.name == feature->name) {
    // A config that allows the 'Manage windows' text bubble IPH to be shown
    // only once when the user starts using the multi-instance feature by
    // opening more than one window.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("instance_switcher_iph_trigger", Comparator(LESS_THAN, 1),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("instance_switcher_used", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHRecentTabsFeature.name == feature->name) {
    // A config that allows the 'Recent tabs' text bubble IPH to be shown
    // only once to inform users about the recently closed tabs/windows.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("recent_tabs_iph_trigger", Comparator(LESS_THAN, 1),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used = EventConfig("recent_tabs_used_with_closed_windows",
                              Comparator(EQUAL, 0), /*window=*/k10YearsInDays,
                              /*storage=*/k10YearsInDays);
    return config;
  }

  if (kIPHReadLaterAppMenuBookmarkThisPageFeature.name == feature->name) {
    // A config that allows the reading list IPH bubble to prompt the user to
    // bookmark this page.
    // This will only occur once every 60 days.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("read_later_app_menu_bookmark_this_page_iph_trigger",
                    Comparator(EQUAL, 0), /*window=*/60, /*storage=*/60);
    config.used =
        EventConfig("app_menu_bookmark_star_icon_pressed", Comparator(EQUAL, 0),
                    /*window=*/60, /*storage=*/60);

    return config;
  }

  if (kIPHReadLaterAppMenuBookmarksFeature.name == feature->name) {
    // A config that allows the reading list IPH bubble to promopt the user to
    // open the reading list.
    // This will only occur once every 60 days.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("read_later_app_menu_bookmarks_iph_trigger",
                    Comparator(EQUAL, 0), /*window=*/60, /*storage=*/60);
    config.used =
        EventConfig("read_later_bookmark_folder_opened", Comparator(EQUAL, 0),
                    /*window=*/60, /*storage=*/60);
    config.event_configs.insert(EventConfig(
        "read_later_article_saved", Comparator(GREATER_THAN_OR_EQUAL, 1),
        /*window=*/60, /*storage=*/60));
    return config;
  }

  if (kIPHRequestDesktopSiteDefaultOnFeature.name == feature->name) {
    // A config that allows the RDS default-on message to be shown:
    // * If the user has never accepted the message.
    // * The message can show twice, but only once in a week.
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN, 1);
    config.session_rate = Comparator(LESS_THAN, 1);
    config.used =
        EventConfig("desktop_site_default_on_primary_action",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    config.trigger = EventConfig("request_desktop_site_default_on_iph_trigger",
                                 Comparator(LESS_THAN_OR_EQUAL, 1),
                                 /*window=*/360, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("request_desktop_site_default_on_iph_trigger",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    return config;
  }

  if (kIPHRequestDesktopSiteExceptionsGenericFeature.name == feature->name) {
    // A config that allows the RDS site-level setting IPH to be shown to
    // tablet users. This will be triggered a maximum of 2 times (once per
    // 2 weeks), and if the user has not used the app menu to create a desktop
    // site exception in a span of a year.
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 2);
    config.session_rate = Comparator(LESS_THAN, 1);
    config.used =
        EventConfig("app_menu_desktop_site_exception_added",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    config.trigger =
        EventConfig("request_desktop_site_exceptions_generic_iph_trigger",
                    Comparator(LESS_THAN, 2), /*window=*/720, /*storage=*/720);
    config.event_configs.insert(
        EventConfig("request_desktop_site_exceptions_generic_iph_trigger",
                    Comparator(EQUAL, 0), /*window=*/14, /*storage=*/14));
    return config;
  }

  if (kIPHPageZoomFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig("page_zoom_iph_trigger", Comparator(EQUAL, 0),
                                 /*window=*/1440, /*storage=*/1440);
    config.used = EventConfig("page_zoom_opened", Comparator(EQUAL, 0),
                              /*window=*/1440, /*storage=*/1440);
    return config;
  }

  if (kIPHPdfPageDownloadFeature.name == feature->name) {
    // A config that allows the pdf page download IPH to be shown to users.
    // This will be triggered a maximum of 3 times (once per 2 weeks) with pdf
    // opened, and if the user has not used the app menu to download pdf in a
    // span of a year.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.used =
        EventConfig("app_menu_pdf_page_downloaded", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.trigger =
        EventConfig("pdf_page_download_iph_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/360, /*storage=*/360);
    config.event_configs.insert(EventConfig("pdf_page_download_iph_trigger",
                                            Comparator(EQUAL, 0), /*window=*/14,
                                            /*storage=*/14));
    return config;
  }

  if (kIPHRestoreTabsOnFREFeature.name == feature->name) {
    // A config that allows the restore tabs on FRE promo to be shown:
    // * If the user has gone through the FRE workflow.
    // * If the promo has never been accepted.
    // * Once per week if continually dismissed for a max of 2 weeks.
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(LESS_THAN_OR_EQUAL, 14);
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("restore_tabs_promo_trigger", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/14);
    config.used = EventConfig("restore_tabs_promo_used", Comparator(EQUAL, 0),
                              /*window=*/14, /*storage=*/14);
    config.event_configs.insert(EventConfig(
        "restore_tabs_on_first_run_show_promo",
        Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/14, /*storage=*/14));
    return config;
  }

  if (kIPHRequestDesktopSiteWindowSettingFeature.name == feature->name) {
    // A config that allows the RDS window setting IPH to be shown at most once
    // in 3 years per device.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.used =
        EventConfig("request_desktop_site_window_setting_iph_shown",
                    Comparator(EQUAL, 0), /*window=*/1080, /*storage=*/1080);
    config.trigger =
        EventConfig("request_desktop_site_window_setting_iph_trigger",
                    Comparator(EQUAL, 0), /*window=*/1080, /*storage=*/1080);
    return config;
  }

  if (kIPHReadAloudExpandedPlayerFeature.name == feature->name) {
    // Show tooltip at most 3 times, once a day, but stop if user saw
    // expanded player.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.used =
        EventConfig("read_aloud_expanded_player_shown", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.trigger =
        EventConfig("read_aloud_expanded_player_shown_iph_trigger",
                    Comparator(EQUAL, 0), /*window=*/1, /*storage=*/1);
    config.event_configs.insert(
        EventConfig("read_aloud_expanded_player_shown_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    return config;
  }

  if (kIPHReadAloudPlaybackModeFeature.name == feature->name) {
    // Show tooltip at most 3 times, once a day, but stop if user hit
    // playback mode.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.used =
        EventConfig("read_aloud_playback_mode_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    config.trigger =
        EventConfig("read_aloud_playback_mode_iph_trigger",
                    Comparator(EQUAL, 0), /*window=*/1, /*storage=*/1);
    config.event_configs.insert(
        EventConfig("read_aloud_playback_mode_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    return config;
  }

  if (kIPHAutofillDisabledVirtualCardSuggestionFeature.name == feature->name) {
    // A config that allows the virtual card disabled suggestion IPH to be shown
    // when it has been shown less than three times in last 90 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.trigger =
        EventConfig("autofill_disabled_virtual_card_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360);

    // This promo blocks specific promos in the same session.
    config.session_rate_impact.type = SessionRateImpact::Type::EXPLICIT;
    config.session_rate_impact.affected_features.emplace();
    config.session_rate_impact.affected_features->push_back(
        "IPH_AutofillVirtualCardSuggestion");

    return config;
  }

  if (kIPHDefaultBrowserPromoMagicStackFeature.name == feature->name) {
    // Allows the default browser promo Magic Stack card to be shown:
    // * Up to 3 times total.
    // * Without per-session IPH rate or blocking limits. Magic Stack handles
    //   card ranking and session frequency separately.
    // * Only when no default browser promo in the shared group was triggered
    //   in the last 7 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    config.trigger = EventConfig(
        "default_browser_promo_magic_stack_trigger", Comparator(LESS_THAN, 3),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.groups.push_back(kClankDefaultBrowserPromosGroup.name);

    return config;
  }

  if (kIPHDefaultBrowserPromoMessagesFeature.name == feature->name) {
    // A config that allows the default browser promo messages to be shown:
    // * Up to 2 times
    // * Neither Magic Stack, Messages, nor the settings card has been triggered
    // in the last 7 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "default_browser_promo_messages_trigger", Comparator(LESS_THAN, 2),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("default_browser_promo_messages_used", kAlwaysTrue, 90, 90);
    config.event_configs.insert(EventConfig(
        "default_browser_promo_messages_dismissed", Comparator(EQUAL, 0),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays));
    config.groups.push_back(kClankDefaultBrowserPromosGroup.name);
    return config;
  }

  if (kIPHDefaultBrowserPromoSettingCardFeature.name == feature->name) {
    // A config that allows the default browser promo setting card to be shown:
    // * Up to 4 times
    // * Neither Magic Stack, Messages, nor the settings card has been triggered
    // in the last 7 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "default_browser_promo_setting_card_trigger", Comparator(LESS_THAN, 4),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used = EventConfig("default_browser_promo_setting_card_used",
                              kAlwaysTrue, 90, 90);
    config.event_configs.insert(EventConfig(
        "default_browser_promo_setting_card_dismissed", Comparator(EQUAL, 0),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays));
    config.groups.push_back(kClankDefaultBrowserPromosGroup.name);

    return config;
  }

  if (kIPHAutofillCardInfoRetrievalSuggestionFeature.name == feature->name) {
    // A config that allows the card info retrieval suggestion IPH to be shown
    // when it has been shown less than three times in last 90 days and only
    // once per session. IPH will not be shown once user has selected the
    // suggestion.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("autofill_card_info_retrieval_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360);
    config.used =
        EventConfig("autofill_card_info_retrieval_suggestion_accepted",
                    Comparator(EQUAL, 0), /*window=*/90, /*storage=*/360);

    // This promo blocks specific promos in the same session.
    config.session_rate_impact.type = SessionRateImpact::Type::EXPLICIT;
    config.session_rate_impact.affected_features.emplace();
    config.session_rate_impact.affected_features->push_back(
        "IPH_AutofillVirtualCardSuggestion");

    return config;
  }
  if (kIPHTabSwitcherXR.name == feature->name) {
    // A config that allows the XR tab switcher IPH to be shown at most 3 times.
    // IPH will not be shown is user has clicked on it, otherwise it will be
    // snoozed for one day.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.trigger =
        EventConfig("tab_switcher_xr_iph_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig("tab_switcher_xr_iph_used", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.snooze_params.snooze_interval = 1;
    config.snooze_params.max_limit = 3;

    return config;
  }
  if (kIPHTabTearingXR.name == feature->name) {
    // A config that allows XR tab tearing IPH to be shown
    // at most 3 times. IPH will not be shown is user has clicked on it,
    // otherwise it will be snoozed for one day.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.trigger =
        EventConfig("tab_tearing_xr_iph_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig("tab_tearing_xr_iph_used", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.snooze_params.snooze_interval = 1;
    config.snooze_params.max_limit = 3;

    return config;
  }
  if (kIPHAutofillEnableLoyaltyCardsFeature.name == feature->name) {
    // A config that allows autofill loyalty card IPH to be shown
    // only one time when the user first encounter the feature.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.session_rate_impact.type = SessionRateImpact::Type::ALL;
    config.trigger =
        EventConfig("keyboard_accessory_loyalty_cards_iph_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);
    config.used = EventConfig("keyboard_accessory_loyalty_cards_autofilled",
                              Comparator(EQUAL, 0), /*window=*/kMaxWindowPeriod,
                              /*storage=*/kMaxStoragePeriod);

    return config;
  }
  if (kIPHTouchToSearchCalloutFeature.name == feature->name) {
    // A config that allows the touch to search IPH to be shown:
    // * Once per week.
    // * Up to two times per year.
    // * Only as long as the user has never expanded the panel.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("touch_to_search_expansion_trigger", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/7);
    config.event_configs.insert(EventConfig("touch_to_search_expansion_trigger",
                                            Comparator(LESS_THAN, 2),
                                            /*window=*/360,
                                            /*storage=*/360));
    config.used =
        EventConfig("touch_to_search_expansion_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHReaderModeDistillInAppFeature.name == feature->name) {
    // A config which allows the reader mode IPH to be shown:
    // * Once per week.
    // * Three times per year.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.blocked_by.type = BlockedBy::Type::NONE;

    // Show max of one time per week.
    config.trigger =
        EventConfig("reader_mode_distill_in_app_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/7);
    // Show max of three times per year.
    config.event_configs.insert(
        EventConfig("reader_mode_distill_in_app_iph_triggered",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    return config;
  }

  if (kIPHThreeDotMenuBackButton.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability =
        Comparator(GREATER_THAN_OR_EQUAL,
                   4);  // Available after greater than three days
    config.session_rate = Comparator(
        EQUAL, 0);  // Only shows when no other IPH has been shown this session

    // Only show the IPH no more than 2 times per year
    config.trigger =
        EventConfig("three_dot_menu_back_button_trigger",
                    Comparator(LESS_THAN, 2), /*window=*/360, /*storage=*/360);

    // The IPH will only be shown if the back button has not been used in the
    // last 360 days.
    config.used =
        EventConfig("three_dot_menu_back_button_clicked", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHGestureUserEducation.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(
        GREATER_THAN_OR_EQUAL, 4);  // Available after greater than 3 days.
    config.session_rate = Comparator(
        EQUAL, 0);  // Only shows when no other IPH has been shown this session

    // Only show the IPH once per year
    config.trigger =
        EventConfig("gesture_user_education_trigger", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    // The IPH will only be shown if the back swipe has been used less than two
    // times in the last 360 days.
    config.used =
        EventConfig("swipe_on_left_edge_for_navigation_used",
                    Comparator(LESS_THAN, 2), /*window=*/360, /*storage=*/360);
    return config;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // These are enabled on both Desktop and Desktop Android. However, these
  // features are auto-configured dynamically by the Feature Engagement service
  // on Desktop (see
  // components/feature_engagement/browser/user_data/feature_engagement_tracker.h).
  // Manual configuration is explicitly bypassed on Desktop (and only done here
  // on Android) to prevent test failures in
  // BrowserUserEducationServiceTest.PreventNewHardCodedConfigurations. This
  // block is scoped strictly to Android where auto-configuration is not
  // supported by the Feature Engagement tracker.
  if (kIPHExtensionsPinnedByDefaultFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("extensions_pinned_by_default_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig("extensions_pinned_by_default_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHExtensionsManageSiteAccessTutorial.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    // Installing an extension on Desktop Android can show a post-install IPH
    // (e.g. `kIPHExtensionsManageToolbarFeature` or
    // `kIPHExtensionsPinnedByDefaultFeature`) in the same session; allow `< 2`
    // so this promo can still trigger when the user navigates to a site to try
    // the extension.
    config.session_rate = Comparator(LESS_THAN, 2);
    config.trigger =
        EventConfig("extensions_manage_site_access_tutorial_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/k10YearsInDays,
                    /*storage=*/k10YearsInDays);
    config.used = EventConfig(events::kExtensionsManageSiteAccessUsed,
                              Comparator(EQUAL, 0), /*window=*/k10YearsInDays,
                              /*storage=*/k10YearsInDays);
    return config;
  }
#endif

  if (kIPH_AndroidTipsOptInPromo.name == feature->name) {
    // Allows the Android Tips Notifications opt-in bottom sheet promo to be
    // shown at most once every 7 days and up to 3 times over 360 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger =
        EventConfig("android_tips_opt_in_promo_triggered", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("android_tips_opt_in_promo_triggered",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    config.used =
        EventConfig("android_tips_opt_in_promo_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPH_AppLanguagePromo.name == feature->name) {
    // Allows the App Language prompt to be shown at most once every 7 days and
    // up to 3 times over 360 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger =
        EventConfig("app_language_promo_triggered", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/360);
    config.event_configs.insert(EventConfig("app_language_promo_triggered",
                                            Comparator(LESS_THAN, 3),
                                            /*window=*/360, /*storage=*/360));
    config.used = EventConfig("app_language_promo_used", Comparator(EQUAL, 0),
                              /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPH_ArchivedTabsAutoDeletePromo.name == feature->name) {
    // Allows the Archived Tabs auto-delete decision bottom sheet promo to be
    // shown at most once every 7 days and up to 3 times over 360 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger =
        EventConfig("archived_tabs_auto_delete_promo_triggered",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("archived_tabs_auto_delete_promo_triggered",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360));
    config.used =
        EventConfig("archived_tabs_auto_delete_promo_used",
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPH_FullscreenSigninPromo.name == feature->name) {
    // Allows the fullscreen sign-in (re-FRE) promo to be shown at most once
    // every 7 days and up to 3 times over 360 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger =
        EventConfig("fullscreen_signin_promo_triggered", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/360);
    config.event_configs.insert(EventConfig("fullscreen_signin_promo_triggered",
                                            Comparator(LESS_THAN, 3),
                                            /*window=*/360,
                                            /*storage=*/360));
    config.used =
        EventConfig("fullscreen_signin_promo_used", Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPH_NotificationPermissionPromo.name == feature->name) {
    // Regulatory OS notification permission prompt that always triggers when
    // requested and contributes to interruptive cooldown group blocking.
    FeatureConfig config = CreateAlwaysTriggerConfig(feature);
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    return config;
  }

  if (kIPH_SearchEngineChoicePromo.name == feature->name) {
    // Regulatory search engine choice dialog that always triggers when
    // requested and contributes to interruptive cooldown group blocking.
    FeatureConfig config = CreateAlwaysTriggerConfig(feature);
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    return config;
  }

// CONFIGURATION_ANDROID_END
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_FUCHSIA)

  if (kIPHAutofillCreditCardBenefitFeature.name == feature->name) {
    // The credit card benefit IPH appears up to three times over 10 years and
    // only once per session. Dismissing it stops it from showing again.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("autofill_credit_card_benefit_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360);
    config.used = EventConfig("autofill_credit_card_benefit_iph_accepted",
                              Comparator(EQUAL, 0), /*window=*/kMaxWindowPeriod,
                              /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHAutofillExternalAccountProfileSuggestionFeature.name ==
      feature->name) {
    // Externally created account profile suggestion IPH is shown:
    // * once for an installation, 10-year window is used as the maximum
    // * if such a suggestion was not already accepted
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("autofill_external_account_profile_suggestion_iph_trigger",
                    Comparator(EQUAL, 0), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig("autofill_external_account_profile_suggestion_accepted",
                    Comparator(EQUAL, 0), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);

    return config;
  }

  if (kIPHAutofillVirtualCardSuggestionFeature.name == feature->name) {
    // A config that allows the virtual card credit card suggestion IPH to be
    // shown when:
    // * it has been shown less than three times in last 90 days;
    // * the virtual card suggestion has been selected less than twice in last
    // 90 days.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("autofill_virtual_card_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360);
    config.used =
        EventConfig("autofill_virtual_card_suggestion_accepted",
                    Comparator(LESS_THAN, 2), /*window=*/90, /*storage=*/360);

#if BUILDFLAG(IS_ANDROID)
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
#endif  // BUILDFLAG(IS_ANDROID)

    return config;
  }

  if (kIPHAutofillVirtualCardCVCSuggestionFeature.name == feature->name) {
    // A config that allows the virtual card CVC suggestion IPH to be
    // shown when:
    // * it has been shown less than three times in last 90 days;
    // * the virtual card CVC suggestion has been selected less than twice in
    // last 90 days.

    FeatureConfig config;
    config.valid = true;
#if BUILDFLAG(IS_ANDROID)
    config.session_rate = Comparator(EQUAL, 0);
#else
    // On desktop, toasts should always be available.
    config.availability = kAlwaysAvailable;
#endif
    config.trigger =
        EventConfig("autofill_virtual_card_cvc_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/90, /*storage=*/360);
    config.used =
        EventConfig("autofill_virtual_card_cvc_suggestion_accepted",
                    Comparator(LESS_THAN, 2), /*window=*/90, /*storage=*/360);

    // This promo blocks specific promos in the same session.
    config.session_rate_impact.type = SessionRateImpact::Type::EXPLICIT;
    config.session_rate_impact.affected_features.emplace();
    config.session_rate_impact.affected_features->push_back(
        "IPH_AutofillVirtualCardSuggestion");

    return config;
  }

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_LINUX) ||
  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) ||
  // BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(IS_IOS)
  if (kIPHiOSLensOverlayEntrypointTipFeature.name == feature->name) {
    // A config that allows the Lens overlay IPH to be shown to users. This will
    // be triggered a maximum of 2 times (once per week), and if the user has
    // not used lens overlay.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;

    constexpr char kLensOverlayFeatureTriggerEvent[] =
        "lens_overlay_feature_trigger";

    config.trigger =
        EventConfig(kLensOverlayFeatureTriggerEvent, Comparator(LESS_THAN, 2),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);

    config.event_configs.emplace(kLensOverlayFeatureTriggerEvent,
                                 Comparator(EQUAL, 0), 7, 7);

    config.used =
        EventConfig(events::kLensOverlayEntrypointUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);

    return config;
  }
  if (kIPHiOSLensOverlayEscapeHatchTipFeature.name == feature->name) {
    // A config that allows the Lens overlay escape hatch IPH to be shown to
    // users. This will be triggered a maximum of 2 times.
    std::optional<FeatureConfig> config = FeatureConfig();
    config->valid = true;
    config->availability = kAlwaysAvailable;
    config->session_rate = Comparator(LESS_THAN, 1);

    constexpr char kLensOverlayEscapeHatchFeatureTriggerEvent[] =
        "lens_overlay_escape_hatch_feature_trigger";

    config->trigger =
        EventConfig(kLensOverlayEscapeHatchFeatureTriggerEvent,
                    Comparator(LESS_THAN, 2), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);

    return config;
  }

  if (kIPHiOSReaderModeOptionsFeature.name == feature->name) {
    // A config that shows the IPH on the Reading mode entrypoint in the
    // omnibox. Aligns with the contextual panel IPH entrypoint defaults, ie.
    // shows the IPH 3 times every 6 months (max 1 per day), for a maximum of 6
    // times lifetime. Stops showing the IPH if Reading Mode options
    // configuration is used.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.used =
        EventConfig(events::kIOSIPHReaderModeOptionsUsed,
                    Comparator(LESS_THAN, 1), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);
    config.trigger = EventConfig(events::kIOSIPHReaderModeOptionsTriggered,
                                 Comparator(LESS_THAN, 3), /*window=*/182,
                                 /*storage=*/kMaxStoragePeriod);
    config.event_configs.insert(EventConfig(
        events::kIOSIPHReaderModeOptionsTriggered, Comparator(LESS_THAN, 1),
        /*window=*/1, /*storage=*/kMaxStoragePeriod));
    config.event_configs.insert(EventConfig(
        events::kIOSIPHReaderModeOptionsTriggered, Comparator(LESS_THAN, 6),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSContextualPanelSampleModelFeature.name == feature->name) {
    // The contextual panel's sample model entrypoint IPH config to control the
    // impressions of the IPH for this infoblock. Shows the IPH up to 3 times
    // per day if the user doesn't interact with the entrypoint or explicitly
    // dismiss it, and is blocking/blocked to/by all other IPHs.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.used =
        EventConfig(events::kIOSContextualPanelSampleModelEntrypointUsed,
                    Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/1);
    config.trigger =
        EventConfig("ios_contextual_panel_sample_model_entrypoint_iph_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/1, /*storage=*/1);
    config.event_configs.insert(EventConfig(
        "ios_contextual_panel_sample_model_entrypoint_explicitly_dismissed",
        Comparator(LESS_THAN, 1), /*window=*/1, /*storage=*/1));
    return config;
  }

  if (kIPHDefaultSiteViewFeature.name == feature->name) {
    // A config that shows an IPH on the overflow menu button advertising the
    // Default Page Mode feature when the user has requested the Desktop version
    // of a website 3 times in 60 days. It will be shown every other year unless
    // the user interacted with the setting in the past 2 years.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.used = EventConfig("default_site_view_used", Comparator(EQUAL, 0),
                              /*window=*/720, /*storage=*/720);
    config.trigger =
        EventConfig("default_site_view_shown", Comparator(EQUAL, 0),
                    /*window=*/720, /*storage=*/720);
    config.event_configs.insert(EventConfig(
        "desktop_version_requested", Comparator(GREATER_THAN_OR_EQUAL, 3),
        /*window=*/60, /*storage=*/60));
    return config;
  }

  if (kIPHWhatsNewFeature.name == feature->name) {
    // A config that allows a user education bubble to be shown for the bottom
    // toolbar. After the promo manager dismisses What's New promo, the user
    // education bubble will be shown once. This can only occur once every a
    // month.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger = EventConfig("whats_new_trigger", Comparator(LESS_THAN, 1),
                                 /*window=*/30, /*storage=*/360);
    config.used = EventConfig("whats_new_used", Comparator(LESS_THAN, 1),
                              /*window=*/30, /*storage=*/360);
    return config;
  }

  if (kIPHPriceNotificationsWhileBrowsingFeature.name == feature->name) {
    // A config that allows a user education bubble to be shown for the bottom
    // toolbar. The IPH will be displayed when the user is on a page with a
    // trackable product once per session for up to three sessions or until the
    // user has clicked on the Price Tracking entry point. There will be a
    // window of one week between impressions.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger =
        EventConfig("price_notifications_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/730, /*storage=*/730);
    config.used = EventConfig("price_notifications_used", Comparator(EQUAL, 0),
                              /*window=*/730, /*storage=*/730);
    config.event_configs.insert(EventConfig("price_notifications_trigger",
                                            Comparator(EQUAL, 0), /*window=*/7,
                                            /*storage=*/730));
    return config;
  }

  if (kIPHiOSDefaultBrowserOverflowMenuBadgeFeature.name == feature->name) {
    // A config to allow a user to be shown the blue dot promo on the Chrome
    // Settings icon in overflow menu and Default Browser row in Chrome
    // Settings.
    // This FET feature is non-blocking because it is a passive promo
    // that appears alongside the rest of the UI, and does not interrupt the
    // user's flow.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger = EventConfig("blue_dot_promo_overflow_menu_shown",
                                 kAlwaysTrue, 360, 360);
    // Stop showing blue dot promo if overflow menu opened while blue dot was
    // showing at least 3 times.
    config.used =
        EventConfig("blue_dot_promo_overflow_menu_opened",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    // Stop showing blue dot promo if default browser settings was opened at
    // least once.
    config.event_configs.insert(EventConfig("blue_dot_promo_settings_dismissed",
                                            Comparator(EQUAL, 0),
                                            /*window=*/360, /*storage=*/360));
    // Stop showing blue dot promo if overflow menu was customized while blue
    // dot was showing.
    config.event_configs.insert(EventConfig("blue_dot_overflow_menu_customized",
                                            Comparator(EQUAL, 0),
                                            /*window=*/360, /*storage=*/360));

    // Cooldowns from other default browser promos.
    config.event_configs.insert(EventConfig("default_browser_promo_shown",
                                            Comparator(EQUAL, 0), /*window=*/14,
                                            /*storage=*/360));
    // Read First Run cooldown events from device storage so they apply across
    // profiles, and gate on `kIOSFirstRunComplete` in addition to
    // `kIOSDefaultBrowserFREShown` so clients whose initial default browser
    // promo was skipped or deferred still wait 21 days.
    config.event_configs.insert(EventConfig(
        events::kIOSDefaultBrowserFREShown, Comparator(EQUAL, 0), /*window=*/21,
        /*storage=*/360, StorageType::DEVICE));
    config.event_configs.insert(EventConfig(
        events::kIOSFirstRunComplete, Comparator(EQUAL, 0), /*window=*/21,
        /*storage=*/360, StorageType::DEVICE));
    config.event_configs.insert(
        EventConfig(events::kDefaultBrowserPromosGroupTrigger,
                    Comparator(EQUAL, 0), /*window=*/14, /*storage=*/360));
    config.event_configs.insert(
        EventConfig(events::kChromeOpened, Comparator(GREATER_THAN_OR_EQUAL, 7),
                    /*window=*/360, /*storage=*/360));

    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    return config;
  }

  if (kIPHiOSFeedSwipeAnimatedFeature.name == feature->name) {
    // The animated IPH to promote scrolling on the feed.

    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(GREATER_THAN_OR_EQUAL, 3);
    config.session_rate = Comparator(EQUAL, 0);
    // The IPH is shown at most once.
    config.trigger =
        EventConfig("iph_feed_swipe_animated_trigger", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    // The user hasn't scrolled on the NTP while the feed is visible.
    config.used =
        EventConfig(events::kIOSScrolledOnFeed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    // The IPH only shows when user has engaged with the feed in any way.
    config.event_configs.insert(EventConfig(
        events::kIOSActionOnFeed, Comparator(GREATER_THAN, 0),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSFeedSwipeStaticFeature.name == feature->name) {
    // The static IPH to promote scrolling on the feed.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    // The IPH is shown at most once.
    config.trigger =
        EventConfig("iph_feed_swipe_static_trigger", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    // The user hasn't scrolled on the NTP while the feed is visible.
    config.used =
        EventConfig(events::kIOSScrolledOnFeed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHiOSHistoryOnOverflowMenuFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    // The user hasn't tapped the history on the overflow menu.
    config.used =
        EventConfig(events::kHistoryOnOverflowMenuUsed, Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    // The IPH is shown at most 1 time a week.
    config.trigger =
        EventConfig("history_on_overflow_menu_trigger", Comparator(EQUAL, 0),
                    /*window=*/7, /*storage=*/7);
    // The IPH is shown at most 2 times a year.
    config.event_configs.insert(EventConfig("history_on_overflow_menu_trigger",
                                            Comparator(LESS_THAN, 2),
                                            /*window=*/365,
                                            /*storage=*/365));
    // The user has opened URL from omnibox > 2 times in the past.
    config.event_configs.insert(
        EventConfig(events::kOpenUrlFromOmnibox, Comparator(GREATER_THAN, 2),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays));
    return config;
  }

  if (kIPHiOSHomepageLensNewBadge.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;  // Available immediately
    config.session_rate = Comparator(LESS_THAN, 1);
    config.used =
        EventConfig(events::kIOSLensButtonUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.trigger =
        EventConfig("ios_homepage_lens_badge_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.groups.push_back(kiOSHomepageNewBadgesGroup.name);
    return config;
  }

  if (kIPHiOSHomepageCustomizationNewBadge.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;  // Available immediately
    config.session_rate = Comparator(LESS_THAN, 1);
    config.used =
        EventConfig(events::kHomeCustomizationMenuUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.trigger =
        EventConfig("ios_homepage_customization_badge_trigger",
                    Comparator(LESS_THAN, 3), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);
    config.groups.push_back(kiOSHomepageNewBadgesGroup.name);
    return config;
  }

  if (kIPHiOSBackgroundNewBadge.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    config.used =
        EventConfig("ios_background_badge_used", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.trigger =
        EventConfig("ios_background_badge_trigger", Comparator(LESS_THAN, 1),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHiOSPromoPasswordManagerWidgetFeature.name == feature->name) {
    // A config to allow a user to be shown the Password Manager widget promo in
    // the Password Manager. The promo will be shown for a maximum of three
    // subsequent Password Manager visits to users who have not yet installed
    // and used the widget. This FET feature is non-blocking because it is a
    // passive promo that appears alongside the rest of the UI, and does not
    // interrupt the user's flow.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger =
        EventConfig(events::kPasswordManagerWidgetPromoTriggered,
                    Comparator(LESS_THAN, 2), /*window=*/360, /*storage=*/360);
    config.used =
        EventConfig(events::kPasswordManagerWidgetPromoUsed,
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360);
    config.event_configs.insert(
        EventConfig(events::kPasswordManagerWidgetPromoClosed,
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360));
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    return config;
  }

  if (kIPHiOSLensKeyboardFeature.name == feature->name) {
    // A config that allows a user education bubble to be shown for the Lens
    // button in the omnibox keyboard. Will be shown up to 3 times, but
    // opening Lens from the keyboard will prevent the bubble from appearing
    // again.

    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("lens_keyboard_feature_trigger", Comparator(LESS_THAN, 3),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig("lens_keyboard_used", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHiOSPullToRefreshFeature.name == feature->name) {
    // The IPH of the pull-to-refresh feature for the current tab.
    return CreateNewUserGestureInProductHelpConfig(
        *feature, /*action_event=*/
        events::kIOSMultiGestureRefreshUsed,
        /*trigger_event=*/"iph_pull_to_refresh_trigger", /*used_event=*/
        events::kIOSPullToRefreshUsed,
        /*dismiss_button_tap_event=*/
        events::kIOSPullToRefreshIPHDismissButtonTapped);
  }

  if (kIPHiOSReminderNotificationsOverflowMenuBubbleFeature.name ==
      feature->name) {
    FeatureConfig config;
    config.valid = true;
    // No availability requirement for this feature.
    config.availability = kAlwaysAvailable;
    // No session rate limit for this feature.
    config.session_rate = kNoRestrictions;
    // Initially, show to users who haven't scheduled a tab reminder yet.
    config.used =
        EventConfig(events::kIOSTabReminderScheduled, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    // The Overflow Menu Bubble IPH should not be triggered more than 3 times in
    // total.
    config.trigger = EventConfig(
        events::kIOSReminderNotificationsOverflowMenuBubbleIPHTrigger,
        Comparator(LESS_THAN, 3), /*window=*/kMaxWindowPeriod,
        /*storage=*/kMaxStoragePeriod);
    // Space out IPH triggers to once per day.
    config.event_configs.insert(EventConfig(
        events::kIOSReminderNotificationsOverflowMenuBubbleIPHTrigger,
        Comparator(EQUAL, 0), /*window=*/1, /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHBadgedReaderModeFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    // No availability requirement for this feature.
    config.availability = kAlwaysAvailable;
    // No session rate limit for this feature.
    config.session_rate = kNoRestrictions;
    // Initially, show to users who haven't interacted with Reading Mode.
    config.used =
        EventConfig(events::kIOSReaderModeUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    // The New Badge IPH should not be triggered more than 3 times
    // in total.
    config.trigger =
        EventConfig(events::kIOSIPHBadgedReaderModeTriggered,
                    Comparator(LESS_THAN, 3), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHiOSReminderNotificationsOverflowMenuNewBadgeFeature.name ==
      feature->name) {
    FeatureConfig config;
    config.valid = true;
    // No availability requirement for this feature.
    config.availability = kAlwaysAvailable;
    // No session rate limit for this feature.
    config.session_rate = kNoRestrictions;
    // Initially, show to users who haven't tapped the "Set a Reminder" overflow
    // menu action yet.
    config.used = EventConfig(events::kIOSOverflowMenuSetTabReminderTapped,
                              Comparator(EQUAL, 0), /*window=*/kMaxWindowPeriod,
                              /*storage=*/kMaxStoragePeriod);
    // The New Badge IPH should not be triggered more than 3 times
    // in total.
    config.trigger = EventConfig(
        events::kIOSReminderNotificationsOverflowMenuNewBadgeIPHTrigger,
        Comparator(LESS_THAN, 3), /*window=*/kMaxWindowPeriod,
        /*storage=*/kMaxStoragePeriod);
    // Don't show if the user has already scheduled a tab reminder.
    config.event_configs.insert(EventConfig(
        events::kIOSTabReminderScheduled, Comparator(EQUAL, 0),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSReplaceSyncPromosWithSignInPromos.name == feature->name) {
    // A config to show a user education bubble from the account row in the
    // settings page. Will be shown only the first time user signs-in from
    // settings. Subsequent sign-ins will not trigger it.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger =
        EventConfig("signin_from_settings_trigger", Comparator(LESS_THAN, 1),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig("signin_from_settings_used", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.blocked_by.type = BlockedBy::Type::NONE;
    return config;
  }

  if (kIPHiOSTabGridSwipeRightForIncognito.name == feature->name) {
    // The IPH of the tab grid swipe feature.
    return CreateNewUserGestureInProductHelpConfig(
        *feature, /*action_event=*/
        events::kIOSIncognitoPageControlTapped,
        /*trigger_event=*/"swipe_left_for_incognito_trigger", /*used_event=*/
        events::kIOSSwipeRightForIncognitoUsed, /*dismiss_button_tap_event=*/
        events::kIOSSwipeRightForIncognitoIPHDismissButtonTapped);
  }

  if (kIPHiOSSwipeBackForwardFeature.name == feature->name) {
    // The IPH of the swipe back/forward feature.
    std::optional<uint32_t> first_run_recency_in_days =
        kIPHiOSSwipeBackForwardForAllUsers.Get()
            ? std::nullopt
            : std::make_optional(kSwipeBackForwardFirstRunRecencyInDays);
    return CreateNewUserGestureInProductHelpConfig(
        *feature, /*action_event=*/
        events::kIOSBackForwardButtonTapped,
        /*trigger_event=*/"swipe_back_forward_trigger", /*used_event=*/
        events::kIOSSwipeBackForwardUsed,
        /*dismiss_button_tap_event=*/
        events::kIOSSwipeBackForwardIPHDismissButtonTapped,
        first_run_recency_in_days);
  }

  if (kIPHiOSSwipeToolbarToChangeTabFeature.name == feature->name) {
    // The IPH of the swipe toolbar to go to adjacent tab feature.
    return CreateNewUserGestureInProductHelpConfig(
        *feature, /*action_event=*/
        events::kIOSTabGridAdjacentTabTapped,
        /*trigger_event=*/"swipe_toolbar_to_change_tab_trigger", /*used_event=*/
        events::kIOSSwipeToolbarToChangeTabUsed,
        /*dismiss_button_tap_event=*/
        events::kIOSSwipeToolbarToChangeTabIPHDismissButtonTapped,
        /*first_run_recency_in_days=*/60);
  }

  if (kIPHiOSOverflowMenuCustomizationFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.used = EventConfig(events::kIOSOverflowMenuCustomizationUsed,
                              Comparator(EQUAL, 0), /*window=*/kMaxWindowPeriod,
                              /*storage=*/kMaxStoragePeriod);
    config.trigger =
        EventConfig("overflow_menu_customization_trigger", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.event_configs.insert(EventConfig(
        events::kIOSOverflowMenuOffscreenItemUsed,
        Comparator(GREATER_THAN_OR_EQUAL, 2), /*window=*/kMaxWindowPeriod,
        /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSPageInfoRevampFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.trigger = EventConfig("IPH_iOSPageInfoRevamp_trigger",
                                 Comparator(LESS_THAN_OR_EQUAL, 3),
                                 /*window=*/365, /*storage=*/365);
    config.used =
        EventConfig("IPH_iOSPageInfoRevamp_used", kAlwaysTrue, 365, 365);
    return config;
  }

  if (kIPHiOSInlineEnhancedSafeBrowsingPromoFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);
    config.trigger = EventConfig("inline_enhanced_safe_browsing_promo_trigger",
                                 Comparator(LESS_THAN_OR_EQUAL, 10),
                                 /*window=*/360, /*storage=*/360);
    config.event_configs.insert(EventConfig(
        events::kEnhancedSafeBrowsingPromoCriterionMet,
        Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/7, /*storage=*/360));
    config.event_configs.insert(
        EventConfig(events::kInlineEnhancedSafeBrowsingPromoClosed,
                    Comparator(EQUAL, 0), /*window=*/360, /*storage=*/360));
    config.used = EventConfig("inline_enhanced_safe_browsing_promo_used",
                              Comparator(EQUAL, 0), /*window=*/kMaxWindowPeriod,
                              /*storage=*/kMaxStoragePeriod);
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    return config;
  }

  // iOS Promo Configs are split out into a separate file, so check that too.
  if (std::optional<FeatureConfig> ios_promo_feature_config =
          GetClientSideiOSPromoFeatureConfig(feature)) {
    return ios_promo_feature_config;
  }

  if (kIPHDiscoverFeedHeaderFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("discover_feed_header_menu_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/365, /*storage=*/365);
    config.used =
        EventConfig("discover_feed_header_menu_clicked", Comparator(EQUAL, 0),
                    /*window=*/365, /*storage=*/365);
    return config;
  }

  if (kIPHHomeCustomizationMenuFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "home_customization_menu_iph_triggered", Comparator(EQUAL, 0),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig(events::kHomeCustomizationMenuUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHiOSDownloadAutoDeletionFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.trigger =
        EventConfig("download_auto_deletion_iph_trigger", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.event_configs.insert(EventConfig(
        events::kIOSDownloadAutoDeletionIPHCriterionMet,
        Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/60, /*storage=*/360));
    config.used = EventConfig("download_auto_deletion_iph_used", kAlwaysTrue,
                              kMaxStoragePeriod, kMaxStoragePeriod);
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;
    return config;
  }

  if (kIPHiOSSettingsInOverflowMenuBubbleFeature.name == feature->name) {
    // A config that allows the Settings-in-overflow-menu IPH to be shown to
    // users. This will be triggered a maximum of 2 times (once per day), and it
    // will stop triggering once the user opens Settings via the overflow menu.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;

    constexpr char kSettingsInOverflowTriggerEvent[] =
        "settings_in_overflow_trigger";

    // Show at most 2 times total.
    config.trigger =
        EventConfig(kSettingsInOverflowTriggerEvent, Comparator(LESS_THAN, 2),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    // Show at most once per day.
    config.event_configs.emplace(kSettingsInOverflowTriggerEvent,
                                 Comparator(EQUAL, 0), 1, 1);
    // Stop showing once the user opens settings via the overflow menu.
    config.used =
        EventConfig(events::kSettingsOnOverflowMenuUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);

    return config;
  }

  if (kIPHiOSSwitchAccountsWithNTPAccountParticleDiscFeature.name ==
      feature->name) {
    // A config that allows the NTP-identity-disc IPH to be shown to users. This
    // will only triggered once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;

    constexpr char kSwitchAccountsWithAccountParticleTrigger[] =
        "switch_accounts_with_account_particle_trigger";

    // Show only once.
    config.trigger = EventConfig(
        kSwitchAccountsWithAccountParticleTrigger, Comparator(EQUAL, 0),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);

    return config;
  }

  if (kIPHIOSPageActionMenu.name == feature->name) {
    // Show the promo only once when the conditions are met.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;

    // This promo blocks the Gemini Image Remix IPH in the same session.
    config.session_rate_impact.type = SessionRateImpact::Type::EXPLICIT;
    config.session_rate_impact.affected_features.emplace();
    config.session_rate_impact.affected_features->push_back(
        kIPHiOSGeminiImageRemixFeature.name);
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;

    config.trigger =
        EventConfig(events::kIOSPageActionMenuIPHTrigger, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig(events::kIOSPageActionMenuIPHUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHiOSGeminiExternalAppStoreEvent.name == feature->name) {
    // A config to show an IPH promoting the Gemini feature in the Page Action
    // Menu when the user enters via a promotional external App Store event.
    // The IPH is shown at most once within a 40-day window, and only if the
    // Page Action Menu IPH or Gemini Image Remix IPH was not triggered in the
    // last 3 days.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;

    config.trigger = EventConfig("gemini_external_app_store_event_trigger",
                                 Comparator(LESS_THAN, 1), /*window=*/40,
                                 /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig("gemini_external_app_store_event_used", kAlwaysTrue,
                    kMaxStoragePeriod, kMaxStoragePeriod);
    config.event_configs.insert(
        EventConfig(events::kIOSPageActionMenuIPHTrigger, Comparator(EQUAL, 0),
                    /*window=*/3, /*storage=*/kMaxStoragePeriod));
    config.event_configs.insert(EventConfig(
        events::kIOSGeminiImageRemixIPHTrigger, Comparator(EQUAL, 0),
        /*window=*/3, /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSAIHubNewBadge.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;

    // This promo impacts/blocks the Gemini Image Remix IPH in the same session.
    config.session_rate_impact.type = SessionRateImpact::Type::EXPLICIT;
    config.session_rate_impact.affected_features.emplace();
    config.session_rate_impact.affected_features->push_back(
        kIPHiOSGeminiImageRemixFeature.name);

    // This promo is blocked by the Gemini Image Remix IPH being shown at the
    // same time.
    config.blocked_by.type = BlockedBy::Type::EXPLICIT;
    config.blocked_by.affected_features.emplace();
    config.blocked_by.affected_features->push_back(
        kIPHiOSGeminiImageRemixFeature.name);
    config.blocking.type = Blocking::Type::NONE;

    // Feature should show as long as the AI Hub was never used.
    config.used =
        EventConfig(events::kIOSAIHubNewBadgeUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);

    // Should trigger no matter how many impressions there are.
    config.trigger =
        EventConfig(events::kIOSAIHubNewBadgeTriggered, kAlwaysTrue,
                    kMaxStoragePeriod, kMaxStoragePeriod);

    // This feature should show for 2 weeks after the client was first
    // considered eligible for the AI Hub.
    config.event_configs.insert(EventConfig(events::kIOSGeminiEligiblity,
                                            Comparator(EQUAL, 1), /*window=*/14,
                                            /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSGeminiContextualCueChip.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;

    // This badge showing does not affect the session count for other IPHs.
    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;

    // Feature should show no matter how many times the chip was used.
    config.used =
        EventConfig(events::kIOSGeminiContextualCueChipUsed, kAlwaysTrue,
                    kMaxStoragePeriod, kMaxStoragePeriod);

    // Should trigger a maximum of 3 times in one day.
    config.trigger = EventConfig(events::kIOSGeminiContextualCueChipTriggered,
                                 Comparator(LESS_THAN_OR_EQUAL, 3),
                                 /*window=*/1, /*storage=*/kMaxStoragePeriod);

    if (base::FeatureList::IsEnabled(kIPHiOSGeminiFullscreenPromoFeature)) {
      // Should show if fullscreen promo was triggered once.
      config.event_configs.insert(
          EventConfig(events::kIOSGeminiFullscreenPromoTriggered,
                      Comparator(GREATER_THAN, 0), /*window=*/kMaxWindowPeriod,
                      /*storage=*/kMaxStoragePeriod));
    }

    return config;
  }

  if (kIPHiOSGeminiFullscreenPromoFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    // This feature is part of the standard iOS fullscreen promo group.
    config.groups.push_back(kiOSFullscreenPromosGroup.name);
    // Show promo only to users that are not recent.
    config.event_configs.insert(EventConfig(
        events::kIOSFirstRunComplete, Comparator(GREATER_THAN_OR_EQUAL, 1),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod));
    config.event_configs.insert(EventConfig(events::kIOSFirstRunComplete,
                                            Comparator(EQUAL, 0), /*window=*/1,
                                            /*storage=*/kMaxStoragePeriod));
    // Show promo only if user has never started the Gemini flow before.
    config.used =
        EventConfig(events::kIOSGeminiFlowStartedNonPromo, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    // The promo should only be shown once.
    config.trigger = EventConfig(
        events::kIOSGeminiFullscreenPromoTriggered, Comparator(EQUAL, 0),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    // Show promo only if user never give consent.
    config.event_configs.insert(EventConfig(
        events::kIOSGeminiConsentGiven, Comparator(EQUAL, 0),
        /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSGeminiWhatCanGeminiDo.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;
    // Limit showing the suggestion to less than 5 times.
    config.trigger =
        EventConfig(events::kIOSGeminiWhatCanGeminiDoTriggered,
                    Comparator(LESS_THAN, 5), /*window=*/kMaxWindowPeriod,
                    /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig(events::kIOSGeminiWhatCanGeminiDoTapped,
                    Comparator(EQUAL, 0), kMaxStoragePeriod, kMaxStoragePeriod);
    return config;
  }

  if (kIPHiOSGeminiImageRemixFeature.name == feature->name) {
    // Show the entry point once a year, but block it for 3 days if the user has
    // seen another Gemini-related IPH.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.storage_type = StorageType::DEVICE;
    config.trigger =
        EventConfig(events::kIOSGeminiImageRemixIPHTrigger,
                    Comparator(LESS_THAN, 1), /*window=*/365, /*storage=*/365);
    config.event_configs.insert(
        EventConfig(events::kIOSPageActionMenuIPHTrigger, Comparator(EQUAL, 0),
                    /*window=*/3, /*storage=*/365));
    config.event_configs.insert(
        EventConfig(events::kIOSGeminiFullscreenPromoTriggered,
                    Comparator(EQUAL, 0), /*window=*/3, /*storage=*/365));
    config.event_configs.insert(
        EventConfig("gemini_external_app_store_event_trigger",
                    Comparator(EQUAL, 0), /*window=*/3, /*storage=*/365));
    return config;
  }

  if (kIPHiOSGeminiLiveNewBadgeFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;

    config.session_rate_impact.type = SessionRateImpact::Type::NONE;
    config.blocked_by.type = BlockedBy::Type::NONE;
    config.blocking.type = Blocking::Type::NONE;

    config.trigger =
        EventConfig(events::kIOSGeminiLiveNewBadgeTriggered, kAlwaysTrue,
                    kMaxStoragePeriod, kMaxStoragePeriod);
    config.used =
        EventConfig(events::kIOSGeminiLiveUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);

    // After the user has seen the Live 1st-time IPH (at least 1 time in last 8
    // days, so the badge shows for 7 days starting the day after the IPH).
    config.event_configs.insert(
        EventConfig(events::kIOSGeminiLiveIPHTriggered,
                    Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/8,
                    /*storage=*/kMaxStoragePeriod));
    // Show the "new" badge the next day (0 times today).
    config.event_configs.insert(EventConfig(events::kIOSGeminiLiveIPHTriggered,
                                            Comparator(EQUAL, 0), /*window=*/1,
                                            /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSGeminiLiveIPHFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);

    config.trigger =
        EventConfig(events::kIOSGeminiLiveIPHTriggered, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig(events::kIOSGeminiLiveUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);

    // Seen Gemini Image Remix (Nano Banana) IPH at least once in the past.
    config.event_configs.insert(EventConfig(
        events::kIOSGeminiImageRemixIPHTrigger,
        Comparator(GREATER_THAN_OR_EQUAL, 1), /*window=*/kMaxWindowPeriod,
        /*storage=*/kMaxStoragePeriod));
    // After 3 days since they've seen Gemini Image Remix IPH (0 times in the
    // last 3 days).
    config.event_configs.insert(EventConfig(
        events::kIOSGeminiImageRemixIPHTrigger, Comparator(EQUAL, 0),
        /*window=*/3, /*storage=*/kMaxStoragePeriod));
    return config;
  }

  if (kIPHiOSBottomOmniboxFeature.name == feature->name) {
    // Show the in-product help if 1) it has never been triggered, and 2) user
    // has not moved the omnibox to the bottom.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("ios_bottom_omnibox_triggered", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig(events::kIOSBottomOmniboxUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHiOSPinMostVisitedSiteFeature.name == feature->name) {
    // Show the in-product help if 1) it has never been triggered, and 2) user
    // has not pinned any site to the most visited tile.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("ios_pin_mvt_site_triggered", Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    config.used =
        EventConfig(events::kIOSPinMVTSiteUsed, Comparator(EQUAL, 0),
                    /*window=*/kMaxWindowPeriod, /*storage=*/kMaxStoragePeriod);
    return config;
  }

  if (kIPHAccountSwitchingPromoFeature.name == feature->name) {
    // Allows the Smart Account Switching startup promo with a 1-day trigger
    // cooldown, a 7-day cooldown and permanent cap of 5 when ignored, and a
    // 28-day cooldown after signing into / switching the primary account or
    // explicitly dismissing the promo.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = kNoRestrictions;

    // On iOS, guard spacing against other fullscreen promos via
    // `kiOSFullscreenPromosGroup`.
    config.groups.push_back(kiOSFullscreenPromosGroup.name);
    // If the promo is displayed once, it must not be displayed a second time
    // the same day.
    config.trigger = EventConfig("account_switching_promo_trigger",
                                 Comparator(EQUAL, 0), 1, kMaxStoragePeriod);
    // The IPH wants to highlight the switch option in the promo itself. So
    // there is no limitation related to this action, as they would be redundant
    // with other limitations.
    config.used = EventConfig("account_switching_promo_used", kAlwaysTrue, 0,
                              kMaxStoragePeriod);

    // 28-day grace period after signing into or switching to the primary
    // account.
    config.event_configs.insert(
        EventConfig(events::kAccountSwitchingPrimaryAccountChanged,
                    Comparator(EQUAL, 0), 28, kMaxStoragePeriod));

    // 7-day cooldown after ignoring the promo without explicit action, and a
    // permanent global cap of 5 ignores.
    config.event_configs.insert(
        EventConfig(events::kAccountSwitchingPromoIgnored, Comparator(EQUAL, 0),
                    7, kMaxStoragePeriod));
    // The promo is shown at most five times.
    config.event_configs.insert(EventConfig(
        events::kAccountSwitchingPromoIgnored, Comparator(LESS_THAN, 5),
        kMaxStoragePeriod, kMaxStoragePeriod));

    // 28-day global cooldown after explicitly dismissing the promo ("Not now")
    // across any account pair.
    // Note: Dynamic per-(primary_gaia, target_gaia) pair rules (2 explicit
    // dismissals per pair and permanent reverse-switch suppression) are
    // evaluated via `signin::CanShowAccountSwitchingPromo()` before querying
    // `Tracker::ShouldTriggerHelpUI()` (on iOS, when registering/deregistering
    // the promo with `PromosManager`).
    config.event_configs.insert(
        EventConfig(events::kAccountSwitchingPromoExplicitlyDismissed,
                    Comparator(EQUAL, 0), 28, kMaxStoragePeriod));
    return config;
  }

#endif  // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

  if (kIPHSendTabToSelfOmnibox.name == feature->name) {
    // A config that allows the Send Tab to Self Omnibox IPH to be shown once
    // per week, up to 3 times per year, unless the user actually taps the
    // "Send to your device" option in the omnibox long-press menu.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("send_tab_to_self_omnibox_iph_triggered",
                    Comparator(LESS_THAN, 3), /*window=*/360, /*storage=*/360);
    config.event_configs.insert(
        EventConfig("send_tab_to_self_omnibox_iph_triggered",
                    Comparator(EQUAL, 0), /*window=*/7, /*storage=*/360));
    config.used =
        EventConfig(events::kSendTabToSelfOmniboxUsed, Comparator(EQUAL, 0),
                    /*window=*/360, /*storage=*/360);
    return config;
  }

  if (kIPHAutofillHomeWorkProfileSuggestionFeature.name == feature->name) {
    // Allows an IPH for showing the home and work address suggestion. This will
    // only be shown once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("home_work_address_create_suggestion_feature_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/k10YearsInDays,
                    /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("home_work_address_create_suggestion_feature_used",
                    Comparator(EQUAL, 0), /*window=*/k10YearsInDays,
                    /*storage=*/k10YearsInDays);

    return config;
  }

  if (kIPHAutofillAccountNameEmailSuggestionFeature.name == feature->name) {
    // Allows an IPH for showing the account name and email address suggestion.
    // This will only be shown once.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("account_name_email_create_suggestion_feature_trigger",
                    Comparator(LESS_THAN, 1), /*window=*/k10YearsInDays,
                    /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("account_name_email_create_suggestion_feature_used",
                    Comparator(EQUAL, 0), /*window=*/k10YearsInDays,
                    /*storage=*/k10YearsInDays);

    return config;
  }

  if (kIPHAutofillAiValuablesFeature.name == feature->name) {
    // Allows an IPH for showing information when an Autofill AI suggestion
    // comes from Google Wallet.
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger = EventConfig(
        "autofill_ai_valuables_feature_trigger", Comparator(LESS_THAN, 1),
        /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);
    config.used =
        EventConfig("autofill_ai_valuables_feature_used", Comparator(EQUAL, 0),
                    /*window=*/k10YearsInDays, /*storage=*/k10YearsInDays);

    return config;
  }

  if (kIPH_AutofillAmbientAutofillSpiiDisclaimer.name == feature->name) {
    // Allows an IPH for showing a disclaimer when an Ambient Autofill
    // suggestion contains sensitive personal information (SPII).
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(EQUAL, 0);
    config.trigger =
        EventConfig("autofill_ai_spii_disclaimer_trigger",
                    Comparator(LESS_THAN, 1), k10YearsInDays, k10YearsInDays);
    config.used =
        EventConfig("autofill_ai_spii_disclaimer_used", Comparator(EQUAL, 0),
                    k10YearsInDays, k10YearsInDays);
    return config;
  }
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

  if (kIPHDummyFeature.name == feature->name) {
    // Only used for tests. Various magic tricks are used below to ensure this
    // config is invalid and unusable.
    FeatureConfig config;
    config.valid = true;
    config.availability = Comparator(LESS_THAN, 0);
    config.session_rate = Comparator(LESS_THAN, 0);
    config.trigger =
        EventConfig("dummy_feature_iph_trigger", Comparator(LESS_THAN, 0),
                    /*window=*/1, /*storage=*/1);
    config.used = EventConfig("dummy_feature_action", Comparator(LESS_THAN, 0),
                              /*window=*/1, /*storage=*/1);
    return config;
  }

  return std::nullopt;
}

}  // namespace feature_engagement
