// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This is a "No Compile Test" suite.
// http://dev.chromium.org/developers/testing/no-compile-tests

#include <tuple>

#include "base/functional/bind.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base::android {

void BindNonOwningJavaRef(jni_zero::JavaRef<jobject> obj,
                          const jni_zero::JavaRef<jstring>& str,
                          jni_zero::JavaRef<JArray<jstring>> arr) {
  std::ignore = BindOnce([](jni_zero::JavaRef<jobject>) {}, obj);  // expected-error@*:* {{JavaRef<T> is a non-owning reference and cannot be bound in a callback. Bind ScopedJavaGlobalRef<T> instead.}}
  std::ignore = BindRepeating([](const jni_zero::JavaRef<jstring>&) {}, str);  // expected-error@*:* {{JavaRef<T> is a non-owning reference and cannot be bound in a callback. Bind ScopedJavaGlobalRef<T> instead.}}
  std::ignore = BindOnce([](jni_zero::JavaRef<JArray<jstring>>) {}, arr);  // expected-error@*:* {{JavaRef<T> is a non-owning reference and cannot be bound in a callback. Bind ScopedJavaGlobalRef<T> instead.}}
}

}  // namespace base::android
