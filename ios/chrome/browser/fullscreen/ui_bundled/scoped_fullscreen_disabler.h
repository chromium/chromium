// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_SCOPED_FULLSCREEN_DISABLER_H_
#define IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_SCOPED_FULLSCREEN_DISABLER_H_

#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"

enum class FullscreenModeTransitionTrigger;

// A helper object that disables fullscreen through `FullscreenCommands` for
// its entire lifetime.
class ScopedFullscreenDisabler {
 public:
  // TODO(crbug.com/586852568): Remove once all callers pass a trigger.
  explicit ScopedFullscreenDisabler(id<FullscreenCommands> handler,
                                    bool animated = true);
  ScopedFullscreenDisabler(id<FullscreenCommands> handler,
                           FullscreenModeTransitionTrigger trigger,
                           bool animated = true);

  ScopedFullscreenDisabler(const ScopedFullscreenDisabler&) = delete;
  ScopedFullscreenDisabler& operator=(const ScopedFullscreenDisabler&) = delete;

  ~ScopedFullscreenDisabler();

 private:
  // The FullscreenCommands being disabled by this object.
  __weak id<FullscreenCommands> handler_ = nil;
};
#endif  // IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_SCOPED_FULLSCREEN_DISABLER_H_
