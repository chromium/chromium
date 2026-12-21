// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/about_chrome/coordinator/about_chrome_mediator.h"

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"

@implementation AboutChromeMediator {
  // Unowned pasteboard service; cleared in `-disconnect`.
  raw_ptr<PasteboardService> _pasteboardService;
}

#pragma mark - Public

- (instancetype)initWithPasteboardService:
    (PasteboardService*)pasteboardService {
  CHECK(pasteboardService);
  self = [super init];
  if (self) {
    _pasteboardService = pasteboardService;
  }
  return self;
}

- (void)disconnect {
  _pasteboardService = nullptr;
}

#pragma mark - AboutChromeMutator

- (void)copyText:(NSString*)text {
  if (!_pasteboardService) {
    return;
  }
  _pasteboardService->StoreText(text);
}

@end
