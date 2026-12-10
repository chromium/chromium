// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>
#import <objc/runtime.h>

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

// Fake `*AppInterface` class used to test runtime introspection.
@interface EGMCPFakeAppInterface : NSObject
+ (instancetype)invokedFromFile:(NSString*)fileName
                     lineNumber:(NSUInteger)lineNumber;
+ (void)_privateMethod;
+ (NSString*)sampleClassMethodWithText:(NSString*)text count:(NSInteger)count;
- (void)sampleInstanceMethod;
@end

@implementation EGMCPFakeAppInterface
+ (instancetype)invokedFromFile:(NSString*)fileName
                     lineNumber:(NSUInteger)lineNumber {
  return nil;
}
+ (void)_privateMethod {
}
+ (NSString*)sampleClassMethodWithText:(NSString*)text count:(NSInteger)count {
  return nil;
}
- (void)sampleInstanceMethod {
}
@end

// Fake `GREY*`-prefixed class used to test prefix-based runtime discovery.
@interface GREYEGMCPFakeHelper : NSObject
@end
@implementation GREYEGMCPFakeHelper
@end

namespace {

// Registers a temporary empty Objective-C class named `className` for the
// duration of its scope when no class with that name is already loaded,
// avoiding collisions when this test suite links into larger test binaries.
class ScopedRuntimeClass {
 public:
  explicit ScopedRuntimeClass(const char* className) {
    if (!objc_lookUpClass(className)) {
      registered_class_ =
          objc_allocateClassPair([NSObject class], className, 0);
      if (registered_class_) {
        objc_registerClassPair(registered_class_);
      }
    }
  }

  ScopedRuntimeClass(const ScopedRuntimeClass&) = delete;
  ScopedRuntimeClass& operator=(const ScopedRuntimeClass&) = delete;

  ~ScopedRuntimeClass() {
    if (registered_class_) {
      objc_disposeClassPair(registered_class_);
    }
  }

 private:
  Class registered_class_ = Nil;
};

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

// Tests that `EGMCPAppIntrospector` discovers `*AppInterface`, `GREY*`, and
// explicitly included classes while filtering excluded classes and selectors.
TEST_F(EGMCPRuntimeDispatcherTest,
       IntrospectsFakeAppInterfaceClassAndInstanceMethods) {
  ScopedRuntimeClass includedClass("AppLaunchManager");
  ScopedRuntimeClass excludedClass("ShellEarlGreyAppInterface");

  NSDictionary<NSString*, NSDictionary<NSString*, id>*>* allClasses =
      [EGMCPAppIntrospector introspectLoadedEarlGreyClasses];
  ASSERT_NE(allClasses, nil);

  EXPECT_NSEQ(allClasses[@"EGMCPFakeAppInterface"], (@{
                @"className" : @"EGMCPFakeAppInterface",
                @"superclass" : @"NSObject",
                @"classMethods" : @{
                  @"sampleClassMethodWithText:count:" : @{
                    @"returnType" : @"@",
                    @"argTypes" : @[ @"@", @"q" ],
                  },
                },
                @"instanceMethods" : @{
                  @"sampleInstanceMethod" : @{
                    @"returnType" : @"v",
                    @"argTypes" : @[],
                  },
                },
              }));
  EXPECT_NSEQ(allClasses[@"GREYEGMCPFakeHelper"], (@{
                @"className" : @"GREYEGMCPFakeHelper",
                @"superclass" : @"NSObject",
                @"classMethods" : @{},
                @"instanceMethods" : @{},
              }));
  EXPECT_NSEQ(allClasses[@"AppLaunchManager"][@"className"],
              @"AppLaunchManager");
  EXPECT_EQ(allClasses[@"ShellEarlGreyAppInterface"], nil);
  EXPECT_EQ(allClasses[@"EGMCPFakeMatcherObject"], nil);
}

}  // namespace
