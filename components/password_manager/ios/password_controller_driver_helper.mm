// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/password_manager/ios/password_controller_driver_helper.h"

#import "base/check.h"
#import "base/memory/weak_ptr.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "ios/web/public/web_state.h"

@implementation PasswordControllerDriverHelper {
  base::WeakPtr<web::WebState> _webState;
}
#pragma mark - Initialization

- (instancetype)initWithWebState:(web::WebState*)webState {
  self = [super init];

  if (self) {
    CHECK(webState);
    _webState = webState->GetWeakPtr();
  }
  return self;
}

#pragma mark - Public methods

- (IOSPasswordManagerDriver*)PasswordManagerDriver:(web::WebFrame*)frame {
  return IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
      _webState.get(), frame);
}

- (password_manager::PasswordGenerationFrameHelper*)PasswordGenerationHelper:
    (web::WebFrame*)frame {
  IOSPasswordManagerDriver* driver = [self PasswordManagerDriver:frame];
  return driver ? driver->GetPasswordGenerationHelper() : nullptr;
}

@end
