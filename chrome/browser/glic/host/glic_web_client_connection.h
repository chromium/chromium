// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CLIENT_CONNECTION_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CLIENT_CONNECTION_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

namespace glic {

class Host;
enum class WebClientDisconnectReason;

// LINT.IfChange(GlicWebClientLifecycleEvent)
enum class GlicWebClientLifecycleEvent {
  kCreated = 0,
  kInitialized = 1,
  kDisconnectedBeforeInitialization = 2,
  kDisconnectedAfterInitialization = 3,
  kDisconnectedOnNavigation = 4,
  kDisconnectedOnProcessGone = 5,
  kMaxValue = kDisconnectedOnProcessGone,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicWebClientLifecycleEvent)

// Manages the Mojo `WebClientHandler` / `GlicWebClientAccess` connection
// lifecycle for a single guest `WebContents`: stashing incoming receivers while
// warming, binding once attached to a `Host`, deferring unexpected pipe
// disconnects across two IO-thread hops so renderer crashes and navigations
// can attribute the disconnect before reporting `kError`, and recording
// `Glic.Host.WebClientLifecycleEvent`.
class GlicWebClientConnection {
 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;
    // Called when a `WebClientHandler` receiver is stashed while warming
    // (before `AttachToHost()`).
    virtual void OnWebClientPending() = 0;
    // Called when a new `GlicWebClientAccess` is about to be created for an
    // attached `Host`.
    virtual void OnWebClientCreated() = 0;
    // Called when the active web client completes initialization.
    virtual void OnWebClientInitialized() = 0;
    // Called when the web client state changes (including deferred `kError`
    // after an unexpected pipe disconnect).
    virtual void OnWebClientStateChanged(mojom::WebClientState state) = 0;
  };

  explicit GlicWebClientConnection(Delegate* delegate);
  ~GlicWebClientConnection();

  GlicWebClientConnection(const GlicWebClientConnection&) = delete;
  GlicWebClientConnection& operator=(const GlicWebClientConnection&) = delete;

  // Attaches to `host` and binds any pending receiver stashed while warming.
  void AttachToHost(Host* host);

  // Binds `web_client_receiver` immediately if attached to a `Host`, or
  // stashes it as pending while warming.
  void Bind(mojo::PendingReceiver<mojom::WebClientHandler> web_client_receiver);

  // Marks the owned web client as initialized and exposes
  // `web_client_access()`.
  void WebClientInitialized();

  // Disconnects any active web client, resolving any pending deferred
  // disconnect with `event` (or the default before/after-init event when
  // `event` is `std::nullopt`).
  void Disconnect(
      std::optional<GlicWebClientLifecycleEvent> event = std::nullopt);

  // Cancels any pending deferred pipe disconnect and attributes its lifecycle
  // histogram to `event` (if one was pending).
  void ResolvePendingDisconnect(
      std::optional<GlicWebClientLifecycleEvent> event);

  // Cancels any pending deferred pipe disconnect without recording a lifecycle
  // event (e.g. when reattaching test guest contents).
  void CancelPendingDisconnect();

  // Drops any pending receiver stashed while warming.
  void ResetPendingReceiver();

  // Tears down the owned web client during owner destruction without recording
  // a disconnect event or calling `Host::OnGuestWebClientCleared()` (preserving
  // `~GlicWebClientHandler()`'s `kUninitialized` state notification).
  void ShutDown();

  GlicWebClientAccess* web_client_access() const { return web_client_; }
  mojom::WebClientState web_client_state() const;
  bool HasActiveOrPendingWebClient() const {
    return web_client_owned_ != nullptr ||
           pending_web_client_receiver_.is_valid();
  }
  bool has_pending_receiver() const {
    return pending_web_client_receiver_.is_valid();
  }

  void OnWebClientStateChangedForTesting(mojom::WebClientState state) {
    OnWebClientStateChanged(state);
  }

 private:
  void CreateWebClient(
      mojo::PendingReceiver<mojom::WebClientHandler> web_client_receiver);
  void ClearWebClient(bool had_web_client);
  void OnWebClientStateChanged(mojom::WebClientState state);
  void OnWebClientDisconnected(WebClientDisconnectReason reason);

  const raw_ref<Delegate> delegate_;
  raw_ptr<Host> host_ = nullptr;

  // Owns at most one web client access. If a new access is created, the old
  // one is destroyed synchronously. This should usually not be used directly,
  // as the web client may not be initialized even if this is present.
  std::unique_ptr<GlicWebClientAccess> web_client_owned_;
  // Points to `web_client_owned_` once the web client has completed
  // initialization and called `WebClientInitialized()`. Null before then or
  // after the web client disconnects.
  raw_ptr<GlicWebClientAccess> web_client_ = nullptr;

  mojo::PendingReceiver<mojom::WebClientHandler> pending_web_client_receiver_;

  // Set while a Mojo pipe disconnect is waiting two IO-thread hops to see
  // whether `PrimaryMainFrameRenderProcessGone`, a navigation, or a new client
  // explains the disconnect before emitting `kError`. Stores whether the
  // disconnected client had finished initializing.
  std::optional<bool> pending_disconnect_had_web_client_;

  // Invalidated whenever a deferred Mojo pipe disconnect is cancelled or
  // resolved (e.g. by process-gone, navigation, replacement client, or guest
  // reattach) before its delayed `WebClientState::kError` notification runs.
  base::WeakPtrFactory<GlicWebClientConnection>
      pending_disconnect_weak_ptr_factory_{this};
  base::WeakPtrFactory<GlicWebClientConnection> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CLIENT_CONNECTION_H_
