// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_UTILS_FIRST_RUN_TEST_UTIL_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_UTILS_FIRST_RUN_TEST_UTIL_H_

#import <Foundation/Foundation.h>

#import "base/test/scoped_ns_user_defaults_override_apple.h"

// Forces time since first run to `number_of_days` for the lifetime of this
// object by creating the first run sentinel and overriding `FirstRunRecency` in
// a volatile `NSUserDefaults` domain. Resets the sentinel and restores defaults
// on destruction. Instances must not be nested because destruction
// unconditionally removes the sentinel file.
class ScopedForceFirstRunRecency {
 public:
  explicit ScopedForceFirstRunRecency(NSInteger number_of_days);
  ScopedForceFirstRunRecency(const ScopedForceFirstRunRecency&) = delete;
  ScopedForceFirstRunRecency& operator=(const ScopedForceFirstRunRecency&) =
      delete;
  ~ScopedForceFirstRunRecency();

 private:
  base::test::ScopedNSUserDefaultsOverride user_defaults_override_;
};

// Removes the first run sentinel and resets the state of first run.
void ResetFirstRunSentinel();

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_UTILS_FIRST_RUN_TEST_UTIL_H_
