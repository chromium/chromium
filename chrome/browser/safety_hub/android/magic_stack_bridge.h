// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFETY_HUB_ANDROID_MAGIC_STACK_BRIDGE_H_
#define CHROME_BROWSER_SAFETY_HUB_ANDROID_MAGIC_STACK_BRIDGE_H_

#include <jni.h>

#include "chrome/browser/safety_hub/android/jni_headers/MagicStackEntry_shared_jni.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {

template <>
struct ToJniTrait<JMagicStackEntry, MenuNotificationEntry> {
  static ScopedJavaLocalRef<JMagicStackEntry> Convert(
      JNIEnv* env,
      const MenuNotificationEntry& obj);
};

}  // namespace jni_zero

#endif  // CHROME_BROWSER_SAFETY_HUB_ANDROID_MAGIC_STACK_BRIDGE_H_
