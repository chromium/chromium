// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/discover_feed/model/discover_feed_view_controller_configuration.h"

#import "base/memory/raw_ptr.h"

@implementation DiscoverFeedViewControllerConfiguration {
  raw_ptr<Browser> _browser;
}

- (Browser*)browser {
  return _browser.get();
}

- (void)setBrowser:(Browser*)browser {
  _browser = browser;
}

@end
