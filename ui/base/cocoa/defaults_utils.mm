// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/cocoa/defaults_utils.h"

#import <Foundation/Foundation.h>

#include <optional>

#include "base/time/time.h"

namespace ui {

std::optional<base::TimeDelta> TextInsertionCaretBlinkPeriodFromDefaults() {
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  // See AppKit's `-[NSTextView _restartBlinkTimer]`.
  base::TimeDelta on_period = base::Milliseconds(
      [defaults integerForKey:@"NSTextInsertionPointBlinkPeriodOn"]);
  base::TimeDelta off_period = base::Milliseconds(
      [defaults integerForKey:@"NSTextInsertionPointBlinkPeriodOff"]);

  // If any of the periods is negative the requested blink time makes no sense.
  // In that case use the default blink time.
  if ((on_period.is_zero() && off_period.is_zero()) ||
      on_period.is_negative() || off_period.is_negative()) {
    return std::nullopt;
  }

  constexpr base::TimeDelta kMaximumReasonableInterval = base::Seconds(60);
  if (on_period > kMaximumReasonableInterval) {
    // Treat an exceedingly long `on_period` as permanently enabling the cursor.
    // In Blink/Views this is signaled by a blink period of 0. Conversely, a
    // high `off_period` would permanently disable the cursor, but Blink and
    // Views don't support that so it's not implemented here.
    return base::TimeDelta();
  }

  // When both on and off periods are defined take the average (neither Blink
  // nor Views support separate on and off intervals).
  return (on_period + off_period) / 2;
}

}  // namespace ui
