// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_media_capture_controller.h"

#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwMediaCaptureController_jni.h"

namespace android_webview {

namespace {

int StreamTypeToMediaTypeBit(blink::mojom::MediaStreamType type) {
  switch (type) {
    case blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE:
      return AwMediaCaptureController::kMediaAudio;
    case blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE:
      return AwMediaCaptureController::kMediaVideo;
    default:
      return AwMediaCaptureController::kMediaNone;
  }
}

}  // namespace

// Per-stream handle owned by //content. Although everything runs on the UI
// thread, MediaResponseCallback transfers a unique_ptr<MediaStreamUI> per
// stream and signals teardown by destroying it, whereas the controller lives
// for the entire WebView and tracks multiple concurrent streams.
class AwMediaCaptureController::UIDelegate : public content::MediaStreamUI {
 public:
  UIDelegate(base::WeakPtr<AwMediaCaptureController> controller,
             uint64_t stream_id)
      : controller_(std::move(controller)), stream_id_(stream_id) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  }

  UIDelegate(const UIDelegate&) = delete;
  UIDelegate& operator=(const UIDelegate&) = delete;

  ~UIDelegate() override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (controller_) {
      controller_->OnStreamDestroyed(stream_id_);
    }
  }

  // content::MediaStreamUI:
  gfx::NativeViewId OnStarted(
      base::RepeatingClosure stop,
      SourceCallback source,
      const std::string& label,
      std::vector<content::DesktopMediaID> screen_capture_ids,
      StateChangeCallback state_change) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (started_) {
      // Ignore possibly-compromised renderers that call OnStreamStarted() more
      // than once. See crbug.com/40054066.
      return 0;
    }
    started_ = true;
    if (controller_) {
      controller_->OnStreamStarted(stream_id_, std::move(stop));
    }
    return 0;
  }

  void OnDeviceStoppedForSourceChange(
      const std::string& label,
      const content::DesktopMediaID& old_media_id,
      const content::DesktopMediaID& new_media_id,
      bool captured_surface_control_active) override {}

  void OnDeviceStopped(const std::string& label,
                       const content::DesktopMediaID& media_id) override {}

 private:
  base::WeakPtr<AwMediaCaptureController> controller_;
  const uint64_t stream_id_;
  bool started_ = false;
};

AwMediaCaptureController::ActiveStream::ActiveStream() = default;
AwMediaCaptureController::ActiveStream::ActiveStream(ActiveStream&&) noexcept =
    default;
AwMediaCaptureController::ActiveStream&
AwMediaCaptureController::ActiveStream::operator=(ActiveStream&&) noexcept =
    default;
AwMediaCaptureController::ActiveStream::~ActiveStream() = default;

AwMediaCaptureController::AwMediaCaptureController(
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
}

AwMediaCaptureController::~AwMediaCaptureController() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  streams_.clear();
  NotifyIfStateChanged();
}

void AwMediaCaptureController::SetStateChangedCallback(
    StateChangedCallback callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  state_changed_callback_ = std::move(callback);
}

void AwMediaCaptureController::SetJavaPeer(
    JNIEnv* env,
    jni_zero::JavaRef<JAwMediaCaptureController> java_peer) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto weak_peer = jni_zero::ScopedJavaGlobalWeakRef<JAwMediaCaptureController>(
      env, java_peer);
  SetStateChangedCallback(base::BindRepeating(
      [](const jni_zero::ScopedJavaGlobalWeakRef<JAwMediaCaptureController>&
             weak_peer,
         const std::string& page_url, int media_types) {
        JNIEnv* env = jni_zero::AttachCurrentThread();
        if (jni_zero::ScopedJavaLocalRef<JAwMediaCaptureController> obj =
                weak_peer.get(env)) {
          obj->onMediaCaptureStateChanged(env, page_url, media_types);
        }
      },
      std::move(weak_peer)));

  if (const int media_types = GetActiveMediaTypes();
      media_types != kMediaNone) {
    last_notified_media_types_ = media_types;
    last_notified_page_url_ = GetActivePageUrl();
    state_changed_callback_.Run(last_notified_page_url_,
                                last_notified_media_types_);
  }
}

