// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#import "ios/testing/earl_grey_mcp/eg_mcp_app_introspector.h"
#import "ios/testing/earl_grey_mcp/eg_mcp_object_store.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

// Fake opaque matcher object used to test typed handle creation and chaining.
@interface EGMCPFakeMatcherObject : NSObject
@property(nonatomic, copy) NSString* identifier;
- (BOOL)matches:(id)item;
- (void)describeTo:(id)description;
@end

@implementation EGMCPFakeMatcherObject
- (BOOL)matches:(id)item {
  return [item isEqual:self.identifier];
}
- (void)describeTo:(id)description {
}
@end

namespace {

class EGMCPRuntimeDispatcherTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    object_store_ = [[EGMCPObjectStore alloc] init];
  }

  void TearDown() override {
    [object_store_ releaseAllHandles];
    object_store_ = nil;
    PlatformTest::TearDown();
  }

  EGMCPObjectStore* object_store_ = nil;
};

// Tests that `EGMCPObjectStore` assigns typed handles and releases them on
// demand.
TEST_F(EGMCPRuntimeDispatcherTest, ObjectStoreRetainsAndReleasesTypedHandles) {
  EGMCPFakeMatcherObject* matcher = [[EGMCPFakeMatcherObject alloc] init];
  matcher.identifier = @"omnibox";
  NSString* handle = [object_store_ storeObject:matcher
                                   withTypeHint:@"id<GREYMatcher>"];
  ASSERT_NE(handle, nil);
  EXPECT_TRUE([EGMCPObjectStore isHandleString:handle]);
  EXPECT_TRUE([handle hasPrefix:@"handle:GREYMatcher:"]);
  EXPECT_EQ(object_store_.count, 1u);
  EXPECT_NSEQ([object_store_ objectForHandle:handle], matcher);

  EXPECT_TRUE([object_store_ releaseHandle:handle]);
  EXPECT_EQ([object_store_ objectForHandle:handle], nil);
  EXPECT_EQ(object_store_.count, 0u);
}

// Tests that `EGMCPAppIntrospector` sanitizes pointer-to-C++-struct segments
// and splits method type encodings into individual argument tokens.
TEST_F(EGMCPRuntimeDispatcherTest, SanitizesAndSplitsMethodTypeEncodings) {
  NSString* rawEncoding =
      @"@\"NSString\"40@0:8r^{GURL={basic_string<char>}}16@?24{CGPoint=dd}32";
  EXPECT_NSEQ([EGMCPAppIntrospector sanitizeMethodTypeEncoding:rawEncoding],
              @"@\"NSString\"40@0:8r^v16@?24{CGPoint=dd}32");

  NSArray<NSString*>* expectedTokens = @[
    @"@\"NSString\"",
    @"@",
    @":",
    @"r^{GURL={basic_string<char>}}",
    @"@?",
    @"{CGPoint=dd}",
  ];
  EXPECT_NSEQ([EGMCPAppIntrospector splitMethodTypeEncoding:rawEncoding],
              expectedTokens);

  EXPECT_NSEQ([EGMCPAppIntrospector sanitizeMethodTypeEncoding:@""], @"");
  EXPECT_NSEQ([EGMCPAppIntrospector splitMethodTypeEncoding:@""], @[]);
}

}  // namespace
