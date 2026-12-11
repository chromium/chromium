// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DINO_DINO_PREFS_H_
#define CHROME_BROWSER_DINO_DINO_PREFS_H_

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace dino {

// Maximum number of times the offline Dino game-over bookmark IPH may be shown
// per profile before it is never displayed again.
inline constexpr int kDinoBookmarkPromptMaxTimesShown = 3;

namespace prefs {

// Counter pref compared against `kDinoBookmarkPromptMaxTimesShown` (3) to
// determine whether the Dino bookmark IPH has already reached its per-profile
// display cap.
inline constexpr char kDinoBookmarkPromptMaxTimesShownCounter[] =
    "dino.bookmark_prompt_max_times_shown_counter";

// Whether the user saved `chrome://dino/` through the Dino bookmark IPH.
inline constexpr char kDinoGameBookmarkedFromIph[] = "dino.bookmarked_from_iph";

// Time of the first save through the Dino bookmark IPH. Later saves do not
// overwrite it, so days-since-save metrics count from the first save.
inline constexpr char kDinoGameBookmarkSaveTimestamp[] =
    "dino.bookmark_save_timestamp";

// Whether `WebUI.Dino.Saver.BookmarkRetained28d` has already been recorded for
// this profile.
inline constexpr char kDinoGameBookmarkRetained28dLogged[] =
    "dino.bookmark_retained_28d_logged";

}  // namespace prefs

// Registers Dino profile preferences.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

}  // namespace dino

#endif  // CHROME_BROWSER_DINO_DINO_PREFS_H_
