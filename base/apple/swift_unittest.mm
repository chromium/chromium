// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#import "base/apple/swift_test_support.h"
#import "base/apple/test/swift_test_bridge.h"
#include "base/strings/sys_string_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"

@interface BaseAppleTestValueProvider
    : NSObject <BaseAppleSwiftTestValueProvider>
- (instancetype)initWithValue:(NSInteger)value NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

@implementation BaseAppleTestValueProvider {
  NSInteger _value;
}

- (instancetype)initWithValue:(NSInteger)value {
  if ((self = [super init])) {
    _value = value;
  }
  return self;
}

- (NSInteger)providedValue {
  return _value;
}

@end

namespace base::apple {
namespace {

TEST(SwiftTest, CallsStaticMethod) {
  EXPECT_EQ([BaseAppleSwiftTestHelper add:19 to:23], 42);
}

TEST(SwiftTest, AllocatesInstanceAndBridgesStrings) {
  BaseAppleSwiftTestHelper* helper =
      [[BaseAppleSwiftTestHelper alloc] initWithPrefix:@"count"];
  EXPECT_EQ(SysNSStringToUTF8([helper formatValue:7]), "count: 7");
}

TEST(SwiftTest, CallsBackThroughBridgingHeader) {
  BaseAppleTestValueProvider* provider =
      [[BaseAppleTestValueProvider alloc] initWithValue:21];
  EXPECT_EQ([BaseAppleSwiftTestHelper doubleValueFrom:provider], 42);
}

}  // namespace
}  // namespace base::apple
