// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/additional_navigation_params.h"

#include <optional>
#include <utility>

#include "base/android/jni_string.h"
#include "base/android/unguessable_token_android.h"
#include "base/memory/scoped_refptr.h"
#include "content/common/android/child_process_id.h"
#include "content/public/browser/initiator_navigation_state.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {

struct InitiatorNavigationStateWrapper {
  explicit InitiatorNavigationStateWrapper(
      scoped_refptr<InitiatorNavigationState> state)
      : state(std::move(state)) {}
  ~InitiatorNavigationStateWrapper() = default;

  scoped_refptr<InitiatorNavigationState> state;
};

}  // namespace content

#include "content/public/android/content_jni_headers/AdditionalNavigationParamsImpl_jni.h"

namespace content {

jni_zero::ScopedJavaLocalRef<JAdditionalNavigationParams>
CreateJavaAdditionalNavigationParams(
    JNIEnv* env,
    const std::optional<blink::LocalFrameToken>& initiator_frame_token,
    ChildProcessId initiator_process_id,
    scoped_refptr<InitiatorNavigationState> initiator_navigation_state) {
  jni_zero::JniUniquePtr<InitiatorNavigationStateWrapper> wrapper;
  if (initiator_navigation_state) {
    wrapper = jni_zero::MakeUnique<InitiatorNavigationStateWrapper>(
        std::move(initiator_navigation_state));
  }
  // JNI mirror types have a flat hierarchy, so upcast to the interface type.
  return AdditionalNavigationParamsImplJni::New(
             env,
             initiator_frame_token ? std::optional<base::UnguessableToken>(
                                         initiator_frame_token->value())
                                   : std::nullopt,
             initiator_process_id, std::move(wrapper))
      .As<JAdditionalNavigationParams>();
}

std::optional<blink::LocalFrameToken>
GetInitiatorFrameTokenFromJavaAdditionalNavigationParams(
    JNIEnv* env,
    jni_zero::JavaRef<JAdditionalNavigationParams> j_object) {
  if (!j_object) {
    return std::nullopt;
  }
  // AdditionalNavigationParamsImpl is the only implementation.
  std::optional<base::UnguessableToken> optional_token =
      j_object.As<JAdditionalNavigationParamsImpl>()->getInitiatorFrameToken(
          env);
  if (optional_token) {
    return blink::LocalFrameToken(optional_token.value());
  }
  return std::nullopt;
}

content::ChildProcessId GetInitiatorProcessIdFromJavaAdditionalNavigationParams(
    JNIEnv* env,
    jni_zero::JavaRef<JAdditionalNavigationParams> j_object) {
  if (!j_object) {
    return content::ChildProcessId();
  }
  return j_object.As<JAdditionalNavigationParamsImpl>()->getInitiatorProcessId(
      env);
}

scoped_refptr<InitiatorNavigationState>
TakeNativeStateFromJavaAdditionalNavigationParams(
    JNIEnv* env,
    jni_zero::JavaRef<JAdditionalNavigationParams> j_object) {
  if (!j_object) {
    return nullptr;
  }
  jni_zero::JavaRef<JAdditionalNavigationParamsImpl> impl =
      j_object.As<JAdditionalNavigationParamsImpl>();
  InitiatorNavigationStateWrapper* wrapper = impl->getNativeWrapper(env);
  scoped_refptr<InitiatorNavigationState> state =
      wrapper ? std::move(wrapper->state) : nullptr;
  impl->destroy(env);
  return state;
}

void DestroyJavaAdditionalNavigationParams(
    JNIEnv* env,
    jni_zero::JavaRef<JAdditionalNavigationParams> j_object) {
  if (!j_object) {
    return;
  }
  j_object.As<JAdditionalNavigationParamsImpl>()->destroy(env);
}

}  // namespace content

DEFINE_JNI(AdditionalNavigationParamsImpl)
