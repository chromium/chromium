// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_view/ui_bundled/browser_omnibox_state_provider.h"

@implementation BrowserOmniboxStateProvider

#pragma mark - OmniboxStateProvider

- (BOOL)isOmniboxFocused {
  return [self.composeboxStateProvider isOmniboxFocused];
}

@end
