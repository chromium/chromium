// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/media/document_media_stream_host_tracker.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "content/browser/renderer_host/media/media_stream_dispatcher_host.h"
#include "content/browser/renderer_host/media/media_stream_manager.h"
#include "content/browser/renderer_host/media/video_capture_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "media/capture/mojom/video_capture.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom-forward.h"

namespace content {

namespace {

// Runs `task` on the IO thread with the MediaStreamManager, which can only be
// looked up on that thread. Does nothing if there is no MediaStreamManager.
void PostToMediaStreamManager(
    base::OnceCallback<void(MediaStreamManager*)> task) {
  GetIOThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::OnceCallback<void(MediaStreamManager*)> task) {
                       if (MediaStreamManager* media_stream_manager =
                               MediaStreamManager::GetInstance()) {
                         std::move(task).Run(media_stream_manager);
                       }
                     },
                     std::move(task)));
}

// Hosts are only bound for a document that is active and whose RenderFrame is
// live.
bool CanBindHosts(RenderFrameHost* render_frame_host) {
  CHECK(render_frame_host);
  return render_frame_host->IsActive() &&
         render_frame_host->IsRenderFrameLive();
}

template <typename Host, typename Interface>
void BindHostForDocument(RenderFrameHost* render_frame_host,
                         mojo::PendingReceiver<Interface> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  if (!CanBindHosts(render_frame_host)) {
    return;
  }

  DocumentMediaStreamHostTracker::GetOrCreateForCurrentDocument(
      render_frame_host);
  PostToMediaStreamManager(base::BindOnce(
      [](GlobalRenderFrameHostId render_frame_host_id,
         blink::DocumentToken document_token,
         mojo::PendingReceiver<Interface> receiver,
         MediaStreamManager* media_stream_manager) {
        Host::CreateForDocument(render_frame_host_id, media_stream_manager,
                                document_token, std::move(receiver));
      },
      render_frame_host->GetGlobalId(), render_frame_host->GetDocumentToken(),
      std::move(receiver)));
}

}  // namespace

DOCUMENT_USER_DATA_KEY_IMPL(DocumentMediaStreamHostTracker);

DocumentMediaStreamHostTracker::DocumentMediaStreamHostTracker(
    RenderFrameHost* render_frame_host)
    : DocumentUserData<DocumentMediaStreamHostTracker>(render_frame_host),
      document_token_(render_frame_host->GetDocumentToken()) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
}

DocumentMediaStreamHostTracker::~DocumentMediaStreamHostTracker() {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  PostToMediaStreamManager(base::BindOnce(
      [](blink::DocumentToken document_token,
         MediaStreamManager* media_stream_manager) {
        media_stream_manager->CloseHostsAndRequestsForDocument(document_token);
      },
      document_token_));
}

// static
void DocumentMediaStreamHostTracker::BindMediaStreamDispatcherHost(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::MediaStreamDispatcherHost> receiver) {
  BindHostForDocument<MediaStreamDispatcherHost>(render_frame_host,
                                                 std::move(receiver));
}

// static
void DocumentMediaStreamHostTracker::BindVideoCaptureHost(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<media::mojom::VideoCaptureHost> receiver) {
  BindHostForDocument<VideoCaptureHost>(render_frame_host, std::move(receiver));
}

// static
void DocumentMediaStreamHostTracker::OnDocumentBecameInactive(
    RenderFrameHostImpl* render_frame_host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  auto* tracker = GetForCurrentDocument(render_frame_host);
  if (!tracker) {
    return;
  }

  if (!render_frame_host->IsInBackForwardCache()) {
    // Destroying the tracker closes the hosts and cancels the requests.
    DeleteForCurrentDocument(render_frame_host);
    return;
  }

  // The hosts stay connected, so that the document does not have to bind them
  // again when it is restored.
  PostToMediaStreamManager(base::BindOnce(
      [](blink::DocumentToken document_token,
         MediaStreamManager* media_stream_manager) {
        media_stream_manager->CancelAllRequestsForDocument(document_token);
      },
      tracker->document_token_));
}

}  // namespace content
