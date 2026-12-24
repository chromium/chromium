// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/test/scoped_ns_user_defaults_override_apple.h"

#import <Foundation/Foundation.h>

#include "base/check.h"

namespace base::test {

ScopedNSUserDefaultsOverride::ScopedNSUserDefaultsOverride()
    : original_domain_([[NSUserDefaults.standardUserDefaults
          volatileDomainForName:NSArgumentDomain] copy]) {}

ScopedNSUserDefaultsOverride::ScopedNSUserDefaultsOverride(NSString* key,
                                                           id value)
    : ScopedNSUserDefaultsOverride() {
  Set(key, value);
}

ScopedNSUserDefaultsOverride::ScopedNSUserDefaultsOverride(
    NSDictionary<NSString*, id>* overrides)
    : ScopedNSUserDefaultsOverride() {
  Set(overrides);
}

ScopedNSUserDefaultsOverride::~ScopedNSUserDefaultsOverride() {
  // Always use `setVolatileDomain:forName:` (falling back to `@{}` when the
  // original domain was `nil`) because `removeVolatileDomainForName:` is a
  // no-op for the built-in `NSArgumentDomain`.
  [NSUserDefaults.standardUserDefaults
      setVolatileDomain:(original_domain_ ?: @{})
                forName:NSArgumentDomain];
}

void ScopedNSUserDefaultsOverride::Set(NSString* key, id value) {
  CHECK(key);
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  NSDictionary<NSString*, id>* current =
      [defaults volatileDomainForName:NSArgumentDomain];
  NSMutableDictionary<NSString*, id>* updated = [(current ?: @{}) mutableCopy];
  if (value) {
    updated[key] = value;
  } else {
    [updated removeObjectForKey:key];
  }
  [defaults setVolatileDomain:updated forName:NSArgumentDomain];
}

void ScopedNSUserDefaultsOverride::Set(NSDictionary<NSString*, id>* overrides) {
  if (overrides.count == 0) {
    return;
  }
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  NSDictionary<NSString*, id>* current =
      [defaults volatileDomainForName:NSArgumentDomain];
  NSMutableDictionary<NSString*, id>* updated = [(current ?: @{}) mutableCopy];
  [updated addEntriesFromDictionary:overrides];
  [defaults setVolatileDomain:updated forName:NSArgumentDomain];
}

}  // namespace base::test
