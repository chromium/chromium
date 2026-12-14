// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/omnibox/omt_prefetch/suggestions_omt_input_anchor.h"

#include <android/input.h>
#include <android/looper.h>
#include <dlfcn.h>
#include <jni.h>

#include <algorithm>
#include <memory>
#include <utility>

#include "base/android/android_input_receiver_compat.h"
#include "base/android/callback_android.h"
#include "base/android/scoped_input_event.h"
#include "base/android/scoped_java_ref.h"
#include "base/check.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/omnibox/jni_headers/SuggestionsOmtInputAnchor_jni.h"

namespace {

using pASurfaceControl_fromJava = ASurfaceControl* (*)(JNIEnv*, jobject);
using pASurfaceControl_release = void (*)(ASurfaceControl*);

// Dynamically resolves Android NDK ASurfaceControl functions from libandroid.so
// with thread-safe static initialization (ASurfaceControl_fromJava requires API
// 34+, above Chrome's minSdkVersion).
struct SurfaceControlCompat {
  pASurfaceControl_fromJava from_java_fn = nullptr;
  pASurfaceControl_release release_fn = nullptr;

  static const SurfaceControlCompat& Get() {
    static const SurfaceControlCompat instance = []() {
      SurfaceControlCompat compat;
      if (void* main_dl_handle = dlopen("libandroid.so", RTLD_NOW)) {
        compat.from_java_fn = reinterpret_cast<pASurfaceControl_fromJava>(
            dlsym(main_dl_handle, "ASurfaceControl_fromJava"));
        compat.release_fn = reinterpret_cast<pASurfaceControl_release>(
            dlsym(main_dl_handle, "ASurfaceControl_release"));
      }
      return compat;
    }();
    return instance;
  }
};

}  // namespace

namespace omnibox {

ScopedSurfaceControl::ScopedSurfaceControl(ASurfaceControl* surface_control)
    : surface_control(surface_control) {
  CHECK(this->surface_control);
  CHECK(SurfaceControlCompat::Get().release_fn);
}

ScopedSurfaceControl::~ScopedSurfaceControl() {
  // ASurfaceControl_release decrements android::SurfaceControl's atomic RefBase
  // strong count and has no thread affinity, so acquiring on the UI thread and
  // releasing on OmniboxOmtInputThread is safe.
  SurfaceControlCompat::Get().release_fn(surface_control);
}

OmtInputReceiverState::OmtInputReceiverState() = default;
OmtInputReceiverState::~OmtInputReceiverState() {
  if (!base::AndroidInputReceiverCompat::IsSupportAvailable()) {
    return;
  }
  const auto& compat = base::AndroidInputReceiverCompat::GetInstance();
  if (input_receiver) {
    compat.AInputReceiver_releaseFn(input_receiver);
  }
  if (callbacks) {
    compat.AInputReceiverCallbacks_releaseFn(callbacks);
  }
}

bool ProcessMotionEvent(void* context,
                        int32_t event_type,
                        int32_t action,
                        int64_t event_time_ns,
                        bool trigger_transfer) {
  // Filter out non-motion events.
  if (event_type != AINPUT_EVENT_TYPE_MOTION) {
    return false;
  }

  int32_t masked_action = action & AMOTION_EVENT_ACTION_MASK;
  if (masked_action == AMOTION_EVENT_ACTION_HOVER_ENTER ||
      masked_action == AMOTION_EVENT_ACTION_HOVER_MOVE) {
    auto* state = static_cast<OmtInputReceiverState*>(context);
    if (!state || !state->hover_callback) {
      return false;
    }
    state->hover_callback.Run();
    return true;
  }

  // Intercept touch DOWN natively to log latency metrics and trigger transfer.
  if (masked_action != AMOTION_EVENT_ACTION_DOWN) {
    return false;
  }

  // Calculate elapsed duration from hardware touch timestamp to background
  // execution. Clamped to 0ms to guard against synthetic events or timestamp
  // precision differences.
  base::TimeDelta delay = std::max(
      base::TimeDelta(), base::TimeTicks::Now() -
                             base::TimeTicks::FromJavaNanoTime(event_time_ns));
  base::UmaHistogramTimes("Android.Omnibox.OMTPrefetch.TouchDownDelay", delay);

  if (trigger_transfer) {
    auto* state = static_cast<OmtInputReceiverState*>(context);
    if (!state) {
      return false;
    }
    JNIEnv* env = jni_zero::AttachCurrentThread();
    // Transfer the touch gesture focus back to the main Chrome window to
    // continue normal touch dispatch.
    Java_SuggestionsOmtInputAnchor_transferTouch(env, state->overlay_token,
                                                 state->main_window_token,
                                                 state->transfer_callback);
  }

  return true;
}

bool OnMotionEvent(void* context, AInputEvent* motion_event) {
  int32_t event_type = AInputEvent_getType(motion_event);
  int32_t action = AMotionEvent_getAction(motion_event);
  int64_t event_time_ns = AMotionEvent_getEventTime(motion_event);
  return ProcessMotionEvent(context, event_type, action, event_time_ns);
}

}  // namespace omnibox

