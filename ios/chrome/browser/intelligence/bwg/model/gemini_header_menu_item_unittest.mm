// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_header_menu_item.h"

#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using GeminiHeaderMenuItemTest = PlatformTest;

// Tests that `GeminiHeaderMenuItem` stores its identifier, title, and item
// state, and copies the provided title string.
TEST_F(GeminiHeaderMenuItemTest, TestInitializationAndTitleCopy) {
  NSMutableString* mutable_title =
      [NSMutableString stringWithString:@"Gemini History"];
  GeminiHeaderMenuItem* item = [[GeminiHeaderMenuItem alloc]
      initWithIdentifier:ios::provider::GeminiHeaderMenuIdentifier::
                             kGeminiAppsActivity
                   title:mutable_title
               itemState:ios::provider::GeminiHeaderMenuItemState::kOn];

  [mutable_title appendString:@" (mutated)"];

  EXPECT_EQ(item.identifier,
            ios::provider::GeminiHeaderMenuIdentifier::kGeminiAppsActivity);
  EXPECT_NSEQ(item.title, @"Gemini History");
  EXPECT_EQ(item.itemState, ios::provider::GeminiHeaderMenuItemState::kOn);
}

// Tests that the convenience initializer defaults `itemState` to `kNone`.
TEST_F(GeminiHeaderMenuItemTest, TestConvenienceInitializerDefaultsToNone) {
  GeminiHeaderMenuItem* item = [[GeminiHeaderMenuItem alloc]
      initWithIdentifier:ios::provider::GeminiHeaderMenuIdentifier::kPrivacyHub
                   title:@"Privacy Hub"];

  EXPECT_EQ(item.identifier,
            ios::provider::GeminiHeaderMenuIdentifier::kPrivacyHub);
  EXPECT_NSEQ(item.title, @"Privacy Hub");
  EXPECT_EQ(item.itemState, ios::provider::GeminiHeaderMenuItemState::kNone);
}

}  // namespace
