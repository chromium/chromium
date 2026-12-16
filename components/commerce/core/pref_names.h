// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_COMMERCE_CORE_PREF_NAMES_H_
#define COMPONENTS_COMMERCE_CORE_PREF_NAMES_H_

#include "build/build_config.h"

namespace commerce {

// keep-sorted start block=yes newline_separated=yes skip_lines=1

inline constexpr char kCommerceDailyMetricsLastUpdateTime[] =
    "commerce_daily_metrics_last_update_time";

inline constexpr char kPriceEmailNotificationsEnabled[] =
    "price_tracking.email_notifications_enabled";

// The pref that stores if the Price Tracking Home Module is enabled.
inline constexpr char kPriceTrackingHomeModuleEnabled[] =
    "home.module.price_tracking.enabled";

inline constexpr char kProductSpecificationsAcceptedDisclosureVersion[] =
    "product_specifications.accepted_disclosure_version";

inline constexpr char kProductSpecificationsEntryPointLastDismissedTime[] =
    "product_specifications_entry_point_last_dismissed_time";

inline constexpr char kProductSpecificationsEntryPointShowIntervalInDays[] =
    "product_specifications_entry_point_show_interval_in_days";

inline constexpr char kShoppingListBookmarkLastUpdateTime[] =
    "shopping_list_bookmark_last_update_time";

// This setting is primarily for enabling or disabling the shopping list feature
// in enterprise settings.
inline constexpr char kShoppingListEnabledPrefName[] = "shopping_list_enabled";

// keep-sorted end

#if BUILDFLAG(IS_ANDROID)
// Int64 containing the time (in milliseconds since the Unix epoch) at which
// Chrome-managed commerce subscriptions were last initialized. -1 if never.
// Migrated from the Android SharedPreferences key
// "Chrome.CommerceSubscriptions.ChromeManagedTimestamp".
inline constexpr char kCommerceSubscriptionsChromeManagedTimestamp[] =
    "commerce_subscriptions.chrome_managed_timestamp";

// Int64 containing the time (in milliseconds since the Unix epoch) at which
// the Commerce.PriceDrop.AnnotationsEnabled histogram was last recorded. 0 if
// never. Migrated from the Android SharedPreferences key
// "Chrome.PriceTracking.AnnotationsEnabledMetricsTimestamp".
inline constexpr char kPriceTrackingAnnotationsEnabledMetricsTimestamp[] =
    "price_tracking.annotations_enabled_metrics_timestamp";

// String containing a serialized JSON array of the times (in milliseconds
// since the Unix epoch) at which recent Chrome-managed price drop notifications
// were shown. Migrated from the Android SharedPreferences key
// "Chrome.PriceTracking.ChromeManagedNotificationsTimestamps".
inline constexpr char kPriceTrackingChromeManagedNotificationsTimestamps[] =
    "price_tracking.chrome_managed_notifications_timestamps";

// Boolean indicating whether the price welcome message card may still be shown
// in the tab switcher. Only used while price annotations are eligible. Migrated
// from the Android SharedPreferences key "Chrome.PriceTracking.PriceWelcome".
inline constexpr char kPriceTrackingPriceWelcomeMessageCardEnabled[] =
    "price_tracking.price_welcome_message_card_enabled";

// Integer containing the number of times the price welcome message card has
// been shown in the tab switcher. Migrated from the Android SharedPreferences
// key "Chrome.PriceTracking.PriceWelcomeShowCount".
inline constexpr char kPriceTrackingPriceWelcomeMessageCardShowCount[] =
    "price_tracking.price_welcome_message_card_show_count";

// String containing a JSON array of the IDs of tabs that might currently have a
// price drop. Replaces the Android SharedPreferences key
// "Chrome.PriceTracking.IDsForTabsWithPriceDrop", whose transient value is not
// migrated.
inline constexpr char kPriceTrackingTabIdsWithPriceDrop[] =
    "price_tracking.tab_ids_with_price_drop";

// Boolean indicating whether the user has turned on tracking prices on tabs.
// Only used while price annotations are eligible. Migrated from the Android
// SharedPreferences key "Chrome.PriceTracking.TrackPricesOnTabs".
inline constexpr char kPriceTrackingTrackPricesOnTabs[] =
    "price_tracking.track_prices_on_tabs";

// String containing a serialized JSON array of the times (in milliseconds
// since the Unix epoch) at which recent user-managed price drop notifications
// were shown. Migrated from the Android SharedPreferences key
// "Chrome.PriceTracking.UserManagedNotificationsTimestamps".
inline constexpr char kPriceTrackingUserManagedNotificationsTimestamps[] =
    "price_tracking.user_managed_notifications_timestamps";
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace commerce

#endif  // COMPONENTS_COMMERCE_CORE_PREF_NAMES_H_
