// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/split_tabs/android/split_tab_id_jni_conversion.h"

#include "base/android/token_android.h"
#include "base/token.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/split_tabs/split_tabs_jni_headers/SplitTabId_jni.h"
#include "components/tab_groups/tab_groups_jni_headers/TokenId_jni.h"

namespace jni_zero {

split_tabs::SplitTabId
FromJniTrait<split_tabs::SplitTabId, JSplitTabId>::Convert(
    JNIEnv* env,
    JavaRef<JSplitTabId> j_object) {
  // SplitTabId extends TokenId, and generated mirror types are flat.
  return split_tabs::SplitTabId::FromRawToken(
      j_object.As<JTokenId>()->getToken(env));
}

ScopedJavaLocalRef<JSplitTabId>
ToJniTrait<JSplitTabId, split_tabs::SplitTabId>::Convert(
    JNIEnv* env,
    const split_tabs::SplitTabId& split_tab_id) {
  return SplitTabIdJni::fromRawToken(env, split_tab_id.token());
}

}  // namespace jni_zero
