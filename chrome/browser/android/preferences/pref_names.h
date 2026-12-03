// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_PREFERENCES_PREF_NAMES_H_
#define CHROME_BROWSER_ANDROID_PREFERENCES_PREF_NAMES_H_

// Android-only profile prefs, typically migrated from SharedPreferences, that
// don't belong in a feature-specific prefs header. Available in Java as
// org.chromium.chrome.browser.preferences.Pref.
namespace prefs {

// Boolean that is true if the History page shows its info header (privacy
// disclaimers). Toggled from the History page's info button. Migrated from the
// Android SharedPreferences key "history_home_show_info".
inline constexpr char kHistoryHomeShowInfo[] = "history.home_show_info";

// Boolean that is true once the app-specific History page has shown its info
// header for the first time. Migrated from the Android SharedPreferences key
// "Chrome.History.AppSpecificInfoSeen".
inline constexpr char kHistoryAppSpecificInfoSeen[] =
    "history.app_specific_info_seen";

}  // namespace prefs

#endif  // CHROME_BROWSER_ANDROID_PREFERENCES_PREF_NAMES_H_
