// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_OMNIBOX_OMT_PREFETCH_SUGGESTIONS_OMT_INPUT_ANCHOR_H_
#define CHROME_BROWSER_ANDROID_OMNIBOX_OMT_PREFETCH_SUGGESTIONS_OMT_INPUT_ANCHOR_H_

#include <android/input.h>
#include <stdint.h>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "chrome/browser/ui/android/omnibox/jni_headers/SuggestionsOmtInputAnchor_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

struct AInputReceiver;
struct AInputReceiverCallbacks;
struct ASurfaceControl;

namespace omnibox {

// Owns an acquired native ASurfaceControl reference across thread handoff.
// Acquired synchronously on the UI thread while the Java SurfaceControl is
// valid and released via ASurfaceControl_release() once background
// registration finishes or is skipped.
struct ScopedSurfaceControl {
  // RAW_PTR_EXCLUSION: Opaque NDK C handle managed by the Android system
  // (libandroid.so) and not allocated via PartitionAlloc.
  RAW_PTR_EXCLUSION ASurfaceControl* surface_control;

  explicit ScopedSurfaceControl(ASurfaceControl* surface_control);
  ScopedSurfaceControl(const ScopedSurfaceControl&) = delete;
  ScopedSurfaceControl& operator=(const ScopedSurfaceControl&) = delete;
  ~ScopedSurfaceControl();
};

// Holds the native state of the registered input receiver.
// Passed as context to AInputReceiverCallbacks to avoid global state races
// and enable multi-window support.
struct OmtInputReceiverState {
  // Global reference to the Java InputTransferToken of the overlay SurfaceView.
  jni_zero::ScopedJavaGlobalRef<JInputTransferToken> overlay_token;
  // Global reference to the Java InputTransferToken of the main Chrome window.
  jni_zero::ScopedJavaGlobalRef<JInputTransferToken> main_window_token;
  // Global reference to a Java Runnable invoked when touch transfer succeeds.
  jni_zero::ScopedJavaGlobalRef<JRunnable> transfer_callback;
  // Callback invoked when a hover event is detected on the overlay surface.
  base::RepeatingClosure hover_callback;

  // Pointer to the native input receiver registering the input channel.
  // RAW_PTR_EXCLUSION: Opaque NDK C handles managed by the Android system
  // (libandroid.so) and not allocated via PartitionAlloc.
  RAW_PTR_EXCLUSION AInputReceiver* input_receiver = nullptr;
  // Pointer to the callbacks container registered with the input receiver.
  RAW_PTR_EXCLUSION AInputReceiverCallbacks* callbacks = nullptr;

  OmtInputReceiverState();
  ~OmtInputReceiverState();
};

// Handles a motion event intercepted on the background looper thread.
// Must be invoked on the background HandlerThread where the ALooper is active.
// Exposed for unit testing and NDK callback routing.
bool ProcessMotionEvent(void* context,
                        int32_t event_type,
                        int32_t action,
                        int64_t event_time_ns,
                        bool trigger_transfer = true);

// NDK motion event callback matching AInputReceiverCallbacks signature.
// Invoked by the Android NDK input subsystem on the background HandlerThread.
bool OnMotionEvent(void* context, AInputEvent* motion_event);

}  // namespace omnibox

#endif  // CHROME_BROWSER_ANDROID_OMNIBOX_OMT_PREFETCH_SUGGESTIONS_OMT_INPUT_ANCHOR_H_
