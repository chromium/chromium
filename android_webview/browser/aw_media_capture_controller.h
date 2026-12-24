// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_MEDIA_CAPTURE_CONTROLLER_H_
#define ANDROID_WEBVIEW_BROWSER_AW_MEDIA_CAPTURE_CONTROLLER_H_

#include <cstdint>
#include <memory>
#include <string>

#include "android_webview/browser_jni_headers/AwMediaCaptureController_shared_jni.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/media_request_state.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class MediaStreamUI;
class NavigationHandle;
class WebContents;
}  // namespace content

namespace android_webview {

// Tracks active camera and microphone media capture streams for a single
// WebContents, reports aggregate state changes via a callback, and allows
// forcefully stopping all active captures.
//
// All methods must be called on the UI thread.
// Lifetime: WebView (owned by AwContents).
class AwMediaCaptureController : public content::WebContentsObserver {
 public:
  // Bitmask values matching MediaCaptureState.MediaType in AndroidX.
  static constexpr int kMediaNone = 0;
  static constexpr int kMediaAudio = 1 << 0;
  static constexpr int kMediaVideo = 1 << 1;

  using StateChangedCallback =
      base::RepeatingCallback<void(const std::string& page_url,
                                   int media_types)>;

  explicit AwMediaCaptureController(content::WebContents* web_contents);

  AwMediaCaptureController(const AwMediaCaptureController&) = delete;
  AwMediaCaptureController& operator=(const AwMediaCaptureController&) = delete;

  ~AwMediaCaptureController() override;

  // Sets or clears the callback invoked whenever active media capture types or
  // the associated top-level page URL change.
  void SetStateChangedCallback(StateChangedCallback callback);

  // Binds this controller to its Java AwMediaCaptureController peer so state
  // changes are forwarded to Java. Retains `java_peer` weakly (does not keep
  // the Java object alive) and replaces any callback installed via
  // SetStateChangedCallback(). If capture is already active, notifies the peer
  // immediately.
  void SetJavaPeer(JNIEnv* env,
                   jni_zero::JavaRef<JAwMediaCaptureController> java_peer);

  // Registers a newly granted media stream and returns a MediaStreamUI handle
  // whose lifecycle tracks the stream. Returns nullptr if `devices` contains
  // neither device audio nor device video capture.
  std::unique_ptr<content::MediaStreamUI> RegisterMediaStream(
      content::GlobalRenderFrameHostId render_frame_host_id,
      int page_request_id,
      const blink::mojom::StreamDevices& devices);

  // Updates per-device capture state when an individual audio or video track
  // closes or errors while other tracks in the same stream may remain active.
  void OnMediaRequestStateChanged(
      content::GlobalRenderFrameHostId render_frame_host_id,
      int page_request_id,
      blink::mojom::MediaStreamType stream_type,
      content::MediaRequestState state);

  // Asynchronously stops all active (and pending-start) media capture streams.
  // No-op if no streams are active.
  void StopMediaCapture();

  // Returns the current aggregate bitmask of active media types.
  int GetActiveMediaTypes() const;

  // Returns the top-level page URL if capture is active, or empty string when
  // no capture is active.
  std::string GetActivePageUrl() const;

  base::WeakPtr<AwMediaCaptureController> GetWeakPtr();

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

 private:
  class UIDelegate;

  struct ActiveStream {
    ActiveStream();
    ActiveStream(ActiveStream&&) noexcept;
    ActiveStream& operator=(ActiveStream&&) noexcept;
    ~ActiveStream();

    content::GlobalRenderFrameHostId render_frame_host_id;
    int page_request_id = 0;
    int media_types = kMediaNone;
    bool started = false;
    bool stop_requested = false;
    base::RepeatingClosure stop_callback;
  };

  void OnStreamStarted(uint64_t stream_id,
                       base::RepeatingClosure stop_callback);
  void OnStreamDestroyed(uint64_t stream_id);
  void NotifyIfStateChanged();

  uint64_t next_stream_id_ = 1;
  base::flat_map<uint64_t, ActiveStream> streams_;
  StateChangedCallback state_changed_callback_;
  int last_notified_media_types_ = kMediaNone;
  std::string last_notified_page_url_;

  base::WeakPtrFactory<AwMediaCaptureController> weak_ptr_factory_{this};
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_MEDIA_CAPTURE_CONTROLLER_H_
