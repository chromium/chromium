// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DINO_DINO_BOOKMARK_IPH_CONTROLLER_H_
#define CHROME_BROWSER_DINO_DINO_BOOKMARK_IPH_CONTROLLER_H_

class BrowserWindowInterface;
class Profile;

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace dino {

inline constexpr char kDinoUrl[] = "chrome://dino/";

// Returns true if `tab` satisfies the arm-neutral browser-side eligibility
// conditions for the offline Dino game-over bookmark IPH (enterprise
// promotions and Dino easter egg policies enabled, visible offline error page,
// non-OTR profile, bookmarks editable, and `kDinoUrl` not already bookmarked).
// Intentionally does not check `kDinoDelight` or the treatment-only show
// counter so eligibility can be evaluated identically across experiment arms.
bool CanShowDinoBookmarkPrompt(tabs::TabInterface& tab);

// Evaluates `CanShowDinoBookmarkPrompt()` and records
// `WebUI.Dino.BookmarkPrompt.Eligible` when eligible. If `kDinoDelight` is
// enabled and the per-profile `kDinoBookmarkPromptMaxTimesShownCounter` cap
// has not been reached, requests User Education to show
// `kIPHDelightDinoBookmarkFeature` and increments
// `kDinoBookmarkPromptMaxTimesShownCounter` when shown.
void MaybeTriggerDinoBookmarkPrompt(tabs::TabInterface& tab);

// Saves `kDinoUrl` to the profile's bookmarks bar (preferring account
// bookmarks when available) when `kDinoDelight` is enabled, and records the
// save in profile prefs. Returns true if the bookmark was added.
bool SaveDinoBookmarkFromPromo(Profile* profile);

// If `kDinoDelight` is enabled and `kIPHDelightDinoBookmarkFeature` is active
// in `browser`, marks the IPH feature as used (closing the promo bubble) and
// saves `kDinoUrl` to the bookmarks bar. Returns true if the bookmark was
// added so the caller can show the standard Bookmark Added bubble for
// `kDinoUrl`.
bool MaybeBookmarkDinoFromIph(BrowserWindowInterface* browser);

}  // namespace dino

#endif  // CHROME_BROWSER_DINO_DINO_BOOKMARK_IPH_CONTROLLER_H_
