// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/test/scoped_ns_user_defaults_override_apple.h"

#include <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

#include "base/apple/bridging.h"
#include "base/apple/scoped_cftyperef.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"

namespace base::test {
namespace {

NSString* const kTestKey1 = @"ChromiumScopedNSUserDefaultsOverrideTestKey1";
NSString* const kTestKey2 = @"ChromiumScopedNSUserDefaultsOverrideTestKey2";
NSString* const kTestKey3 = @"ChromiumScopedNSUserDefaultsOverrideTestKey3";

TEST(ScopedNSUserDefaultsOverrideTest, SingleKeySetAndRestore) {
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  ASSERT_EQ(nil, [defaults objectForKey:kTestKey1]);

  {
    ScopedNSUserDefaultsOverride override_defaults(kTestKey1, @"value1");
    EXPECT_NSEQ(@"value1", [defaults stringForKey:kTestKey1]);

    NSDictionary<NSString*, id>* arg_domain =
        [defaults volatileDomainForName:NSArgumentDomain];
    EXPECT_NSEQ(@"value1", arg_domain[kTestKey1]);

    apple::ScopedCFTypeRef<CFPropertyListRef> persistent_value(
        CFPreferencesCopyValue(
            apple::NSToCFPtrCast(kTestKey1), kCFPreferencesCurrentApplication,
            kCFPreferencesCurrentUser, kCFPreferencesAnyHost));
    EXPECT_EQ(nullptr, persistent_value.get());
  }

  EXPECT_EQ(nil, [defaults objectForKey:kTestKey1]);
}

TEST(ScopedNSUserDefaultsOverrideTest, DictionarySetAndRestore) {
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  ASSERT_EQ(nil, [defaults objectForKey:kTestKey1]);
  ASSERT_EQ(nil, [defaults objectForKey:kTestKey2]);

  {
    ScopedNSUserDefaultsOverride override_defaults(@{
      kTestKey1 : @42,
      kTestKey2 : @YES,
    });
    EXPECT_EQ(42, [defaults integerForKey:kTestKey1]);
    EXPECT_TRUE([defaults boolForKey:kTestKey2]);
  }

  EXPECT_EQ(nil, [defaults objectForKey:kTestKey1]);
  EXPECT_EQ(nil, [defaults objectForKey:kTestKey2]);
}

TEST(ScopedNSUserDefaultsOverrideTest, DefaultConstructorAndIncrementalSet) {
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  ASSERT_EQ(nil, [defaults objectForKey:kTestKey1]);
  ASSERT_EQ(nil, [defaults objectForKey:kTestKey2]);

  {
    ScopedNSUserDefaultsOverride override_defaults;
    override_defaults.Set(kTestKey1, @"first");
    EXPECT_NSEQ(@"first", [defaults stringForKey:kTestKey1]);

    override_defaults.Set(@{kTestKey1 : @"second", kTestKey2 : @99});
    EXPECT_NSEQ(@"second", [defaults stringForKey:kTestKey1]);
    EXPECT_EQ(99, [defaults integerForKey:kTestKey2]);

    override_defaults.Set(kTestKey1, nil);
    EXPECT_EQ(nil, [defaults objectForKey:kTestKey1]);
    EXPECT_EQ(99, [defaults integerForKey:kTestKey2]);
  }

  EXPECT_EQ(nil, [defaults objectForKey:kTestKey1]);
  EXPECT_EQ(nil, [defaults objectForKey:kTestKey2]);
}

TEST(ScopedNSUserDefaultsOverrideTest, NestedOverridesRestoreInLifoOrder) {
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  ASSERT_EQ(nil, [defaults objectForKey:kTestKey1]);
  ASSERT_EQ(nil, [defaults objectForKey:kTestKey2]);
  ASSERT_EQ(nil, [defaults objectForKey:kTestKey3]);

  {
    ScopedNSUserDefaultsOverride outer(@{
      kTestKey1 : @"outer1",
      kTestKey2 : @"outer2",
    });
    EXPECT_NSEQ(@"outer1", [defaults stringForKey:kTestKey1]);
    EXPECT_NSEQ(@"outer2", [defaults stringForKey:kTestKey2]);

    {
      ScopedNSUserDefaultsOverride inner_replace(kTestKey1, @"inner1");
      ScopedNSUserDefaultsOverride inner_remove(kTestKey2, nil);
      ScopedNSUserDefaultsOverride inner_add(kTestKey3, @"inner3");

      EXPECT_NSEQ(@"inner1", [defaults stringForKey:kTestKey1]);
      EXPECT_EQ(nil, [defaults objectForKey:kTestKey2]);
      EXPECT_NSEQ(@"inner3", [defaults stringForKey:kTestKey3]);
    }

    EXPECT_NSEQ(@"outer1", [defaults stringForKey:kTestKey1]);
    EXPECT_NSEQ(@"outer2", [defaults stringForKey:kTestKey2]);
    EXPECT_EQ(nil, [defaults objectForKey:kTestKey3]);
  }

  EXPECT_EQ(nil, [defaults objectForKey:kTestKey1]);
  EXPECT_EQ(nil, [defaults objectForKey:kTestKey2]);
  EXPECT_EQ(nil, [defaults objectForKey:kTestKey3]);
}

TEST(ScopedNSUserDefaultsOverrideTest, RestoresWhenArgumentDomainStartsEmpty) {
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  ScopedNSUserDefaultsOverride restore_outer;
  [defaults setVolatileDomain:@{} forName:NSArgumentDomain];

  {
    ScopedNSUserDefaultsOverride override_defaults(kTestKey1, @"temp");
    EXPECT_NSEQ(@"temp", [defaults stringForKey:kTestKey1]);
  }

  EXPECT_EQ(nil, [defaults objectForKey:kTestKey1]);
  EXPECT_EQ(0u, [defaults volatileDomainForName:NSArgumentDomain].count);
}

}  // namespace
}  // namespace base::test
