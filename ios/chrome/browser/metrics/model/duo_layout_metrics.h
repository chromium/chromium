// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_METRICS_MODEL_DUO_LAYOUT_METRICS_H_
#define IOS_CHROME_BROWSER_METRICS_MODEL_DUO_LAYOUT_METRICS_H_

#import <optional>

@class UIWindow;

// Values of the UMA IOS.Duo.Layout.* histograms. Folded and unfolded refer to
// the layout Chrome uses (compact width with the vertical sidebar, or regular
// width with horizontal toolbars), not to the hinge angle. These values are
// persisted to logs. Entries should not be renumbered and numeric values should
// never be reused.
// LINT.IfChange(IOSDuoLayout)
enum class DuoLayout {
  // On the cover display, in the compact width layout, in portrait.
  kFoldedPortrait = 0,
  // On the cover display, in the compact width layout, in landscape.
  kFoldedLandscape = 1,
  // On the inner display, in the regular width layout, in portrait.
  kUnfoldedPortrait = 2,
  // On the inner display, in the regular width layout, in landscape.
  kUnfoldedLandscape = 3,
  // The window is smaller than its screen (e.g. split view), whatever its
  // layout and orientation.
  kMultitasking = 4,
  kMaxValue = kMultitasking,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSDuoLayout)

// Returns the layout of a window that is `windowed` (smaller than its screen,
// e.g. in split view), in Chrome's iPhone Duo folded layout or not
// (`folded_layout`), and in landscape or not (`landscape`).
DuoLayout GetDuoLayout(bool windowed, bool folded_layout, bool landscape);

// Returns the current layout of `window`, or nullopt without a window or during
// a size transition (e.g. a rotation), when the window's size, its screen's
// size and its traits don't change at the same time. Only for iPhone Duo.
std::optional<DuoLayout> GetCurrentDuoLayout(UIWindow* window);

// Records the current layout of `window` in IOS.Duo.Layout.OnPageLoad, after a
// page successfully finished loading in its visible tab. Doesn't record it
// when `GetCurrentDuoLayout` returns nullopt. Only for iPhone Duo.
void RecordDuoLayoutOnPageLoad(UIWindow* window);

// Records the current layout of `window` in IOS.Duo.Layout.OnActivation, after
// its scene became foreground and active. Doesn't record it when
// `GetCurrentDuoLayout` returns nullopt. Only for iPhone Duo.
void RecordDuoLayoutOnActivation(UIWindow* window);

#endif  // IOS_CHROME_BROWSER_METRICS_MODEL_DUO_LAYOUT_METRICS_H_
