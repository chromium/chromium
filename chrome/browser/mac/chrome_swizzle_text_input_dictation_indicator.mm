// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/mac/chrome_swizzle_text_input_dictation_indicator.h"

#import <AppKit/AppKit.h>
#import <dispatch/dispatch.h>
#import <objc/runtime.h>

#include <cstdint>
#include <memory>
#include <string_view>

#include "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/containers/flat_set.h"
#include "base/no_destructor.h"
#import "chrome/browser/mac/nsprocessinfo_additions.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

@interface NSTextInputContext (ChromeDictationIndicatorSPI)
- (void)hideDictationIndicator;
- (void)_setValue:(id)value forTIProperty:(NSInteger)property;
@end

namespace {

struct SwizzlerState {
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler>
      hide_dictation_indicator_swizzler;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler>
      set_ti_property_swizzler;
  base::flat_set<uintptr_t> active_hide_contexts;
};

SwizzlerState& GetSwizzlerState() {
  static base::NoDestructor<SwizzlerState> state;
  return *state;
}

bool CanSafelySwizzle(Class target_class, Class swizzle_class, SEL selector) {
  Method target_method = class_getInstanceMethod(target_class, selector);
  Method swizzle_method = class_getInstanceMethod(swizzle_class, selector);
  if (!target_method || !swizzle_method) {
    return false;
  }
  const char* target_types = method_getTypeEncoding(target_method);
  const char* swizzle_types = method_getTypeEncoding(swizzle_method);
  return target_types && swizzle_types &&
         std::string_view(target_types) == swizzle_types;
}

}  // namespace

@implementation ChromeSwizzleTextInputDictationIndicator

- (void)hideDictationIndicator {
  if (![NSThread isMainThread]) {
    NSTextInputContext* context =
        base::apple::ObjCCast<NSTextInputContext>(self);
    if (!context) {
      return;
    }
    dispatch_async(dispatch_get_main_queue(), ^{
      [context hideDictationIndicator];
    });
    return;
  }

  SwizzlerState& state = GetSwizzlerState();
  if (!state.hide_dictation_indicator_swizzler) {
    return;
  }

  const uintptr_t context_key =
      reinterpret_cast<uintptr_t>((__bridge const void*)self);
  if (!state.active_hide_contexts.insert(context_key).second) {
    return;
  }
  absl::Cleanup remove_active = [&state, context_key] {
    state.active_hide_contexts.erase(context_key);
  };
  state.hide_dictation_indicator_swizzler->InvokeOriginal<void>(self, _cmd);
}

- (void)_setValue:(id)value forTIProperty:(NSInteger)property {
  if (![NSThread isMainThread]) {
    NSTextInputContext* context =
        base::apple::ObjCCast<NSTextInputContext>(self);
    if (!context) {
      return;
    }
    // Copy mutable property containers before hopping threads.
    id captured_value =
        [value conformsToProtocol:@protocol(NSCopying)] ? [value copy] : value;
    dispatch_async(dispatch_get_main_queue(), ^{
      [context _setValue:captured_value forTIProperty:property];
    });
    return;
  }

  SwizzlerState& state = GetSwizzlerState();
  if (!state.set_ti_property_swizzler) {
    return;
  }
  state.set_ti_property_swizzler->InvokeOriginal<void, id, NSInteger>(
      self, _cmd, value, property);
}

+ (void)install {
  CHECK([[NSProcessInfo processInfo] cr_isMainBrowserOrTestProcess]);
  CHECK([NSThread isMainThread]);

  SwizzlerState& state = GetSwizzlerState();
  if (state.hide_dictation_indicator_swizzler ||
      state.set_ti_property_swizzler) {
    return;
  }

  Class target_class = [NSTextInputContext class];
  Class swizzle_class = [ChromeSwizzleTextInputDictationIndicator class];

  SEL hide_sel = @selector(hideDictationIndicator);
  if (CanSafelySwizzle(target_class, swizzle_class, hide_sel)) {
    state.hide_dictation_indicator_swizzler =
        std::make_unique<base::apple::ScopedObjCClassSwizzler>(
            target_class, swizzle_class, hide_sel);
  }

  SEL set_prop_sel = @selector(_setValue:forTIProperty:);
  if (CanSafelySwizzle(target_class, swizzle_class, set_prop_sel)) {
    state.set_ti_property_swizzler =
        std::make_unique<base::apple::ScopedObjCClassSwizzler>(
            target_class, swizzle_class, set_prop_sel);
  }
}

+ (BOOL)isInstalledForTesting {
  CHECK_IS_TEST();
  CHECK([NSThread isMainThread]);
  SwizzlerState& state = GetSwizzlerState();
  return state.hide_dictation_indicator_swizzler != nullptr ||
         state.set_ti_property_swizzler != nullptr;
}

+ (void)uninstallForTesting {
  CHECK_IS_TEST();
  CHECK([NSThread isMainThread]);
  SwizzlerState& state = GetSwizzlerState();
  state.set_ti_property_swizzler.reset();
  state.hide_dictation_indicator_swizzler.reset();
  state.active_hide_contexts.clear();
}

@end
