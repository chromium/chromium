// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ui/events/keycodes/keyboard_code_conversion_ios.h"

#import <Foundation/Foundation.h>

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace ui {

namespace {

using KeyboardCodeConversionIOSTest = PlatformTest;

TEST_F(KeyboardCodeConversionIOSTest, UnknownKeyCodeMapsToDomKeyNone) {
#if BUILDFLAG(IS_IOS_TVOS)
  EXPECT_EQ(DomKey::NONE, DomKeyFromKeyboardCode(nil, VKEY_UNKNOWN));
  EXPECT_EQ(DomCode::NONE, DomCodeFromUIPress(nil, VKEY_UNKNOWN));
#else
  EXPECT_EQ(DomKey::NONE, DomKeyFromBEKeyEntry(nil));
  EXPECT_EQ(DomCode::NONE, DomCodeFromBEKeyEntry(nil));
#endif
}

}  // namespace

}  // namespace ui
