// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/mac/chrome_swizzle_persistent_ui_flush.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <objc/runtime.h>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

@interface ChromePersistentUIFlushTestManager : NSObject
@property(nonatomic, readonly) int flushCount;
- (void)flushAllChanges;
@end

@implementation ChromePersistentUIFlushTestManager

@synthesize flushCount = _flushCount;

- (void)flushAllChanges {
  _flushCount++;
}

@end

@interface ChromePersistentUIFlushIncompatibleManager : NSObject
- (BOOL)flushAllChanges;
@end

@implementation ChromePersistentUIFlushIncompatibleManager

- (BOOL)flushAllChanges {
  return YES;
}

@end

@interface ChromePersistentUIFlushTestDelegate
    : NSObject <NSApplicationDelegate>
@end

@implementation ChromePersistentUIFlushTestDelegate
@end

namespace {

class ChromeSwizzlePersistentUIFlushTest : public testing::Test {
 protected:
  void SetUp() override {
    was_installed_ = [ChromeSwizzlePersistentUIFlush isInstalledForTesting];
    [ChromeSwizzlePersistentUIFlush uninstallForTesting];
  }

  void TearDown() override {
    [ChromeSwizzlePersistentUIFlush uninstallForTesting];
    if (was_installed_) {
      [ChromeSwizzlePersistentUIFlush install];
    }
  }

 private:
  BOOL was_installed_ = NO;
};

// Verifies that `+install` is a no-op on macOS 14+ (where AppKit auto-enables
// secure restorable state coding) and installs on macOS 13 (where
// `NSPersistentUIManager`'s `-flushAllChanges` is swizzled).
TEST_F(ChromeSwizzlePersistentUIFlushTest, InstallMatchesOSVersion) {
  EXPECT_FALSE([ChromeSwizzlePersistentUIFlush isInstalledForTesting]);
  [ChromeSwizzlePersistentUIFlush install];
  if (@available(macOS 14, *)) {
    EXPECT_FALSE([ChromeSwizzlePersistentUIFlush isInstalledForTesting]);
  } else {
    EXPECT_TRUE([ChromeSwizzlePersistentUIFlush isInstalledForTesting]);
  }
}

// Verifies that installing the swizzle on a target class is idempotent, skips
// `-flushAllChanges` while `NSApp.delegate` is nil, forwards to the original
// implementation once `NSApp.delegate` is non-nil, and restores the original
// implementation on uninstall.
TEST_F(ChromeSwizzlePersistentUIFlushTest,
       SkipsFlushWithoutAppDelegateAndForwardsWithDelegate) {
  ASSERT_NE(NSApp, nil);

  // Declared before `restore_delegate` with precise lifetime so ARC keeps
  // `test_delegate` alive (as `NSApp.delegate` is weak) until after
  // `restore_delegate` resets `NSApp.delegate`.
  ChromePersistentUIFlushTestDelegate* test_delegate
      NS_VALID_UNTIL_END_OF_SCOPE =
          [[ChromePersistentUIFlushTestDelegate alloc] init];
  id<NSApplicationDelegate> saved_delegate = NSApp.delegate;
  absl::Cleanup restore_delegate = [saved_delegate] {
    NSApp.delegate = saved_delegate;
  };

  Class target_class = [ChromePersistentUIFlushTestManager class];
  Method flush_method =
      class_getInstanceMethod(target_class, @selector(flushAllChanges));
  const IMP original_imp = method_getImplementation(flush_method);

  [ChromeSwizzlePersistentUIFlush installForClassForTesting:target_class];
  ASSERT_TRUE([ChromeSwizzlePersistentUIFlush isInstalledForTesting]);
  const IMP swizzled_imp = method_getImplementation(flush_method);
  EXPECT_NE(original_imp, swizzled_imp);

  // Calling install again while already installed must be a no-op.
  [ChromeSwizzlePersistentUIFlush installForClassForTesting:target_class];
  EXPECT_EQ(swizzled_imp, method_getImplementation(flush_method));

  ChromePersistentUIFlushTestManager* manager =
      [[ChromePersistentUIFlushTestManager alloc] init];

  // With no application delegate, `-flushAllChanges` must be skipped.
  NSApp.delegate = nil;
  [manager flushAllChanges];
  EXPECT_EQ(0, manager.flushCount);

  // Once an application delegate is installed, `-flushAllChanges` must forward
  // to the original implementation.
  NSApp.delegate = test_delegate;
  [manager flushAllChanges];
  EXPECT_EQ(1, manager.flushCount);

  // Uninstalling must restore the original implementation, so calling
  // `-flushAllChanges` with a nil delegate runs the original again.
  [ChromeSwizzlePersistentUIFlush uninstallForTesting];
  EXPECT_FALSE([ChromeSwizzlePersistentUIFlush isInstalledForTesting]);
  EXPECT_EQ(original_imp, method_getImplementation(flush_method));

  NSApp.delegate = nil;
  [manager flushAllChanges];
  EXPECT_EQ(2, manager.flushCount);
}

// Verifies that installation safely declines to swizzle when the target class
// is Nil, does not implement `-flushAllChanges`, or implements it with an
// incompatible type encoding.
TEST_F(ChromeSwizzlePersistentUIFlushTest,
       SkipsInstallWhenTargetMethodMissingOrIncompatible) {
  [ChromeSwizzlePersistentUIFlush installForClassForTesting:Nil];
  EXPECT_FALSE([ChromeSwizzlePersistentUIFlush isInstalledForTesting]);

  [ChromeSwizzlePersistentUIFlush installForClassForTesting:[NSObject class]];
  EXPECT_FALSE([ChromeSwizzlePersistentUIFlush isInstalledForTesting]);

  [ChromeSwizzlePersistentUIFlush
      installForClassForTesting:[ChromePersistentUIFlushIncompatibleManager
                                    class]];
  EXPECT_FALSE([ChromeSwizzlePersistentUIFlush isInstalledForTesting]);
}

}  // namespace
