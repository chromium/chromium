// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/mac/chrome_swizzle_text_input_dictation_indicator.h"

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

#include <atomic>
#include <memory>
#include <string_view>
#include <thread>

#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/no_destructor.h"
#import "components/crash/core/common/objc_zombie.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

@interface NSTextInputContext (ChromeDictationIndicatorTestSPI)
- (void)hideDictationIndicator;
- (void)_setValue:(id)value forTIProperty:(NSInteger)property;
- (void)_startObservingWindowClosure;
@end

@interface ChromeDictationTestClientView : NSView <NSTextInputClient>
@end

@implementation ChromeDictationTestClientView

- (BOOL)acceptsFirstResponder {
  return YES;
}

- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
}

- (void)doCommandBySelector:(SEL)selector {
}

- (void)setMarkedText:(id)string
        selectedRange:(NSRange)selectedRange
     replacementRange:(NSRange)replacementRange {
}

- (void)unmarkText {
}

- (NSRange)selectedRange {
  return NSMakeRange(0, 0);
}

- (NSRange)markedRange {
  return NSMakeRange(NSNotFound, 0);
}

- (BOOL)hasMarkedText {
  return NO;
}

- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range
                                               actualRange:
                                                   (NSRangePointer)actualRange {
  return nil;
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText {
  return @[];
}

- (NSRect)firstRectForCharacterRange:(NSRange)range
                         actualRange:(NSRangePointer)actualRange {
  return NSMakeRect(100, 100, 2, 16);
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
  return 0;
}

@end

namespace {

struct FakeHookState {
  std::atomic<int> hide_calls{0};
  std::atomic<int> hide_off_main_calls{0};
  std::atomic<int> set_prop_calls{0};
  std::atomic<int> set_prop_off_main_calls{0};
  std::atomic<bool> set_prop_preserved_snapshot{false};
  NSTextInputContext* __weak reentrant_target_context = nil;
  NSTextInputContext* __weak secondary_context = nil;
  bool trigger_reentrancy = false;
};

FakeHookState& GetFakeHookState() {
  static base::NoDestructor<FakeHookState> state;
  return *state;
}

}  // namespace

@interface ChromeDictationFakeOriginalDonor : NSObject
@end

@implementation ChromeDictationFakeOriginalDonor

- (void)hideDictationIndicator {
  FakeHookState& state = GetFakeHookState();
  if (![NSThread isMainThread]) {
    state.hide_off_main_calls.fetch_add(1, std::memory_order_relaxed);
  }
  state.hide_calls.fetch_add(1, std::memory_order_relaxed);

  NSTextInputContext* target = state.reentrant_target_context;
  if (state.trigger_reentrancy &&
      static_cast<id>(self) == static_cast<id>(target)) {
    state.trigger_reentrancy = false;
    [target hideDictationIndicator];
    if (NSTextInputContext* secondary = state.secondary_context) {
      [secondary hideDictationIndicator];
    }
  }
}

- (void)_setValue:(id)value forTIProperty:(NSInteger)property {
  FakeHookState& state = GetFakeHookState();
  if (![NSThread isMainThread]) {
    state.set_prop_off_main_calls.fetch_add(1, std::memory_order_relaxed);
  }
  if ([value isKindOfClass:[NSDictionary class]] &&
      [value[@"state"] isEqualToString:@"initial"]) {
    state.set_prop_preserved_snapshot.store(true, std::memory_order_relaxed);
  }
  state.set_prop_calls.fetch_add(1, std::memory_order_relaxed);
}

@end

namespace {

bool MethodTypesMatch(Class target_class, Class donor_class, SEL selector) {
  Method target_method = class_getInstanceMethod(target_class, selector);
  Method donor_method = class_getInstanceMethod(donor_class, selector);
  if (!target_method || !donor_method) {
    return false;
  }
  const char* target_types = method_getTypeEncoding(target_method);
  const char* donor_types = method_getTypeEncoding(donor_method);
  return target_types && donor_types &&
         std::string_view(target_types) == donor_types;
}

bool CanSwizzleDictationSPI() {
  Class target_class = [NSTextInputContext class];
  Class donor_class = [ChromeSwizzleTextInputDictationIndicator class];
  return MethodTypesMatch(target_class, donor_class,
                          @selector(hideDictationIndicator)) &&
         MethodTypesMatch(target_class, donor_class,
                          @selector(_setValue:forTIProperty:));
}

void DrainMainQueue() {
  std::atomic<bool> drained{false};
  std::atomic<bool>* drained_ptr = &drained;
  dispatch_async(dispatch_get_main_queue(), ^{
    drained_ptr->store(true, std::memory_order_release);
  });
  while (!drained.load(std::memory_order_acquire)) {
    @autoreleasepool {
      CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, true);
    }
  }
}

class ChromeSwizzleTextInputDictationIndicatorTest : public testing::Test {
 protected:
  void SetUp() override {
    [NSApplication sharedApplication];
    was_installed_ =
        [ChromeSwizzleTextInputDictationIndicator isInstalledForTesting];
    [ChromeSwizzleTextInputDictationIndicator uninstallForTesting];
  }

  void TearDown() override {
    DrainMainQueue();
    [ChromeSwizzleTextInputDictationIndicator uninstallForTesting];
    if (was_installed_) {
      [ChromeSwizzleTextInputDictationIndicator install];
    }
  }

 private:
  BOOL was_installed_ = NO;
};

TEST_F(ChromeSwizzleTextInputDictationIndicatorTest,
       InstallIsIdempotentAndUninstallRestoresState) {
  if (!CanSwizzleDictationSPI()) {
    GTEST_SKIP() << "NSTextInputContext dictation SPI not present on this OS.";
  }

  Class target_class = [NSTextInputContext class];
  Method hide_method =
      class_getInstanceMethod(target_class, @selector(hideDictationIndicator));
  Method set_prop_method = class_getInstanceMethod(
      target_class, @selector(_setValue:forTIProperty:));
  const IMP original_hide_imp = method_getImplementation(hide_method);
  const IMP original_set_prop_imp = method_getImplementation(set_prop_method);

  EXPECT_FALSE(
      [ChromeSwizzleTextInputDictationIndicator isInstalledForTesting]);
  [ChromeSwizzleTextInputDictationIndicator install];
  EXPECT_TRUE([ChromeSwizzleTextInputDictationIndicator isInstalledForTesting]);

  const IMP swizzled_hide_imp = method_getImplementation(hide_method);
  const IMP swizzled_set_prop_imp = method_getImplementation(set_prop_method);
  EXPECT_NE(original_hide_imp, swizzled_hide_imp);
  EXPECT_NE(original_set_prop_imp, swizzled_set_prop_imp);

  [ChromeSwizzleTextInputDictationIndicator install];
  EXPECT_TRUE([ChromeSwizzleTextInputDictationIndicator isInstalledForTesting]);
  EXPECT_EQ(swizzled_hide_imp, method_getImplementation(hide_method));
  EXPECT_EQ(swizzled_set_prop_imp, method_getImplementation(set_prop_method));

  [ChromeSwizzleTextInputDictationIndicator uninstallForTesting];
  EXPECT_FALSE(
      [ChromeSwizzleTextInputDictationIndicator isInstalledForTesting]);
  EXPECT_EQ(original_hide_imp, method_getImplementation(hide_method));
  EXPECT_EQ(original_set_prop_imp, method_getImplementation(set_prop_method));
}

TEST_F(ChromeSwizzleTextInputDictationIndicatorTest,
       SerializesOffMainThreadCallsAndPreventsSameContextReentrancy) {
  if (!CanSwizzleDictationSPI()) {
    GTEST_SKIP() << "NSTextInputContext dictation SPI not present on this OS.";
  }

  Class target_class = [NSTextInputContext class];
  FakeHookState& state = GetFakeHookState();
  state.hide_calls.store(0);
  state.hide_off_main_calls.store(0);
  state.set_prop_calls.store(0);
  state.set_prop_off_main_calls.store(0);
  state.set_prop_preserved_snapshot.store(false);
  absl::Cleanup reset_reentrancy = [&state] {
    state.reentrant_target_context = nil;
    state.secondary_context = nil;
    state.trigger_reentrancy = false;
  };

  auto fake_hide = std::make_unique<base::apple::ScopedObjCClassSwizzler>(
      target_class, [ChromeDictationFakeOriginalDonor class],
      @selector(hideDictationIndicator));
  auto fake_set_prop = std::make_unique<base::apple::ScopedObjCClassSwizzler>(
      target_class, [ChromeDictationFakeOriginalDonor class],
      @selector(_setValue:forTIProperty:));

  [ChromeSwizzleTextInputDictationIndicator install];
  absl::Cleanup uninstall_production_swizzle = [] {
    [ChromeSwizzleTextInputDictationIndicator uninstallForTesting];
  };
  ASSERT_TRUE([ChromeSwizzleTextInputDictationIndicator isInstalledForTesting]);

  ChromeDictationTestClientView* view1 = [[ChromeDictationTestClientView alloc]
      initWithFrame:NSMakeRect(0, 0, 100, 100)];
  ChromeDictationTestClientView* view2 = [[ChromeDictationTestClientView alloc]
      initWithFrame:NSMakeRect(0, 0, 100, 100)];
  NSTextInputContext* context1 = [view1 inputContext];
  NSTextInputContext* context2 = [view2 inputContext];
  ASSERT_TRUE(context1);
  ASSERT_TRUE(context2);

  // Use a dedicated OS thread (dispatch_sync can execute inline on the calling
  // thread) and verify neither original IMP runs before DrainMainQueue().
  std::atomic<bool> ran_off_main{false};
  std::thread worker([context1, &ran_off_main] {
    @autoreleasepool {
      ran_off_main.store(![NSThread isMainThread], std::memory_order_relaxed);
      NSMutableDictionary* mutable_value =
          [@{@"state" : @"initial"} mutableCopy];
      [context1 _setValue:mutable_value forTIProperty:15];
      mutable_value[@"state"] = @"mutated";
      [context1 hideDictationIndicator];
    }
  });
  worker.join();

  EXPECT_TRUE(ran_off_main.load());
  EXPECT_EQ(0, state.set_prop_calls.load());
  EXPECT_EQ(0, state.hide_calls.load());

  DrainMainQueue();

  EXPECT_EQ(1, state.set_prop_calls.load());
  EXPECT_EQ(0, state.set_prop_off_main_calls.load());
  EXPECT_TRUE(state.set_prop_preserved_snapshot.load());
  EXPECT_EQ(1, state.hide_calls.load());
  EXPECT_EQ(0, state.hide_off_main_calls.load());

  state.hide_calls.store(0);
  state.reentrant_target_context = context1;
  state.secondary_context = context2;
  state.trigger_reentrancy = true;

  [context1 hideDictationIndicator];

  EXPECT_EQ(2, state.hide_calls.load());
}

TEST_F(ChromeSwizzleTextInputDictationIndicatorTest,
       PreventsZombieCrashUnderConcurrentDeactivation) {
  Class target_class = [NSTextInputContext class];
  if (!CanSwizzleDictationSPI() ||
      ![target_class
          instancesRespondToSelector:@selector(_startObservingWindowClosure)]) {
    GTEST_SKIP() << "Required NSTextInputContext SPIs not available.";
  }

  [ChromeSwizzleTextInputDictationIndicator install];
  ASSERT_TRUE([ChromeSwizzleTextInputDictationIndicator isInstalledForTesting]);

  ASSERT_TRUE(ObjcEvilDoers::ZombieEnable(true, 10000));
  absl::Cleanup disable_zombies = [] { ObjcEvilDoers::ZombieDisable(); };

  @autoreleasepool {
    NSWindow* window =
        [[NSWindow alloc] initWithContentRect:NSMakeRect(-2000, -2000, 200, 150)
                                    styleMask:NSWindowStyleMaskTitled
                                      backing:NSBackingStoreBuffered
                                        defer:NO];
    [window setReleasedWhenClosed:NO];
    absl::Cleanup close_window = [window] { [window close]; };
    ChromeDictationTestClientView* client =
        [[ChromeDictationTestClientView alloc]
            initWithFrame:NSMakeRect(0, 0, 200, 150)];
    [window setContentView:client];
    NSTextInputContext* context = [client inputContext];
    ASSERT_TRUE(context);

    dispatch_queue_t bg = dispatch_queue_create(
        "chrome.dictation.concurrent.bg", DISPATCH_QUEUE_CONCURRENT);
    std::atomic<int> off_main_dispatches{0};
    std::atomic<int>* off_main_ptr = &off_main_dispatches;

    for (int iter = 0; iter < 400; ++iter) {
      @autoreleasepool {
        [context _startObservingWindowClosure];
        [context _setValue:@{@"languages" : @[ @"en-US" ]} forTIProperty:15];
      }

      dispatch_async(bg, ^{
        @autoreleasepool {
          if (![NSThread isMainThread]) {
            off_main_ptr->fetch_add(1, std::memory_order_relaxed);
          }
          [context hideDictationIndicator];
        }
      });
      if ((iter % 4) == 0) {
        dispatch_async(bg, ^{
          @autoreleasepool {
            if (![NSThread isMainThread]) {
              off_main_ptr->fetch_add(1, std::memory_order_relaxed);
            }
            [context _setValue:@{
              @"languages" : @[ @"en-US" ]
            }
                 forTIProperty:15];
            [context hideDictationIndicator];
          }
        });
      }

      @autoreleasepool {
        [window resignKeyWindow];
        dispatch_barrier_sync(bg, ^{
                              });
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true);
      }
    }

    EXPECT_GT(off_main_dispatches.load(), 0);
    DrainMainQueue();
    std::move(close_window).Invoke();
    DrainMainQueue();
  }
}

}  // namespace
