// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"

namespace {
const CGFloat kAppBarHeight = 68;
}  // namespace

CGFloat AppBarHeightPortrait() {
  return kAppBarHeight;
}

CGFloat AppBarHeightLandscape() {
  return kAppBarHeight;
}

NSString* const kAppBarAssistantButtonId = @"kAppBarAssistantButtonId";
NSString* const kAppBarTabGridButtonIdentifier =
    @"kAppBarTabGridButtonIdentifier";
NSString* const kAppBarNewTabButtonIdentifier =
    @"kAppBarNewTabButtonIdentifier";
NSString* const kAppBarBackButtonIdentifier = @"kAppBarBackButtonIdentifier";
NSString* const kAppBarForwardButtonIdentifier =
    @"kAppBarForwardButtonIdentifier";

const char kAppBarAssistantButtonTappedHistogram[] =
    "IOS.AppBar.AssistantButtonTapped";

const char kAppBarAssistantButtonStateOnLoadHistogram[] =
    "IOS.AppBar.AssistantButtonStateOnLoad";

std::optional<AppBarAssistantButtonState>
AssistantButtonStateFromPreferredState(
    AppBarAssistantButtonPreferredState preferred_state) {
  switch (preferred_state) {
    case AppBarAssistantButtonPreferredState::kDefault:
      return std::nullopt;
    case AppBarAssistantButtonPreferredState::kLens:
      return AppBarAssistantButtonState::kLens;
    case AppBarAssistantButtonPreferredState::kAsk:
      return AppBarAssistantButtonState::kAsk;
    case AppBarAssistantButtonPreferredState::kAccount:
      return AppBarAssistantButtonState::kAccount;
  }
}
