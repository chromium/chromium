// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/testing/earl_grey_mcp/eg_mcp_runtime_dispatcher.h"

#import <Foundation/Foundation.h>
#import <objc/runtime.h>

#import <cmath>

#import "base/strings/sys_string_conversions.h"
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
+ (instancetype)invokedFromFile:(NSString*)fileName lineNumber:(int)lineNumber;
+ (void)_privateMethod;
+ (NSString*)sampleClassMethodWithText:(NSString*)text count:(NSInteger)count;
+ (EGMCPFakeMatcherObject*)matcherForIdentifier:(NSString*)identifier;
+ (BOOL)verifyMatcher:(EGMCPFakeMatcherObject*)matcher
          matchesItem:(NSString*)item;
+ (BOOL)performOperationShouldFail:(BOOL)shouldFail error:(NSError**)error;
+ (NSString*)classNameOfArgument:(id)argument;
+ (void*)opaquePointer;
+ (BOOL)runWithOptionalBlock:(void (^)(void))block;
+ (EGMCPFakeMatcherObject*)newMatcherForIdentifier:(NSString*)identifier;
+ (BOOL)fillNonErrorOutput:(NSString**)output;
+ (NSNumber*)nonFiniteNumber;
+ (void*)opaquePointerWithError:(NSError**)error;
- (void)sampleInstanceMethod;
@end

@implementation EGMCPFakeAppInterface
+ (instancetype)invokedFromFile:(NSString*)fileName lineNumber:(int)lineNumber {
  return nil;
}
+ (void)_privateMethod {
}
+ (NSString*)sampleClassMethodWithText:(NSString*)text count:(NSInteger)count {
  return nil;
}

+ (EGMCPFakeMatcherObject*)matcherForIdentifier:(NSString*)identifier {
  EGMCPFakeMatcherObject* matcher = [[EGMCPFakeMatcherObject alloc] init];
  matcher.identifier = identifier;
  return matcher;
}

+ (BOOL)verifyMatcher:(EGMCPFakeMatcherObject*)matcher
          matchesItem:(NSString*)item {
  return [matcher matches:item];
}

+ (BOOL)performOperationShouldFail:(BOOL)shouldFail error:(NSError**)error {
  if (shouldFail) {
    if (error) {
      *error = [NSError
          errorWithDomain:@"EGMCPTestErrorDomain"
                     code:42
                 userInfo:@{
                   NSLocalizedDescriptionKey : @"Simulated AppInterface failure"
                 }];
    }
    return NO;
  }
  return YES;
}

+ (NSString*)classNameOfArgument:(id)argument {
  if (!argument) {
    return @"nil";
  }
  return [argument isKindOfClass:[NSURL class]] ? @"NSURL" : @"other";
}

+ (void*)opaquePointer {
  return nullptr;
}

+ (BOOL)runWithOptionalBlock:(void (^)(void))block {
  return block == nil;
}

+ (EGMCPFakeMatcherObject*)newMatcherForIdentifier:(NSString*)identifier {
  EGMCPFakeMatcherObject* matcher = [[EGMCPFakeMatcherObject alloc] init];
  matcher.identifier = identifier;
  return matcher;
}

+ (BOOL)fillNonErrorOutput:(NSString**)output {
  if (output) {
    *output = @"out";
  }
  return YES;
}

+ (NSNumber*)nonFiniteNumber {
  return @(NAN);
}

+ (void*)opaquePointerWithError:(NSError**)error {
  if (error) {
    *error = [NSError
        errorWithDomain:@"EGMCPTestErrorDomain"
                   code:7
               userInfo:@{NSLocalizedDescriptionKey : @"Pointer failure"}];
  }
  return nullptr;
}

- (void)sampleInstanceMethod {
}
@end

// Fake `GREY*`-prefixed class used to test prefix-based runtime discovery.
@interface GREYEGMCPFakeHelper : NSObject
@end
@implementation GREYEGMCPFakeHelper
@end

// Fake `*EarlGreyImpl` helper class for `ios_web_shell` singleton dispatch.
@interface EGMCPFakeShellEarlGreyImpl : NSObject
+ (instancetype)invokedFromFile:(NSString*)fileName lineNumber:(int)lineNumber;
- (BOOL)waitForWebStateContainingText:(NSString*)text;
@end

@implementation EGMCPFakeShellEarlGreyImpl
+ (instancetype)invokedFromFile:(NSString*)fileName lineNumber:(int)lineNumber {
  return [[EGMCPFakeShellEarlGreyImpl alloc] init];
}
- (BOOL)waitForWebStateContainingText:(NSString*)text {
  return [text isEqualToString:@"Echo"];
}
@end

