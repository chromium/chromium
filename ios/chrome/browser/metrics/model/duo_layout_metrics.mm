// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/duo_layout_metrics.h"

#import <UIKit/UIKit.h>

#import "base/check.h"
#import "base/metrics/histogram_functions.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"

namespace {

// Name of the histogram recording the layout of the windows on page loads.
constexpr char kDuoLayoutOnPageLoadHistogram[] = "IOS.Duo.Layout.OnPageLoad";

// Name of the histogram recording the layout of the windows when their scene
// becomes foreground and active.
constexpr char kDuoLayoutOnActivationHistogram[] =
    "IOS.Duo.Layout.OnActivation";

// Records the current layout of `window` in `histogram`, unless
// `GetCurrentDuoLayout` returns nullopt.
void RecordDuoLayout(const char* histogram, UIWindow* window) {
  if (std::optional<DuoLayout> layout = GetCurrentDuoLayout(window)) {
    base::UmaHistogramEnumeration(histogram, *layout);
  }
}

}  // namespace

DuoLayout GetDuoLayout(bool windowed, bool folded_layout, bool landscape) {
  if (windowed) {
    return DuoLayout::kMultitasking;
  }
  if (folded_layout) {
    return landscape ? DuoLayout::kFoldedLandscape : DuoLayout::kFoldedPortrait;
  }
  return landscape ? DuoLayout::kUnfoldedLandscape
                   : DuoLayout::kUnfoldedPortrait;
}

std::optional<DuoLayout> GetCurrentDuoLayout(UIWindow* window) {
  // Elsewhere, the layout would always be reported as unfolded.
  CHECK(IsDuoVerticalBarSupported(), base::NotFatalUntil::M164);
  if (!IsDuoVerticalBarSupported() || !window ||
      window.rootViewController.transitionCoordinator) {
    return std::nullopt;
  }
  return GetDuoLayout(IsWindowedMode(window),
                      IsDuoFoldedLayout(window.traitCollection),
                      IsLandscape(window));
}

void RecordDuoLayoutOnPageLoad(UIWindow* window) {
  RecordDuoLayout(kDuoLayoutOnPageLoadHistogram, window);
}

void RecordDuoLayoutOnActivation(UIWindow* window) {
  RecordDuoLayout(kDuoLayoutOnActivationHistogram, window);
}
