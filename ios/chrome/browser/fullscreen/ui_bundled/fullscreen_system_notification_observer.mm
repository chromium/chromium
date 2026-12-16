// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_system_notification_observer.h"

@implementation FullscreenSystemNotificationObserver

- (instancetype)initWithController:(FullscreenController*)controller
                          mediator:(LegacyFullscreenMediator*)mediator {
  return [super init];
}

#pragma mark Public

- (void)disconnect {
}

@end