// Fake `EarlGreyImpl` helper whose `lineNumber:` parameter uses `NSUInteger`.
@interface EGMCPFakeEarlGreyImpl : NSObject
@property(nonatomic, assign) NSUInteger invokedLineNumber;
+ (instancetype)invokedFromFile:(NSString*)fileName
                     lineNumber:(NSUInteger)lineNumber;
- (BOOL)receivedExpectedLineNumber;
@end

@implementation EGMCPFakeEarlGreyImpl
+ (instancetype)invokedFromFile:(NSString*)fileName
                     lineNumber:(NSUInteger)lineNumber {
  EGMCPFakeEarlGreyImpl* instance = [[EGMCPFakeEarlGreyImpl alloc] init];
  instance.invokedLineNumber = lineNumber;
  return instance;
}
- (BOOL)receivedExpectedLineNumber {
  return self.invokedLineNumber == 1u;
}
@end

namespace {

// Registers a temporary empty Objective-C class named `class_name` for the
// duration of its scope when no class with that name is already loaded,
// avoiding collisions when this test suite links into larger test binaries.
class ScopedRuntimeClass {
 public:
  explicit ScopedRuntimeClass(const char* class_name) {
    if (!objc_lookUpClass(class_name)) {
      registered_class_ =
          objc_allocateClassPair([NSObject class], class_name, 0);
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
  NSString* raw_encoding =
      @"@\"NSString\"40@0:8r^{GURL={basic_string<char>}}16@?24{CGPoint=dd}32";
  EXPECT_NSEQ([EGMCPAppIntrospector sanitizeMethodTypeEncoding:raw_encoding],
              @"@\"NSString\"40@0:8r^v16@?24{CGPoint=dd}32");

  NSArray<NSString*>* expected_tokens = @[
    @"@\"NSString\"",
    @"@",
    @":",
    @"r^{GURL={basic_string<char>}}",
    @"@?",
    @"{CGPoint=dd}",
  ];
  EXPECT_NSEQ([EGMCPAppIntrospector splitMethodTypeEncoding:raw_encoding],
              expected_tokens);

  EXPECT_NSEQ([EGMCPAppIntrospector sanitizeMethodTypeEncoding:@""], @"");
  EXPECT_NSEQ([EGMCPAppIntrospector splitMethodTypeEncoding:@""], @[]);
}

// Tests that `EGMCPAppIntrospector` discovers `*AppInterface`, `GREY*`, and
// explicitly included classes while filtering excluded classes and selectors.
TEST_F(EGMCPRuntimeDispatcherTest,
       IntrospectsFakeAppInterfaceClassAndInstanceMethods) {
  ScopedRuntimeClass included_class("AppLaunchManager");
  ScopedRuntimeClass excluded_class("ShellEarlGreyAppInterface");

  NSDictionary<NSString*, NSDictionary<NSString*, id>*>* all_classes =
      [EGMCPAppIntrospector introspectLoadedEarlGreyClasses];
  ASSERT_NE(all_classes, nil);

  NSDictionary<NSString*, id>* fake_class_info =
      all_classes[@"EGMCPFakeAppInterface"];
  ASSERT_NE(fake_class_info, nil);
  EXPECT_EQ(fake_class_info.count, 4u);
  EXPECT_NSEQ(fake_class_info[@"className"], @"EGMCPFakeAppInterface");
  EXPECT_NSEQ(fake_class_info[@"superclass"], @"NSObject");
  NSDictionary<NSString*, NSDictionary<NSString*, id>*>* class_methods =
      fake_class_info[@"classMethods"];
  NSDictionary<NSString*, NSDictionary<NSString*, id>*>* instance_methods =
      fake_class_info[@"instanceMethods"];
  ASSERT_NE(class_methods, nil);
  ASSERT_NE(instance_methods, nil);
  EXPECT_EQ(class_methods[@"invokedFromFile:lineNumber:"], nil);
  EXPECT_EQ(class_methods[@"_privateMethod"], nil);
  EXPECT_NSEQ(class_methods[@"sampleClassMethodWithText:count:"], (@{
                @"returnType" : @"@",
                @"argTypes" : @[ @"@", @"q" ],
              }));
  EXPECT_NSEQ(instance_methods[@"sampleInstanceMethod"], (@{
                @"returnType" : @"v",
                @"argTypes" : @[],
              }));
  EXPECT_NSEQ(all_classes[@"GREYEGMCPFakeHelper"], (@{
                @"className" : @"GREYEGMCPFakeHelper",
                @"superclass" : @"NSObject",
                @"classMethods" : @{},
                @"instanceMethods" : @{},
              }));
  EXPECT_NSEQ(all_classes[@"AppLaunchManager"][@"className"],
              @"AppLaunchManager");
  EXPECT_EQ(all_classes[@"ShellEarlGreyAppInterface"], nil);
  EXPECT_EQ(all_classes[@"EGMCPFakeMatcherObject"], nil);

  NSDictionary<NSString*, id>* shell_helper_info =
      all_classes[@"EGMCPFakeShellEarlGreyImpl"];
  ASSERT_NE(shell_helper_info, nil);
  ASSERT_NE(
      shell_helper_info[@"instanceMethods"][@"waitForWebStateContainingText:"],
      nil);

  NSDictionary<NSString*, id>* shell_dispatch_response =
      [EGMCPRuntimeDispatcher executeInvocationPayload:@{
        @"target" : @"EGMCPFakeShellEarlGreyImpl",
        @"selector" : @"waitForWebStateContainingText:",
        @"args" : @[ @"Echo" ],
        @"returnType" : @"BOOL",
      }
                                           objectStore:object_store_];
  EXPECT_NSEQ(shell_dispatch_response[@"ok"], @YES);
  EXPECT_NSEQ(shell_dispatch_response[@"result"], @YES);
}

// Tests that a helper singleton whose `+invokedFromFile:lineNumber:` takes an
// `NSUInteger` receives the expected line number without ABI mismatch.
TEST_F(EGMCPRuntimeDispatcherTest,
       DispatchesSingletonWithNSUIntegerLineNumber) {
  NSDictionary<NSString*, id>* response =
      [EGMCPRuntimeDispatcher executeInvocationPayload:@{
        @"target" : @"EGMCPFakeEarlGreyImpl",
        @"selector" : @"receivedExpectedLineNumber",
        @"returnType" : @"BOOL",
      }
                                           objectStore:object_store_];
  EXPECT_NSEQ(response[@"ok"], @YES);
  EXPECT_NSEQ(response[@"result"], @YES);
}

// Tests that non-JSON return objects are stored as handles and can be passed as
// arguments or used as invocation targets.
TEST_F(EGMCPRuntimeDispatcherTest,
       DispatchesOpaqueObjectHandlesAndChainedInstanceCalls) {
  NSDictionary<NSString*, id>* create_response =
      [EGMCPRuntimeDispatcher executeInvocationPayload:@{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"matcherForIdentifier:",
        @"args" : @[ @"ntp_logo" ],
        @"returnType" : @"id<GREYMatcher>",
      }
                                           objectStore:object_store_];
  EXPECT_NSEQ(create_response[@"ok"], @YES);
  NSString* handle = create_response[@"result"];
  ASSERT_TRUE([EGMCPObjectStore isHandleString:handle]);

  NSDictionary<NSString*, id>* verify_response =
      [EGMCPRuntimeDispatcher executeInvocationPayload:@{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"verifyMatcher:matchesItem:",
        @"args" : @[ handle, @"ntp_logo" ],
      }
                                           objectStore:object_store_];
  EXPECT_NSEQ(verify_response[@"ok"], @YES);
  EXPECT_NSEQ(verify_response[@"result"], @YES);

  NSDictionary<NSString*, id>* instance_response =
      [EGMCPRuntimeDispatcher executeInvocationPayload:@{
        @"target" : handle,
        @"selector" : @"matches:",
        @"args" : @[ @"other_element" ],
        @"returnType" : @"BOOL",
      }
                                           objectStore:object_store_];
  EXPECT_NSEQ(instance_response[@"ok"], @YES);
  EXPECT_NSEQ(instance_response[@"result"], @NO);
}

// Tests that trailing `error:(NSError**)` parameters are automatically bound
// when omitted from `args` and surface populated errors.
TEST_F(EGMCPRuntimeDispatcherTest,
       AutomaticallySuppliesTrailingOutErrorPointer) {
  NSDictionary<NSString*, id>* ok_response =
      [EGMCPRuntimeDispatcher executeInvocationPayload:@{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"performOperationShouldFail:error:",
        @"args" : @[ @NO ],
        @"returnType" : @"BOOL",
      }
                                           objectStore:object_store_];
  EXPECT_NSEQ(ok_response[@"ok"], @YES);
  EXPECT_NSEQ(ok_response[@"result"], @YES);

  NSDictionary<NSString*, id>* fail_response =
      [EGMCPRuntimeDispatcher executeInvocationPayload:@{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"performOperationShouldFail:error:",
        @"args" : @[ @YES ],
        @"returnType" : @"BOOL",
      }
                                           objectStore:object_store_];
  EXPECT_NSEQ(fail_response[@"ok"], @NO);
  EXPECT_NSEQ(fail_response[@"error"], @"Simulated AppInterface failure");
  EXPECT_NSEQ(fail_response[@"result"], @NO);
  EXPECT_NSEQ(fail_response[@"outError"], (@{
                @"domain" : @"EGMCPTestErrorDomain",
                @"code" : @42,
                @"localizedDescription" : @"Simulated AppInterface failure",
              }));
}

// Tests that malformed payloads, unresolvable targets or selectors, wrong
// argument counts and unsupported return types produce error responses.
TEST_F(EGMCPRuntimeDispatcherTest, ReportsErrorsForInvalidInvocations) {
  NSString* released_handle = [object_store_ storeObject:[[NSObject alloc] init]
                                            withTypeHint:@"NSObject*"];
  ASSERT_TRUE([object_store_ releaseHandle:released_handle]);

  // Each entry is a payload followed by a substring of the expected error.
  NSArray<NSArray*>* cases = @[
    @[ @{@"selector" : @"description"}, @"requires string 'target'" ],
    @[
      @{@"target" : @42,
        @"selector" : @"description"},
      @"requires string 'target'"
    ],
    @[
      @{@"target" : @"EGMCPFakeAppInterface",
        @"selector" : @[]},
      @"requires string 'target'"
    ],
    @[
      @{@"target" : @"EGMCPMissingClass", @"selector" : @"description"},
      @"is not loaded locally or on eDO"
    ],
    @[
      @{@"target" : released_handle, @"selector" : @"description"},
      @"Unknown or expired object handle"
    ],
    @[
      @{@"target" : @"EGMCPFakeAppInterface", @"selector" : @"missing"},
      @"does not respond to selector 'missing'"
    ],
    @[
      @{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"verifyMatcher:matchesItem:",
        @"args" : @[ @"only_one_argument" ],
      },
      @"expects 2 arguments, but 1 were provided"
    ],
    @[
      @{@"target" : @"EGMCPFakeAppInterface", @"selector" : @"opaquePointer"},
      @"return value could not be converted"
    ],
    @[
      @{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"runWithOptionalBlock:",
        @"args" : @[ @"not_a_block" ],
      },
      @"Block parameters"
    ],
    @[
      @{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"fillNonErrorOutput:",
        @"args" : @[],
      },
      @"expects 1 arguments, but 0 were provided"
    ],
    @[
      @{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"classNameOfArgument:",
        @"args" : @[ @"http://[::1" ],
        @"paramTypes" : @[ @"NSURL*" ],
      },
      @"Invalid URL string"
    ],
    @[
      @{@"target" : @"EGMCPFakeAppInterface", @"selector" : @"nonFiniteNumber"},
      @"return value could not be converted"
    ],
    @[
      @{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"opaquePointer",
        @"args" : @"not_an_array",
      },
      @"'args' must be an array"
    ],
    @[
      @{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"opaquePointerWithError:",
      },
      @"Pointer failure"
    ],
  ];
  for (NSArray* test_case in cases) {
    SCOPED_TRACE(base::SysNSStringToUTF8(test_case.description));
    NSDictionary<NSString*, id>* response =
        [EGMCPRuntimeDispatcher executeInvocationPayload:test_case[0]
                                             objectStore:object_store_];
    EXPECT_NSEQ(response[@"ok"], @NO);
    EXPECT_TRUE([response[@"error"] containsString:test_case[1]]);
  }
}

// Tests that a string argument becomes an `NSURL` only when its `paramTypes`
// entry is a string naming `NSURL`, and that JSON `null` is bound as `nil`.
TEST_F(EGMCPRuntimeDispatcherTest, ConvertsArgumentsUsingParamTypes) {
  // Each entry is the argument, its `paramTypes` entry and the expected result.
  NSArray<NSArray*>* cases = @[
    @[ @"https://example.test/", @"NSURL*", @"NSURL" ],
    @[ @"https://example.test/", @"NSURLRequest*", @"other" ],
    @[ @"https://example.test/", @42, @"other" ],
    @[ [NSNull null], @"id", @"nil" ],
  ];
  for (NSArray* test_case in cases) {
    SCOPED_TRACE(base::SysNSStringToUTF8(test_case.description));
    NSDictionary<NSString*, id>* response =
        [EGMCPRuntimeDispatcher executeInvocationPayload:@{
          @"target" : @"EGMCPFakeAppInterface",
          @"selector" : @"classNameOfArgument:",
          @"args" : @[ test_case[0] ],
          @"paramTypes" : @[ test_case[1] ],
        }
                                             objectStore:object_store_];
    EXPECT_NSEQ(response[@"ok"], @YES);
    EXPECT_NSEQ(response[@"result"], test_case[2]);
  }
}

// Tests that `+introspectAllClasses` reports runner-side classes and an empty
// app-side listing when no eDO host is available.
TEST_F(EGMCPRuntimeDispatcherTest, IntrospectsRunnerClassesWithoutEDOHost) {
  NSDictionary<NSString*, id>* all_classes =
      [EGMCPRuntimeDispatcher introspectAllClasses];
  EXPECT_EQ(all_classes.count, 2u);
  EXPECT_NSEQ(
      all_classes[@"runnerClasses"][@"EGMCPFakeAppInterface"][@"className"],
      @"EGMCPFakeAppInterface");
  EXPECT_NSEQ(all_classes[@"appClasses"], @{});
}

// Tests that `NSNull` binds as `nil` for Objective-C block parameters.
TEST_F(EGMCPRuntimeDispatcherTest, BindsNullToBlockParameters) {
  NSDictionary<NSString*, id>* response =
      [EGMCPRuntimeDispatcher executeInvocationPayload:@{
        @"target" : @"EGMCPFakeAppInterface",
        @"selector" : @"runWithOptionalBlock:",
        @"args" : @[ [NSNull null] ],
        @"returnType" : @"BOOL",
      }
                                           objectStore:object_store_];
  EXPECT_NSEQ(response[@"ok"], @YES);
  EXPECT_NSEQ(response[@"result"], @YES);
}

// Tests that +1 retained return values (`new*`) do not leak once released from
// `EGMCPObjectStore`.
TEST_F(EGMCPRuntimeDispatcherTest,
       ReleasesRetainedReturnObjectsOnHandleRelease) {
  __weak id weak_matcher = nil;
  NSString* handle = nil;
  @autoreleasepool {
    NSDictionary<NSString*, id>* response =
        [EGMCPRuntimeDispatcher executeInvocationPayload:@{
          @"target" : @"EGMCPFakeAppInterface",
          @"selector" : @"newMatcherForIdentifier:",
          @"args" : @[ @"retained_matcher" ],
          @"returnType" : @"id<GREYMatcher>",
        }
                                             objectStore:object_store_];
    ASSERT_NSEQ(response[@"ok"], @YES);
    handle = response[@"result"];
    weak_matcher = [object_store_ objectForHandle:handle];
    ASSERT_NE(weak_matcher, nil);
    EXPECT_TRUE([object_store_ releaseHandle:handle]);
  }
  EXPECT_EQ(weak_matcher, nil);
}

// Tests that an object created with `alloc` and then `init` through the
// dispatcher is neither leaked nor over-released.
TEST_F(EGMCPRuntimeDispatcherTest, BalancesOwnershipForAllocAndInit) {
  __weak id weak_object = nil;
  @autoreleasepool {
    NSDictionary<NSString*, id>* alloc_response =
        [EGMCPRuntimeDispatcher executeInvocationPayload:@{
          @"target" : @"EGMCPFakeMatcherObject",
          @"selector" : @"alloc",
        }
                                             objectStore:object_store_];
    ASSERT_NSEQ(alloc_response[@"ok"], @YES);
    NSString* alloc_handle = alloc_response[@"result"];
    NSDictionary<NSString*, id>* init_response =
        [EGMCPRuntimeDispatcher executeInvocationPayload:@{
          @"target" : alloc_handle,
          @"selector" : @"init",
        }
                                             objectStore:object_store_];
    ASSERT_NSEQ(init_response[@"ok"], @YES);
    NSString* init_handle = init_response[@"result"];
    weak_object = [object_store_ objectForHandle:init_handle];
    ASSERT_NE(weak_object, nil);
    EXPECT_TRUE([object_store_ releaseHandle:alloc_handle]);
    EXPECT_NE(weak_object, nil);
    EXPECT_TRUE([object_store_ releaseHandle:init_handle]);
  }
  EXPECT_EQ(weak_object, nil);
}

}  // namespace
