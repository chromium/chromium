// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_MEDIA_DOCUMENT_MEDIA_STREAM_HOST_TRACKER_H_
#define CONTENT_BROWSER_RENDERER_HOST_MEDIA_DOCUMENT_MEDIA_STREAM_HOST_TRACKER_H_

#include "content/common/content_export.h"
#include "content/public/browser/document_user_data.h"
#include "media/capture/mojom/video_capture.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom-forward.h"

namespace content {

class RenderFrameHost;
class RenderFrameHostImpl;

// Scopes IO-thread `MediaStreamDispatcherHost`, `VideoCaptureHost`, and
// `MediaStreamManager` sessions to the lifetime and active state of the
// requesting document on the UI thread.
class CONTENT_EXPORT DocumentMediaStreamHostTracker
    : public DocumentUserData<DocumentMediaStreamHostTracker> {
 public:
  DocumentMediaStreamHostTracker(const DocumentMediaStreamHostTracker&) =
      delete;
  DocumentMediaStreamHostTracker& operator=(
      const DocumentMediaStreamHostTracker&) = delete;

  ~DocumentMediaStreamHostTracker() override;

  static void BindMediaStreamDispatcherHost(
      RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::MediaStreamDispatcherHost> receiver);
  static void BindVideoCaptureHost(
      RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<media::mojom::VideoCaptureHost> receiver);

  // Called by `RenderFrameHostImpl` when the current document of
  // `render_frame_host` stops being active. If the document entered
  // BackForwardCache, this cancels its active and focus-pending requests but
  // keeps its Mojo pipes connected. Otherwise it deletes the tracker.
  static void OnDocumentBecameInactive(RenderFrameHostImpl* render_frame_host);

 private:
  friend class DocumentUserData<DocumentMediaStreamHostTracker>;
  explicit DocumentMediaStreamHostTracker(RenderFrameHost* render_frame_host);

  DOCUMENT_USER_DATA_KEY_DECL();

  // Identifies the hosts and requests of this document on the IO thread.
  const blink::DocumentToken document_token_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_MEDIA_DOCUMENT_MEDIA_STREAM_HOST_TRACKER_H_
