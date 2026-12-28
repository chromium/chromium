// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/mac/chrome_swizzle_persistent_ui_flush.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <objc/runtime.h>

#include <memory>
#include <string_view>

#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/no_destructor.h"
#import "chrome/browser/mac/nsprocessinfo_additions.h"

@interface ChromeSwizzlePersistentUIFlush ()
- (void)flushAllChanges;
@end

namespace {

std::unique_ptr<base::apple::ScopedObjCClassSwizzler>& GetSwizzler() {
  static base::NoDestructor<
      std::unique_ptr<base::apple::ScopedObjCClassSwizzler>>
      swizzler;
  return *swizzler;
}

bool CanSafelySwizzle(Class target_class, Class swizzle_class, SEL selector) {
  if (!target_class) {
    return false;
  }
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

void InstallOnClass(Class target_class) {
  CHECK([[NSProcessInfo processInfo] cr_isMainBrowserOrTestProcess]);
  CHECK([NSThread isMainThread]);

  auto& swizzler = GetSwizzler();
  if (swizzler) {
    return;
  }

  Class swizzle_class = [ChromeSwizzlePersistentUIFlush class];
  SEL selector = @selector(flushAllChanges);
  if (!CanSafelySwizzle(target_class, swizzle_class, selector)) {
    return;
  }

  swizzler = std::make_unique<base::apple::ScopedObjCClassSwizzler>(
      target_class, swizzle_class, selector);
}

}  // namespace

@implementation ChromeSwizzlePersistentUIFlush

- (void)flushAllChanges {
  if (!NSApp.delegate) {
    return;
  }
  auto& swizzler = GetSwizzler();
  if (!swizzler) {
    return;
  }
  swizzler->InvokeOriginal<void>(self, _cmd);
}

+ (void)install {
  CHECK([[NSProcessInfo processInfo] cr_isMainBrowserOrTestProcess]);
  CHECK([NSThread isMainThread]);

  if (@available(macOS 14, *)) {
    return;
  }
  InstallOnClass(NSClassFromString(@"NSPersistentUIManager"));
}

+ (void)installForClassForTesting:(Class)targetClass {
  CHECK_IS_TEST();
  InstallOnClass(targetClass);
}

+ (BOOL)isInstalledForTesting {
  CHECK_IS_TEST();
  CHECK([NSThread isMainThread]);
  return GetSwizzler() != nullptr;
}

+ (void)uninstallForTesting {
  CHECK_IS_TEST();
  CHECK([NSThread isMainThread]);
  GetSwizzler().reset();
}

@end
