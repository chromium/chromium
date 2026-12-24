// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_TEST_SCOPED_NS_USER_DEFAULTS_OVERRIDE_APPLE_H_
#define BASE_TEST_SCOPED_NS_USER_DEFAULTS_OVERRIDE_APPLE_H_

#import <Foundation/Foundation.h>

namespace base::test {

// Temporarily overrides values in `NSUserDefaults.standardUserDefaults` using
// the in-process `NSArgumentDomain` volatile domain, restoring
// `NSArgumentDomain` to its original state on destruction.
//
// Because `NSArgumentDomain` sits above the persistent application domain and
// `NSGlobalDomain` in the `NSUserDefaults` search list and exists only in
// process memory, overrides set through this class supersede both domains
// without writing to disk or racing with other test processes via `cfprefsd`.
//
// Note:
// - Setting a key's value to `nil` removes it from `NSArgumentDomain`, allowing
//   lookups to fall through to lower-precedence domains (such as the persistent
//   application domain or `NSGlobalDomain`). It does not hide keys set in those
//   lower domains.
// - Nested instances must be destroyed in LIFO (reverse construction) order.
class ScopedNSUserDefaultsOverride {
 public:
  // Captures the current `NSArgumentDomain` so any changes made to it during
  // this object's lifetime (whether via `Set()` or directly) are undone on
  // destruction.
  ScopedNSUserDefaultsOverride();

  // Captures the current `NSArgumentDomain` and sets `key` (which must be
  // non-nil) to `value` (or removes `key` from `NSArgumentDomain` if `value` is
  // `nil`).
  ScopedNSUserDefaultsOverride(NSString* key, id value);

  // Captures the current `NSArgumentDomain` and merges `overrides` into it.
  // `overrides` may be `nil` or empty, in which case no keys are modified.
  explicit ScopedNSUserDefaultsOverride(NSDictionary<NSString*, id>* overrides);

  ScopedNSUserDefaultsOverride(const ScopedNSUserDefaultsOverride&) = delete;
  ScopedNSUserDefaultsOverride& operator=(const ScopedNSUserDefaultsOverride&) =
      delete;

  ~ScopedNSUserDefaultsOverride();

  // Sets `key` (which must be non-nil) to `value` in `NSArgumentDomain`, or
  // removes `key` from `NSArgumentDomain` if `value` is `nil`.
  void Set(NSString* key, id value);

  // Merges `overrides` into `NSArgumentDomain`. `overrides` may be `nil` or
  // empty, in which case this is a no-op.
  void Set(NSDictionary<NSString*, id>* overrides);

 private:
  NSDictionary<NSString*, id>* const original_domain_;
};

}  // namespace base::test

#endif  // BASE_TEST_SCOPED_NS_USER_DEFAULTS_OVERRIDE_APPLE_H_
