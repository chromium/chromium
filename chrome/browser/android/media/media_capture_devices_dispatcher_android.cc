// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/media/media_capture_devices_dispatcher_android.h"

#include <functional>
#include <memory>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/no_destructor.h"
#include "base/supports_user_data.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/media/webrtc/capture_policy_utils.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/MediaCaptureDevicesDispatcherAndroid_jni.h"

using base::android::JavaRef;
using base::android::ScopedJavaLocalRef;

namespace {

const void* const kMediaCaptureBlockedKey = &kMediaCaptureBlockedKey;

struct MediaCaptureBlockedData : public base::SupportsUserData::Data {};

class MediaCaptureDevicesDispatcherObserverAndroid
    : public MediaStreamCaptureIndicator::Observer {
 public:
  static MediaCaptureDevicesDispatcherObserverAndroid* GetInstance() {
    static base::NoDestructor<MediaCaptureDevicesDispatcherObserverAndroid>
        instance;
    return instance.get();
  }

  MediaCaptureDevicesDispatcherObserverAndroid() {
    MediaCaptureDevicesDispatcher::GetInstance()
        ->GetMediaStreamCaptureIndicator()
        ->AddObserver(this);
  }

  MediaCaptureDevicesDispatcherObserverAndroid(
      const MediaCaptureDevicesDispatcherObserverAndroid&) = delete;
  MediaCaptureDevicesDispatcherObserverAndroid& operator=(
      const MediaCaptureDevicesDispatcherObserverAndroid&) = delete;

  ~MediaCaptureDevicesDispatcherObserverAndroid() override = default;

  // MediaStreamCaptureIndicator::Observer:
  void OnIsCapturingTabChanged(content::WebContents* web_contents,
                               bool is_capturing_tab) override {
    JNIEnv* env = base::android::AttachCurrentThread();
    Java_MediaCaptureDevicesDispatcherAndroid_onIsCapturingTabChanged(
        env, web_contents, is_capturing_tab);
  }
};

void EnsureObserverCreated() {
  MediaCaptureDevicesDispatcherObserverAndroid::GetInstance();
}

bool CallIndicator(content::WebContents* web_contents,
                   bool (MediaStreamCaptureIndicator::*predicate)(
                       content::WebContents*) const) {
  if (!web_contents) {
    return false;
  }
  EnsureObserverCreated();
  const auto& indicator = MediaCaptureDevicesDispatcher::GetInstance()
                              ->GetMediaStreamCaptureIndicator();
  return std::invoke(predicate, indicator.get(), web_contents);
}

}  // namespace

static bool JNI_MediaCaptureDevicesDispatcherAndroid_IsCapturingAudio(
    content::WebContents* web_contents) {
  return CallIndicator(web_contents,
                       &MediaStreamCaptureIndicator::IsCapturingAudio);
}

static bool JNI_MediaCaptureDevicesDispatcherAndroid_IsCapturingVideo(
    content::WebContents* web_contents) {
  return CallIndicator(web_contents,
                       &MediaStreamCaptureIndicator::IsCapturingVideo);
}

static bool JNI_MediaCaptureDevicesDispatcherAndroid_IsCapturingTab(
    content::WebContents* web_contents) {
  return CallIndicator(web_contents,
                       &MediaStreamCaptureIndicator::IsCapturingTab);
}

static bool JNI_MediaCaptureDevicesDispatcherAndroid_IsCapturingWindow(
    content::WebContents* web_contents) {
  return CallIndicator(web_contents,
                       &MediaStreamCaptureIndicator::IsCapturingWindow);
}

static bool JNI_MediaCaptureDevicesDispatcherAndroid_IsCapturingScreen(
    content::WebContents* web_contents) {
  return CallIndicator(web_contents,
                       &MediaStreamCaptureIndicator::IsCapturingDisplay);
}

static void JNI_MediaCaptureDevicesDispatcherAndroid_NotifyStopped(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  EnsureObserverCreated();
  const auto& indicator = MediaCaptureDevicesDispatcher::GetInstance()
                              ->GetMediaStreamCaptureIndicator();
  indicator->StopMediaCapturing(
      web_contents, MediaStreamCaptureIndicator::MediaType::kUserMedia |
                        MediaStreamCaptureIndicator::MediaType::kDisplayMedia);
}

static void JNI_MediaCaptureDevicesDispatcherAndroid_NotifyDisplayMediaStopped(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  EnsureObserverCreated();
  const auto& indicator = MediaCaptureDevicesDispatcher::GetInstance()
                              ->GetMediaStreamCaptureIndicator();
  indicator->StopMediaCapturing(
      web_contents, MediaStreamCaptureIndicator::MediaType::kDisplayMedia);
}

static void JNI_MediaCaptureDevicesDispatcherAndroid_SetMediaCaptureBlocked(
    content::WebContents* web_contents,
    bool blocked) {
  media_capture_devices_dispatcher_android::SetMediaCaptureBlocked(web_contents,
                                                                   blocked);
}

static bool JNI_MediaCaptureDevicesDispatcherAndroid_IsMediaCaptureBlocked(
    content::WebContents* web_contents) {
  return media_capture_devices_dispatcher_android::IsMediaCaptureBlocked(
      web_contents);
}

static bool JNI_MediaCaptureDevicesDispatcherAndroid_ShouldFilterWebContents(
    content::WebContents* capturer_web_contents,
    content::WebContents* target_web_contents) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!capturer_web_contents || !target_web_contents ||
      !capturer_web_contents->GetPrimaryMainFrame()) {
    return true;
  }

  const GURL& request_origin = capturer_web_contents->GetPrimaryMainFrame()
                                   ->GetLastCommittedOrigin()
                                   .GetURL();
  AllowedScreenCaptureLevel capture_level =
      capture_policy::GetAllowedCaptureLevel(request_origin,
                                             capturer_web_contents);
  auto filter = capture_policy::GetIncludableWebContentsFilter(request_origin,
                                                               capture_level);
  if (!filter) {
    return false;
  }
  return !filter.Run(target_web_contents);
}

namespace media_capture_devices_dispatcher_android {

void NotifyStopped(content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  const auto& indicator = MediaCaptureDevicesDispatcher::GetInstance()
                              ->GetMediaStreamCaptureIndicator();
  if (!indicator->IsCapturingUserMedia(web_contents) &&
      !indicator->IsBeingMirrored(web_contents) &&
      !indicator->IsCapturingTab(web_contents) &&
      !indicator->IsCapturingWindow(web_contents) &&
      !indicator->IsCapturingDisplay(web_contents)) {
    return;
  }
  Java_MediaCaptureDevicesDispatcherAndroid_notifyStopped(
      base::android::AttachCurrentThread(), web_contents);
}

void SetMediaCaptureBlocked(content::WebContents* web_contents, bool blocked) {
  if (!web_contents) {
    return;
  }
  content::WebContents* outermost = web_contents->GetOutermostWebContents();
  if (blocked) {
    outermost->SetUserData(kMediaCaptureBlockedKey,
                           std::make_unique<MediaCaptureBlockedData>());
  } else {
    outermost->RemoveUserData(kMediaCaptureBlockedKey);
  }
}

bool IsMediaCaptureBlocked(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  if (TabAndroid::IsWebContentsClosing(web_contents)) {
    return true;
  }
  content::WebContents* outermost = web_contents->GetOutermostWebContents();
  return outermost->GetUserData(kMediaCaptureBlockedKey) != nullptr;
}

}  // namespace media_capture_devices_dispatcher_android

DEFINE_JNI(MediaCaptureDevicesDispatcherAndroid)