std::unique_ptr<content::MediaStreamUI>
AwMediaCaptureController::RegisterMediaStream(
    content::GlobalRenderFrameHostId render_frame_host_id,
    int page_request_id,
    const blink::mojom::StreamDevices& devices) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  int media_types = kMediaNone;
  if (devices.audio_device.has_value()) {
    media_types |= StreamTypeToMediaTypeBit(devices.audio_device->type);
  }
  if (devices.video_device.has_value()) {
    media_types |= StreamTypeToMediaTypeBit(devices.video_device->type);
  }
  if (media_types == kMediaNone) {
    return nullptr;
  }

  const uint64_t stream_id = next_stream_id_++;
  ActiveStream stream;
  stream.render_frame_host_id = render_frame_host_id;
  stream.page_request_id = page_request_id;
  stream.media_types = media_types;
  streams_.emplace(stream_id, std::move(stream));

  return std::make_unique<UIDelegate>(weak_ptr_factory_.GetWeakPtr(),
                                      stream_id);
}

void AwMediaCaptureController::OnMediaRequestStateChanged(
    content::GlobalRenderFrameHostId render_frame_host_id,
    int page_request_id,
    blink::mojom::MediaStreamType stream_type,
    content::MediaRequestState state) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  if (state != content::MEDIA_REQUEST_STATE_CLOSING &&
      state != content::MEDIA_REQUEST_STATE_ERROR) {
    return;
  }

  const int bit = StreamTypeToMediaTypeBit(stream_type);
  if (bit == kMediaNone) {
    return;
  }

  bool any_started_changed = false;
  for (auto& [id, stream] : streams_) {
    if (stream.render_frame_host_id == render_frame_host_id &&
        stream.page_request_id == page_request_id &&
        (stream.media_types & bit) != 0) {
      stream.media_types &= ~bit;
      if (stream.started) {
        any_started_changed = true;
      }
    }
  }

  if (any_started_changed) {
    NotifyIfStateChanged();
  }
}

void AwMediaCaptureController::StopMediaCapture() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  std::vector<base::RepeatingClosure> stop_callbacks;
  stop_callbacks.reserve(streams_.size());
  for (auto& [id, stream] : streams_) {
    if (stream.started) {
      if (stream.stop_callback) {
        stop_callbacks.push_back(stream.stop_callback);
      }
    } else {
      stream.stop_requested = true;
    }
  }

  for (const auto& stop_callback : stop_callbacks) {
    stop_callback.Run();
  }
}

int AwMediaCaptureController::GetActiveMediaTypes() const {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  int active = kMediaNone;
  for (const auto& [id, stream] : streams_) {
    if (stream.started) {
      active |= stream.media_types;
    }
  }
  return active;
}

std::string AwMediaCaptureController::GetActivePageUrl() const {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (GetActiveMediaTypes() == kMediaNone || !web_contents()) {
    return std::string();
  }
  return web_contents()->GetLastCommittedURL().spec();
}

base::WeakPtr<AwMediaCaptureController> AwMediaCaptureController::GetWeakPtr() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  return weak_ptr_factory_.GetWeakPtr();
}

void AwMediaCaptureController::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }
  if (!navigation_handle->IsSameDocument()) {
    // Clear outgoing streams immediately so asynchronous IO-thread teardown
    // cannot emit the newly committed page's URL for a retiring capture.
    streams_.clear();
  }
  NotifyIfStateChanged();
}

void AwMediaCaptureController::OnStreamStarted(
    uint64_t stream_id,
    base::RepeatingClosure stop_callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = streams_.find(stream_id);
  if (it == streams_.end()) {
    return;
  }

  if (it->second.stop_requested) {
    if (stop_callback) {
      stop_callback.Run();
    }
    return;
  }

  it->second.started = true;
  it->second.stop_callback = std::move(stop_callback);
  NotifyIfStateChanged();
}

void AwMediaCaptureController::OnStreamDestroyed(uint64_t stream_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (streams_.erase(stream_id) > 0) {
    NotifyIfStateChanged();
  }
}

void AwMediaCaptureController::NotifyIfStateChanged() {
  const int media_types = GetActiveMediaTypes();
  const std::string page_url =
      media_types == kMediaNone ? std::string() : GetActivePageUrl();

  if (media_types == last_notified_media_types_ &&
      page_url == last_notified_page_url_) {
    return;
  }

  last_notified_media_types_ = media_types;
  last_notified_page_url_ = page_url;
  if (state_changed_callback_) {
    state_changed_callback_.Run(last_notified_page_url_,
                                last_notified_media_types_);
  }
}

}  // namespace android_webview

DEFINE_JNI(AwMediaCaptureController)
