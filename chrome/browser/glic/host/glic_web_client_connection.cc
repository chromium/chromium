// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_web_client_connection.h"

#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_runner.h"
#include "chrome/browser/glic/host/glic_provider_change_state.h"
#include "chrome/browser/glic/host/glic_web_client_handler.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/browser_thread.h"

namespace glic {

namespace {

// Posts `callback` back to the current thread after two sequential hops on
// `BrowserThread::IO`. When a guest renderer process terminates, `NodeLink`
// teardown on the IO thread signals unassociated Mojo pipes (such as
// `WebClientHandler` and `WebClient`) directly to the UI thread, whereas
// `IPC::ChannelProxy` handles its pipe error in a queued IO-thread task before
// posting `RenderProcessHostImpl::OnChannelError()`
// (`PrimaryMainFrameRenderProcessGone`) to the UI thread. Hop 1 runs after
// `NodeLink` teardown has finished queuing `IPC::ChannelProxy`'s IO task; hop 2
// runs after that task has posted `OnChannelError()` to the UI thread, so
// `PrimaryMainFrameRenderProcessGone` runs before `callback`.
void PostAfterIoThreadChannelErrors(base::OnceClosure callback) {
  if (!content::BrowserThread::IsThreadInitialized(
          content::BrowserThread::IO)) {
    std::move(callback).Run();
    return;
  }
  auto post_to_ui =
      base::BindOnce(base::IgnoreResult(&base::TaskRunner::PostTask),
                     base::SingleThreadTaskRunner::GetCurrentDefault(),
                     FROM_HERE, std::move(callback));
  scoped_refptr<base::SingleThreadTaskRunner> io_runner =
      content::GetIOThreadTaskRunner({});
  io_runner->PostTask(
      FROM_HERE, base::BindOnce(base::IgnoreResult(&base::TaskRunner::PostTask),
                                io_runner, FROM_HERE, std::move(post_to_ui)));
}

void RecordLifecycleEvent(GlicWebClientLifecycleEvent event) {
  // Justification: Glic.Host.WebClientLifecycleEvent is an existing unsplit
  // histogram (not split by provider).
  base::UmaHistogramEnumeration("Glic.Host.WebClientLifecycleEvent", event);
}

void RecordDisconnectEvent(std::optional<GlicWebClientLifecycleEvent> event,
                           bool had_web_client) {
  RecordLifecycleEvent(event.value_or(
      had_web_client
          ? GlicWebClientLifecycleEvent::kDisconnectedAfterInitialization
          : GlicWebClientLifecycleEvent::kDisconnectedBeforeInitialization));
}

}  // namespace

GlicWebClientConnection::GlicWebClientConnection(Delegate* delegate)
    : delegate_(CHECK_DEREF(delegate)) {}

GlicWebClientConnection::~GlicWebClientConnection() {
  ShutDown();
}

void GlicWebClientConnection::AttachToHost(Host* host) {
  CHECK(!host_);
  CHECK(host);
  host_ = host;
  if (pending_web_client_receiver_.is_valid()) {
    CreateWebClient(std::move(pending_web_client_receiver_));
  }
}

void GlicWebClientConnection::Bind(
    mojo::PendingReceiver<mojom::WebClientHandler> web_client_receiver) {
  if (host_) {
    CreateWebClient(std::move(web_client_receiver));
    return;
  }
  pending_web_client_receiver_ = std::move(web_client_receiver);
  delegate_->OnWebClientPending();
}

void GlicWebClientConnection::WebClientInitialized() {
  CHECK(web_client_owned_);
  web_client_ = web_client_owned_.get();
  RecordLifecycleEvent(GlicWebClientLifecycleEvent::kInitialized);
  delegate_->OnWebClientInitialized();
}

void GlicWebClientConnection::Disconnect(
    std::optional<GlicWebClientLifecycleEvent> event) {
  ResolvePendingDisconnect(event);
  if (!web_client_owned_) {
    return;
  }
  DVLOG(1) << "Glic [WebClientConnection] Disconnect, had_access=true";
  const bool had_web_client = (web_client_ != nullptr);
  RecordDisconnectEvent(event, had_web_client);
  ClearWebClient(had_web_client);
}

void GlicWebClientConnection::ResolvePendingDisconnect(
    std::optional<GlicWebClientLifecycleEvent> event) {
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  if (!pending_disconnect_had_web_client_) {
    return;
  }
  const bool had_web_client = *pending_disconnect_had_web_client_;
  pending_disconnect_had_web_client_.reset();
  RecordDisconnectEvent(event, had_web_client);
}

void GlicWebClientConnection::CancelPendingDisconnect() {
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  pending_disconnect_had_web_client_.reset();
}

void GlicWebClientConnection::ResetPendingReceiver() {
  pending_web_client_receiver_.reset();
}

void GlicWebClientConnection::ShutDown() {
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  pending_disconnect_had_web_client_.reset();
  pending_web_client_receiver_.reset();
  web_client_ = nullptr;
  web_client_owned_.reset();
}

mojom::WebClientState GlicWebClientConnection::web_client_state() const {
  return web_client_owned_ ? web_client_owned_->web_client_state()
                           : mojom::WebClientState::kUninitialized;
}

void GlicWebClientConnection::CreateWebClient(
    mojo::PendingReceiver<mojom::WebClientHandler> web_client_receiver) {
  CHECK(host_);
  if (host_->provider_change_state().BlocksWebClient()) {
    // Don't bind a web client behind a provider change panel. Clearing the
    // panel reloads the guest, which connects a fresh client.
    return;
  }
  RecordLifecycleEvent(GlicWebClientLifecycleEvent::kCreated);
  base::WeakPtr<GlicWebClientConnection> self = weak_ptr_factory_.GetWeakPtr();
  delegate_->OnWebClientCreated();
  if (!self) {
    return;
  }
  Disconnect();
  if (!self) {
    return;
  }
  web_client_owned_ = MakeGlicWebClient(
      host_, host_->profile(), std::move(web_client_receiver),
      base::BindOnce(&GlicWebClientConnection::OnWebClientDisconnected,
                     // Safe, web_client_owned_ is owned by this.
                     base::Unretained(this)),
      base::BindRepeating(&GlicWebClientConnection::OnWebClientStateChanged,
                          // Safe, web_client_owned_ is owned by this.
                          base::Unretained(this)));
}

void GlicWebClientConnection::ClearWebClient(bool had_web_client) {
  web_client_ = nullptr;
  base::WeakPtr<GlicWebClientConnection> self = weak_ptr_factory_.GetWeakPtr();
  web_client_owned_.reset();
  if (self && host_ && !web_client_) {
    host_->OnGuestWebClientCleared(had_web_client);
  }
}

void GlicWebClientConnection::OnWebClientStateChanged(
    mojom::WebClientState state) {
  base::WeakPtr<GlicWebClientConnection> self = weak_ptr_factory_.GetWeakPtr();
  if (state == mojom::WebClientState::kError) {
    ResolvePendingDisconnect(std::nullopt);
  }
  delegate_->OnWebClientStateChanged(state);
  if (!self) {
    return;
  }
  if (host_) {
    host_->OnWebClientStateChanged(state);
  }
}

void GlicWebClientConnection::OnWebClientDisconnected(
    WebClientDisconnectReason reason) {
  if (reason == WebClientDisconnectReason::kClientError) {
    Disconnect();
    return;
  }
  if (!web_client_owned_) {
    return;
  }
  DVLOG(1) << "Glic [WebClientConnection] OnWebClientDisconnected (pipe)";
  const bool had_web_client = (web_client_ != nullptr);
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  pending_disconnect_had_web_client_ = had_web_client;
  base::WeakPtr<GlicWebClientConnection> pending_weak_ptr =
      pending_disconnect_weak_ptr_factory_.GetWeakPtr();

  // Destroy the handler immediately so subscriptions are torn down and `Host`
  // sees a null client during the deferred window while waiting to learn
  // whether the guest renderer process died.
  ClearWebClient(had_web_client);
  if (!pending_weak_ptr) {
    return;
  }

  PostAfterIoThreadChannelErrors(base::BindOnce(
      &GlicWebClientConnection::OnWebClientStateChanged,
      std::move(pending_weak_ptr), mojom::WebClientState::kError));
}

}  // namespace glic
