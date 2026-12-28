// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/updater/policy/mac/managed_preference_policy_manager_impl.h"

#import <Foundation/Foundation.h>
#include <stddef.h>
#include <stdint.h>

#include <array>
#include <limits>
#include <string>

#include "base/apple/foundation_util.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/policy/manager.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"

namespace updater {

TEST(CRUManagedPreferencePolicyManagerTest, TestPolicyValues) {
  CRUUpdatePolicyDictionary* policy_dict = @{
    @"global" : @{
      @"UpdateDefault" : @3,  // Update disabled
      @"DownloadPreference" : @"cacheable",
      @"UpdatesSuppressedStartHour" : @12.345,
      @"UpdatesSuppressedStartMin" : @"15",
      @"UpdatesSuppressedDurationMin" : @30,
    },
    @"com.google.Keystone" : @{
      @"UpdateDefault" : @3,  // Update disabled
    },
    @"com.google.Chrome" : @{
      @"UpdateDefault" : @2,  // Manual update only
      @"RollbackToTargetVersion" : @1,
      @"TargetVersionPrefix" : @"82.",
    },
  };
  CRUManagedPreferencePolicyManager* policy_manager =
      [[CRUManagedPreferencePolicyManager alloc]
          initWithDictionary:policy_dict];
  EXPECT_NSEQ([policy_manager source], @"Managed Preferences");
  EXPECT_TRUE(policy_manager.hasActivePolicy);

  // Verify global level policies.
  EXPECT_EQ(policy_manager.lastCheckPeriodMinutes, kPolicyNotSet);
  EXPECT_EQ(policy_manager.defaultUpdatePolicy, kPolicyDisabled);
  EXPECT_NSEQ(policy_manager.downloadPreference, @"cacheable");
  EXPECT_EQ(policy_manager.updatesSuppressed.start_hour_, 12);
  EXPECT_EQ(policy_manager.updatesSuppressed.start_minute_, 15);
  EXPECT_EQ(policy_manager.updatesSuppressed.duration_minute_, 30);
  EXPECT_EQ(policy_manager.proxyMode, nil);
  EXPECT_EQ(policy_manager.proxyServer, nil);
  EXPECT_EQ(policy_manager.proxyPacURL, nil);

  // App-level policies.
  NSString* keystone_id = @"com.google.Keystone";
  EXPECT_EQ([policy_manager appUpdatePolicy:keystone_id], kPolicyDisabled);
  EXPECT_EQ([policy_manager rollbackToTargetVersion:keystone_id],
            kPolicyNotSet);
  EXPECT_EQ([policy_manager targetVersionPrefix:keystone_id], nil);

  NSString* chrome_id = @"com.google.Chrome";
  EXPECT_EQ([policy_manager appUpdatePolicy:chrome_id],
            kPolicyManualUpdatesOnly);
  EXPECT_EQ([policy_manager rollbackToTargetVersion:chrome_id], 1);
  EXPECT_NSEQ([policy_manager targetVersionPrefix:chrome_id], @"82.");

  NSString* nonexistent_app = @"com.google.NonexistProduct";
  EXPECT_EQ([policy_manager appUpdatePolicy:nonexistent_app], kPolicyNotSet);
  EXPECT_EQ([policy_manager rollbackToTargetVersion:nonexistent_app],
            kPolicyNotSet);
  EXPECT_EQ([policy_manager targetVersionPrefix:nonexistent_app], nil);
}

TEST(CRUManagedPreferencePolicyManagerTest, TestEmptyPolicyValues) {
  CRUUpdatePolicyDictionary* policy_dict = @{};
  CRUManagedPreferencePolicyManager* policy_manager =
      [[CRUManagedPreferencePolicyManager alloc]
          initWithDictionary:policy_dict];
  EXPECT_FALSE(policy_manager.hasActivePolicy);
}

TEST(CRUManagedPreferencePolicyManagerTest, TestNoGlobalPolicy) {
  CRUUpdatePolicyDictionary* policy_dict = @{@"some.app" : @{}};
  CRUManagedPreferencePolicyManager* policy_manager =
      [[CRUManagedPreferencePolicyManager alloc]
          initWithDictionary:policy_dict];
  EXPECT_NSEQ(policy_manager.source, @"Managed Preferences");
  EXPECT_TRUE(policy_manager.hasActivePolicy);

  // Verify global level policies are set to default.
  EXPECT_EQ(policy_manager.lastCheckPeriodMinutes, kPolicyNotSet);
  EXPECT_EQ(policy_manager.defaultUpdatePolicy, kPolicyNotSet);
  EXPECT_NSEQ(policy_manager.downloadPreference, nil);
  EXPECT_EQ(policy_manager.updatesSuppressed.start_hour_, kPolicyNotSet);
  EXPECT_EQ(policy_manager.updatesSuppressed.start_minute_, kPolicyNotSet);
  EXPECT_EQ(policy_manager.updatesSuppressed.duration_minute_, kPolicyNotSet);
  EXPECT_EQ(policy_manager.proxyMode, nil);
  EXPECT_EQ(policy_manager.proxyServer, nil);
  EXPECT_EQ(policy_manager.proxyPacURL, nil);
}

TEST(CRUManagedPreferencePolicyManagerTest, TestInvalidPolicyValues) {
  // Verify that unexpected policy settings are ignored.
  NSDictionary* policy_dict = @{
    @"global" : @{
      @"UpdateDefault" : @"ExpectNumber",
      @"DownloadPreference" : @1,
      @"UpdatesSuppressedStartHour" : @[ @1 ],
      @"UpdatesSuppressedStartMin" : @[],
      @"UpdatesSuppressedDurationMin" : @"Foo",
    },
    @"com.google.Keystone" : @{
      @"UnknownKey" : @3,
      @2 : @"KeyIsNotString",
    },
    @"com.google.Chrome" : @{
      @"UpdateDefault" : @"WrongValue",
      @"RollbackToTargetVersion" : @{},
      @"TargetVersionPrefix" : @{},
    },
    @"com.google.Foo" : @"PolicyValueIsNotDictionary",
  };
  CRUManagedPreferencePolicyManager* policy_manager =
      [[CRUManagedPreferencePolicyManager alloc]
          initWithDictionary:policy_dict];
  EXPECT_NSEQ(policy_manager.source, @"Managed Preferences");
  EXPECT_TRUE(policy_manager.hasActivePolicy);

  // Verify global level policies.
  EXPECT_EQ(policy_manager.lastCheckPeriodMinutes, kPolicyNotSet);
  EXPECT_EQ(policy_manager.defaultUpdatePolicy, kPolicyNotSet);
  EXPECT_EQ(policy_manager.downloadPreference, nil);
  EXPECT_EQ(policy_manager.updatesSuppressed.start_hour_, kPolicyNotSet);
  EXPECT_EQ(policy_manager.updatesSuppressed.start_minute_, kPolicyNotSet);
  EXPECT_EQ(policy_manager.updatesSuppressed.duration_minute_, kPolicyNotSet);
  EXPECT_EQ(policy_manager.proxyMode, nil);
  EXPECT_EQ(policy_manager.proxyServer, nil);
  EXPECT_EQ(policy_manager.proxyPacURL, nil);

  // App-level policies.
  NSString* keystone_id = @"com.google.Keystone";
  EXPECT_EQ([policy_manager appUpdatePolicy:keystone_id], kPolicyNotSet);
  EXPECT_EQ([policy_manager rollbackToTargetVersion:keystone_id],
            kPolicyNotSet);
  EXPECT_EQ([policy_manager targetVersionPrefix:keystone_id], nil);

  NSString* chrome_id = @"com.google.Chrome";
  EXPECT_EQ([policy_manager appUpdatePolicy:chrome_id], kPolicyNotSet);
  EXPECT_EQ([policy_manager rollbackToTargetVersion:chrome_id], kPolicyNotSet);
  EXPECT_EQ([policy_manager targetVersionPrefix:chrome_id], nil);

  EXPECT_EQ([policy_manager appUpdatePolicy:@"com.google.Foo"], kPolicyNotSet);
}

TEST(CRUManagedPreferencePolicyManagerTest, TestOutOfRangePolicyValues) {
  // Verify that integer policy values that don't fit in an `int` are ignored
  // instead of wrapping into valid values. The comments show the values that
  // a 32-bit wraparound would produce.
  CRUUpdatePolicyDictionary* policy_dict = @{
    @"global" : @{
      @"UpdateDefault" : @"4294967298",                           // 2
      @"UpdatesSuppressedStartHour" : @"4294967305",              // 9
      @"UpdatesSuppressedStartMin" : @((int64_t{1} << 32) + 30),  // 30
      @"UpdatesSuppressedDurationMin" : @"4294967356",            // 60
    },
    @"com.google.Keystone" : @{
      @"UpdateDefault" : @((int64_t{1} << 32) + 3),  // 3
    },
    @"com.google.Chrome" : @{
      @"RollbackToTargetVersion" : @(-(int64_t{1} << 32) + 1),   // 1
      @"MajorVersionRolloutPolicy" : @((int64_t{1} << 32) + 2),  // 2
      @"MinorVersionRolloutPolicy" : @"4294967297",              // 1
    },
  };
  CRUManagedPreferencePolicyManager* policy_manager =
      [[CRUManagedPreferencePolicyManager alloc]
          initWithDictionary:policy_dict];

  EXPECT_EQ(policy_manager.defaultUpdatePolicy, kPolicyNotSet);
  const UpdatesSuppressedTimes suppressed_times =
      policy_manager.updatesSuppressed;
  EXPECT_EQ(suppressed_times.start_hour_, kPolicyNotSet);
  EXPECT_EQ(suppressed_times.start_minute_, kPolicyNotSet);
  EXPECT_EQ(suppressed_times.duration_minute_, kPolicyNotSet);
  EXPECT_EQ([policy_manager appUpdatePolicy:@"com.google.Keystone"],
            kPolicyNotSet);
  EXPECT_EQ([policy_manager rollbackToTargetVersion:@"com.google.Chrome"],
            kPolicyNotSet);
  EXPECT_EQ([policy_manager majorVersionRolloutPolicy:@"com.google.Chrome"],
            kPolicyNotSet);
  EXPECT_EQ([policy_manager minorVersionRolloutPolicy:@"com.google.Chrome"],
            kPolicyNotSet);
}

TEST(CRUManagedPreferencePolicyManagerTest, TestIntegerPolicyValueParsing) {
  const auto trace_value = [](size_t index, id value) {
    testing::Message message;
    message << "index=" << index << " type=";
    if (NSNumber* number = base::apple::ObjCCast<NSNumber>(value)) {
      message << [number objCType];
    } else if (base::apple::ObjCCast<NSString>(value)) {
      message << "NSString";
    } else if (value) {
      message << base::SysNSStringToUTF8(NSStringFromClass([value class]));
    } else {
      message << "nil";
    }
    return message << " value=\""
                   << base::SysNSStringToUTF8([value description]) << "\"";
  };

  // Verify that strings that aren't signed decimal integers, values outside
  // `int` range (checked before truncation) or non-finite, and other types are
  // ignored.
  using DoubleLimits = std::numeric_limits<double>;
  size_t invalid_index = 0;
  for (id value in @[
         @"",
         @"   ",
         @"+",
         @"-",
         @"+ 1",
         @"- 2",  // Avoid -1 (kPolicyNotSet).
         @"9foo",
         @"1 5",
         @"15\0",
         @"0x10",
         @"1e2",
         @"1,000",
         @"12.0",
         @"12.5",
         @"2147483648",
         @"-2147483649",
         @"-4294967295",
         @"9223372036854775807",
         @"-9223372036854775808",
         @"99999999999999999999",
         @"-99999999999999999999",
         @(int64_t{1} << 31),
         @(-(int64_t{1} << 31) - 1),
         @(int64_t{1} << 32),
         @(std::numeric_limits<int64_t>::min()),
         @(std::numeric_limits<int64_t>::max() - 1),
         @(std::numeric_limits<int64_t>::max()),
         @(uint64_t{1} << 63),
         @(std::numeric_limits<uint64_t>::max() - 1),
         @(std::numeric_limits<uint64_t>::max()),
         @2147483647.0000002,
         @-2147483648.0000005,
         @2147483647.5,
         @-2147483648.5,
         @2147483647.9999998,
         @-2147483648.9999995,
         @2147483648.0,
         @-2147483649.0,
         @2147483647.0f,
         @4294967305.0,
         @(DoubleLimits::quiet_NaN()),
         @(DoubleLimits::infinity()),
         @(-DoubleLimits::infinity()),
         [NSData data],
         [NSDate date],
       ]) {
    SCOPED_TRACE(trace_value(invalid_index++, value));
    CRUUpdatePolicyDictionary* policy_dict =
        @{@"global" : @{@"UpdatesSuppressedStartHour" : value}};
    CRUManagedPreferencePolicyManager* policy_manager =
        [[CRUManagedPreferencePolicyManager alloc]
            initWithDictionary:policy_dict];
    EXPECT_EQ(policy_manager.updatesSuppressed.start_hour_, kPolicyNotSet);
  }

  // Verify that values at the `int` limits, signed strings, strings with
  // leading zeros (read as decimal) or surrounding whitespace or newlines,
  // in-range negative fractions, and booleans are read (including values
  // resolving to `-1 == kPolicyNotSet`).
  static constexpr int kIntMax = std::numeric_limits<int>::max();
  static constexpr int kIntMin = std::numeric_limits<int>::min();
  struct TestCase {
    id __strong value;
    int expected;
  };
  const auto kTestCases = std::to_array<TestCase>({
      {.value = @" 15 ", .expected = 15},
      {.value = @"15\n", .expected = 15},
      {.value = @"\n\t15\r\n", .expected = 15},
      {.value = @"+15", .expected = 15},
      {.value = @"-15", .expected = -15},
      {.value = @"010", .expected = 10},
      {.value = @"2147483647", .expected = kIntMax},
      {.value = @"-2147483648", .expected = kIntMin},
      {.value = @0, .expected = 0},
      {.value = @(kIntMax), .expected = kIntMax},
      {.value = @(kIntMin), .expected = kIntMin},
      {.value = @(uint8_t{255}), .expected = 255},
      {.value = @(uint16_t{65535}), .expected = 65535},
      {.value = @(uint32_t{kIntMax}), .expected = kIntMax},
      {.value = @(uint64_t{0}), .expected = 0},
      {.value = @(uint64_t{kIntMax}), .expected = kIntMax},
      {.value = @2147483647.0, .expected = kIntMax},
      {.value = @-2147483648.0, .expected = kIntMin},
      {.value = @-12.5, .expected = -12},
      {.value = @-0.5, .expected = 0},
      {.value = @-0.0, .expected = 0},
      {.value = @YES, .expected = 1},
      {.value = @NO, .expected = 0},

      // `-1` equals `kPolicyNotSet`.
      {.value = @-1, .expected = kPolicyNotSet},
      {.value = @"-1", .expected = kPolicyNotSet},
      {.value = @-1.5, .expected = kPolicyNotSet},
  });
  for (size_t valid_index = 0; const TestCase& test_case : kTestCases) {
    SCOPED_TRACE(trace_value(valid_index++, test_case.value));
    CRUUpdatePolicyDictionary* policy_dict =
        @{@"global" : @{@"UpdatesSuppressedStartHour" : test_case.value}};
    CRUManagedPreferencePolicyManager* policy_manager =
        [[CRUManagedPreferencePolicyManager alloc]
            initWithDictionary:policy_dict];
    EXPECT_EQ(policy_manager.updatesSuppressed.start_hour_, test_case.expected);
  }
}

}  // namespace updater
