// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This is a "No Compile Test" suite.
// http://dev.chromium.org/developers/testing/no-compile-tests

#include <tuple>

#include "base/android/scoped_java_ref.h"
#include "base/functional/bind.h"

namespace base::android {

void BindNonOwningJavaRef(JavaRef<jobject> obj,
                          const JavaRef<jstring>& str,
                          JavaRef<JArray<jstring>> arr) {
  std::ignore = BindOnce([](JavaRef<jobject>) {}, obj);  // expected-error@*:* {{JavaRef<T> is a non-owning reference and cannot be bound in a callback. Bind ScopedJavaGlobalRef<T> instead.}}
  std::ignore = BindRepeating([](const JavaRef<jstring>&) {}, str);  // expected-error@*:* {{JavaRef<T> is a non-owning reference and cannot be bound in a callback. Bind ScopedJavaGlobalRef<T> instead.}}
  std::ignore = BindOnce([](JavaRef<JArray<jstring>>) {}, arr);  // expected-error@*:* {{JavaRef<T> is a non-owning reference and cannot be bound in a callback. Bind ScopedJavaGlobalRef<T> instead.}}
}

}  // namespace base::android
