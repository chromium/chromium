// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_notification/model/content_notification_configuration.h"

#import "base/memory/raw_ptr.h"

@implementation ContentNotificationConfiguration {
  raw_ptr<signin::IdentityManager> _identityManager;
  raw_ptr<ChromeAccountManagerService> _accountManager;
}

- (signin::IdentityManager*)identityManager {
  return _identityManager.get();
}

- (void)setIdentityManager:(signin::IdentityManager*)identityManager {
  _identityManager = identityManager;
}

- (ChromeAccountManagerService*)accountManager {
  return _accountManager.get();
}

- (void)setAccountManager:(ChromeAccountManagerService*)accountManager {
  _accountManager = accountManager;
}

@end