// Acquires a native ASurfaceControl strong reference from a valid Java
// SurfaceControl. Must be called synchronously on the UI thread immediately
// after verifying SurfaceControl.isValid(): AOSP ASurfaceControl_fromJava
// fatally aborts (SIGABRT) rather than returning nullptr if SurfaceView
// teardown has zeroed SurfaceControl.mNativeObject.
static jni_zero::JniUniquePtr<omnibox::ScopedSurfaceControl>
JNI_SuggestionsOmtInputAnchor_AcquireSurfaceControl(
    JNIEnv* env,
    const jni_zero::JavaRef<::android::view::JSurfaceControl>&
        surface_control) {
  if (!base::AndroidInputReceiverCompat::IsSupportAvailable()) {
    return nullptr;
  }
  const auto& compat = SurfaceControlCompat::Get();
  if (!compat.from_java_fn || !compat.release_fn) {
    return nullptr;
  }
  ASurfaceControl* native_sc = compat.from_java_fn(env, surface_control.obj());
  if (!native_sc) {
    return nullptr;
  }
  return jni_zero::MakeUnique<omnibox::ScopedSurfaceControl>(native_sc);
}

// Registers the background thread input receiver to intercept touches on the
// suggestions overlay. Should be called on the background HandlerThread when
// the overlay surface is created.
// Returns an owned JniUniquePtr<OmtInputReceiverState> to Java, or nullptr if
// registration fails.
static jni_zero::JniUniquePtr<omnibox::OmtInputReceiverState>
JNI_SuggestionsOmtInputAnchor_RegisterInputReceiver(
    JNIEnv* env,
    omnibox::ScopedSurfaceControl* surface_control,
    const jni_zero::JavaRef<::android::window::JInputTransferToken>&
        main_window_token,
    const jni_zero::JavaRef<jobject>& on_touch_transferred,
    base::RepeatingClosure on_hover_detected) {
  if (!base::AndroidInputReceiverCompat::IsSupportAvailable()) {
    return nullptr;
  }

  const auto& compat = base::AndroidInputReceiverCompat::GetInstance();
  ALooper* native_looper = ALooper_forThread();
  if (!native_looper) {
    native_looper = ALooper_prepare(0);
  }
  if (!native_looper) {
    return nullptr;
  }

  // Heap-allocated to persist across asynchronous input event callbacks on the
  // background thread until destroyed via JniUniquePtr. Its address is passed
  // as context to AInputReceiverCallbacks and returned to Java as an owned
  // lifecycle handle.
  auto state = std::make_unique<omnibox::OmtInputReceiverState>();

  AInputReceiverCallbacks* callbacks =
      compat.AInputReceiverCallbacks_createFn(state.get());
  if (!callbacks) {
    return nullptr;
  }
  state->callbacks = callbacks;

  compat.AInputReceiverCallbacks_setMotionEventCallbackFn(
      callbacks, omnibox::OnMotionEvent);

  // Retrieve native main window token for input channel creation.
  AInputTransferToken* native_main_window_token =
      compat.AInputTransferToken_fromJavaFn(env, main_window_token.obj());
  if (!native_main_window_token) {
    return nullptr;
  }

  // Create native input receiver. AInputReceiver_createUnbatchedInputReceiver
  // only reads ASurfaceControl* synchronously during input channel creation and
  // does not retain the pointer afterward, so Java can destroy surface_control
  // immediately once this call returns.
  AInputReceiver* receiver =
      compat.AInputReceiver_createUnbatchedInputReceiverFn(
          native_looper, native_main_window_token,
          surface_control->surface_control, callbacks);

  // Release main window token reference immediately as the input receiver
  // duplicates the token internally during creation.
  compat.AInputTransferToken_releaseFn(native_main_window_token);

  if (!receiver) {
    return nullptr;
  }
  state->input_receiver = receiver;

  AInputTransferToken* native_receiver_token =
      compat.AInputReceiver_getInputTransferTokenFn(receiver);
  if (!native_receiver_token) {
    return nullptr;
  }

  auto receiver_token_java = jni_zero::AdoptRef(
      env, compat.AInputTransferToken_toJavaFn(env, native_receiver_token));
  // Release receiver token reference after converting to Java reference.
  compat.AInputTransferToken_releaseFn(native_receiver_token);

  state->overlay_token.Reset(env, receiver_token_java);
  state->main_window_token.Reset(env, main_window_token);
  state->transfer_callback.Reset(env, on_touch_transferred);
  state->hover_callback = std::move(on_hover_detected);

  return jni_zero::MakeUnique(std::move(state));
}

DEFINE_JNI(SuggestionsOmtInputAnchor)
