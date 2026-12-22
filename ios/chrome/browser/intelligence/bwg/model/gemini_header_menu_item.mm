// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_header_menu_item.h"

#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"

@implementation GeminiHeaderMenuItem

- (instancetype)
    initWithIdentifier:(ios::provider::GeminiHeaderMenuIdentifier)identifier
                 title:(NSString*)title
             itemState:(ios::provider::GeminiHeaderMenuItemState)itemState {
  self = [super init];
  if (self) {
    _identifier = identifier;
    _title = [title copy];
    _itemState = itemState;
  }
  return self;
}

- (instancetype)initWithIdentifier:
                    (ios::provider::GeminiHeaderMenuIdentifier)identifier
                             title:(NSString*)title {
  return
      [self initWithIdentifier:identifier
                         title:title
                     itemState:ios::provider::GeminiHeaderMenuItemState::kNone];
}

@end
