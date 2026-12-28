// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/cocoa/defaults_utils.h"

#import <Foundation/Foundation.h>

#include <optional>

#import "base/test/scoped_ns_user_defaults_override_apple.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"

namespace ui::cocoa {
namespace {

constexpr base::TimeDelta k750Ms = base::Milliseconds(750);
constexpr base::TimeDelta k250Ms = base::Milliseconds(250);

NSString* const kInsertionPointBlinkPeriodOn =
    @"NSTextInsertionPointBlinkPeriodOn";
NSString* const kInsertionPointBlinkPeriodOff =
    @"NSTextInsertionPointBlinkPeriodOff";

class DefaultsUtilsTest : public PlatformTest {
 protected:
  // Shadow both keys to 0 in `NSArgumentDomain` so values set in
  // `NSGlobalDomain` or the persistent application domain on a developer's
  // machine do not affect tests, without writing to disk.
  base::test::ScopedNSUserDefaultsOverride defaults_override_ {
    @{
      kInsertionPointBlinkPeriodOn : @0,
      kInsertionPointBlinkPeriodOff : @0,
    }
  };
};

// Tests that no blink period is returned if nothing is set in defaults.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodNoDefaults) {
  EXPECT_EQ(std::nullopt, TextInsertionCaretBlinkPeriodFromDefaults());
}

// Tests returning the blink period from defaults.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodFromDefaults) {
  defaults_override_.Set(@{
    kInsertionPointBlinkPeriodOn : @(k750Ms.InMilliseconds()),
    kInsertionPointBlinkPeriodOff : @(k750Ms.InMilliseconds()),
  });

  EXPECT_EQ(k750Ms, TextInsertionCaretBlinkPeriodFromDefaults());
}

// Tests returning the blink period when a double is stored in defaults.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodFromDefaultsDouble) {
  constexpr double k750WithFractionalMs = 750.6;
  defaults_override_.Set(@{
    kInsertionPointBlinkPeriodOn : @(k750WithFractionalMs),
    kInsertionPointBlinkPeriodOff : @(k750WithFractionalMs),
  });

  EXPECT_EQ(k750Ms, TextInsertionCaretBlinkPeriodFromDefaults());
}

// Tests returning the blink period derived from just the on time setting in
// defaults.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodFromOnTime) {
  defaults_override_.Set(kInsertionPointBlinkPeriodOn,
                         @(k750Ms.InMilliseconds()));

  EXPECT_EQ(k750Ms / 2, TextInsertionCaretBlinkPeriodFromDefaults());
}

// Tests returning the blink period derived from just the off time setting in
// defaults.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodFromOffTime) {
  defaults_override_.Set(kInsertionPointBlinkPeriodOff,
                         @(k250Ms.InMilliseconds()));

  EXPECT_EQ(k250Ms / 2, TextInsertionCaretBlinkPeriodFromDefaults());
}

// Tests returning the blink period derived from the on and off times in
// defaults.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodFromOnOffTime) {
  defaults_override_.Set(@{
    kInsertionPointBlinkPeriodOn : @(k750Ms.InMilliseconds()),
    kInsertionPointBlinkPeriodOff : @(k250Ms.InMilliseconds()),
  });

  EXPECT_EQ((k750Ms + k250Ms) / 2, TextInsertionCaretBlinkPeriodFromDefaults());
}

// Tests returning "infinite" blink period for a long on time in defaults.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodFromLongOnTime) {
  constexpr base::TimeDelta kTwoMinutes = base::Minutes(2);
  constexpr base::TimeDelta kInfiniteBlinkTime = base::Milliseconds(0);

  defaults_override_.Set(kInsertionPointBlinkPeriodOn,
                         @(kTwoMinutes.InMilliseconds()));

  EXPECT_EQ(kInfiniteBlinkTime, TextInsertionCaretBlinkPeriodFromDefaults());
}

// Tests handling of bad blink period times from defaults.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodNegativeTimes) {
  constexpr base::TimeDelta kNegativePeriod = base::Milliseconds(-500);

  defaults_override_.Set(@{
    kInsertionPointBlinkPeriodOn : @(kNegativePeriod.InMilliseconds()),
    kInsertionPointBlinkPeriodOff : @0,
  });
  EXPECT_EQ(std::nullopt, TextInsertionCaretBlinkPeriodFromDefaults());

  defaults_override_.Set(@{
    kInsertionPointBlinkPeriodOn : @(k750Ms.InMilliseconds()),
    kInsertionPointBlinkPeriodOff : @(kNegativePeriod.InMilliseconds()),
  });
  EXPECT_EQ(std::nullopt, TextInsertionCaretBlinkPeriodFromDefaults());
}

// Tests that a very large off time combined with a positive on time does not
// overflow into a negative blink period.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodLargeOffTime) {
  defaults_override_.Set(@{
    kInsertionPointBlinkPeriodOn : @(k250Ms.InMilliseconds()),
    kInsertionPointBlinkPeriodOff : @(NSIntegerMax),
  });

  std::optional<base::TimeDelta> period =
      TextInsertionCaretBlinkPeriodFromDefaults();
  ASSERT_TRUE(period.has_value());
  EXPECT_GT(*period, base::TimeDelta());
}

// Tests that updates and scoped restoration via `ScopedNSUserDefaultsOverride`
// take effect immediately without app activation or manual cache invalidation.
TEST_F(DefaultsUtilsTest, InsertionPointBlinkPeriodReflectsLiveOverrides) {
  EXPECT_EQ(std::nullopt, TextInsertionCaretBlinkPeriodFromDefaults());

  {
    base::test::ScopedNSUserDefaultsOverride scoped_override(@{
      kInsertionPointBlinkPeriodOn : @(k750Ms.InMilliseconds()),
      kInsertionPointBlinkPeriodOff : @(k750Ms.InMilliseconds()),
    });
    EXPECT_EQ(k750Ms, TextInsertionCaretBlinkPeriodFromDefaults());

    scoped_override.Set(@{
      kInsertionPointBlinkPeriodOn : @(k250Ms.InMilliseconds()),
      kInsertionPointBlinkPeriodOff : @(k250Ms.InMilliseconds()),
    });
    EXPECT_EQ(k250Ms, TextInsertionCaretBlinkPeriodFromDefaults());
  }

  EXPECT_EQ(std::nullopt, TextInsertionCaretBlinkPeriodFromDefaults());
}

}  // namespace
}  // namespace ui::cocoa
