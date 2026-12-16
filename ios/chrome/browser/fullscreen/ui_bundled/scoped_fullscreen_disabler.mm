// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/ui_bundled/scoped_fullscreen_disabler.h"

#import "base/check.h"

ScopedFullscreenDisabler::ScopedFullscreenDisabler(
    id<FullscreenCommands> handler,
    bool animated)
    : handler_(handler) {
  DCHECK(handler_);
  [handler_ disableFullscreenAnimated:animated];
}

ScopedFullscreenDisabler::~ScopedFullscreenDisabler() {
  // During browser shutdown, FullscreenCoordinator may be stopped and
  // unregistered from the CommandDispatcher before this disabler is destroyed.
  // Check if the handler still responds to the selector to avoid unrecognized
  // selector crashes during teardown.
  if ([(id)handler_ respondsToSelector:@selector(reenableFullscreen)]) {
    [handler_ reenableFullscreen];
  }
}
