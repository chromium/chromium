// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_NET_ENTERPRISE_PROXY_WEBSOCKET_AUTH_HANDLER_H_
#define CHROME_BROWSER_ENTERPRISE_NET_ENTERPRISE_PROXY_WEBSOCKET_AUTH_HANDLER_H_

#include "base/containers/flat_set.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/mojom/websocket.mojom.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace net {
class AuthChallengeInfo;
class HttpResponseHeaders;
class IPEndPoint;
}  // namespace net

namespace enterprise_net {

class EnterpriseProxyErrorService;

// Callback allowing an in-process embedder (e.g.
// `extensions::WebRequestProxyingWebSocket`) to delegate WebSocket auth
// challenges to `EnterpriseProxyErrorService` before dispatching to extensions.
// Returns true and consumes `callback` when handled; returns false and leaves
// `callback` untouched otherwise. Must match
// `extensions::WebRequestAPI::WebSocketAuthHandlerCallback`.
using WebSocketAuthHandlerCallback = base::RepeatingCallback<bool(
    const net::AuthChallengeInfo& auth_info,
    scoped_refptr<net::HttpResponseHeaders> headers,
    network::mojom::WebSocketAuthenticationHandler::OnAuthRequiredCallback&
        callback)>;

// Handles HTTP 407 proxy authentication challenges for WebSocket handshakes by
// delegating to `EnterpriseProxyErrorService`. Bound via
// `mojo::MakeSelfOwnedReceiver` for unintercepted WebSockets, or owned by a
// `WebSocketAuthHandlerCallback` for extension-intercepted WebSockets.
class EnterpriseProxyWebSocketAuthHandler
    : public network::mojom::WebSocketAuthenticationHandler {
 public:
  static void Create(
      base::WeakPtr<EnterpriseProxyErrorService> error_service,
      const GURL& destination_url,
      mojo::PendingReceiver<network::mojom::WebSocketAuthenticationHandler>
          receiver);

  EnterpriseProxyWebSocketAuthHandler(
      base::WeakPtr<EnterpriseProxyErrorService> error_service,
      const GURL& destination_url);
  EnterpriseProxyWebSocketAuthHandler(
      const EnterpriseProxyWebSocketAuthHandler&) = delete;
  EnterpriseProxyWebSocketAuthHandler& operator=(
      const EnterpriseProxyWebSocketAuthHandler&) = delete;
  ~EnterpriseProxyWebSocketAuthHandler() override;

  // Attempts to handle `auth_info` via `EnterpriseProxyErrorService`. Returns
  // true and consumes `callback` (either asynchronously fetching credentials or
  // failing closed with `std::nullopt`) when the challenge belongs to a managed
  // proxy endpoint; returns false and leaves `callback` untouched otherwise.
  bool TryHandleAuthRequired(const net::AuthChallengeInfo& auth_info,
                             scoped_refptr<net::HttpResponseHeaders> headers,
                             OnAuthRequiredCallback& callback);

  // network::mojom::WebSocketAuthenticationHandler:
  void OnAuthRequired(const net::AuthChallengeInfo& auth_info,
                      const scoped_refptr<net::HttpResponseHeaders>& headers,
                      const net::IPEndPoint& remote_endpoint,
                      OnAuthRequiredCallback callback) override;

 private:
  base::WeakPtr<EnterpriseProxyErrorService> error_service_;
  // Initial pre-redirect URL for the handshake. `OnAuthRequired()` does not
  // carry the current URL, so if `net::URLRequestHttpJob` internally upgrades
  // `ws://` to `wss://` (e.g. via HSTS or HTTPS-only upgrades), port-scoped PvD
  // rules such as port 443 may still see port 80 here and miss the match.
  const GURL destination_url_;
  base::flat_set<url::SchemeHostPort> seen_challengers_;
};

// Returns a bound `WebSocketAuthenticationHandler` remote for `url` when
// `browser_context` is non-null, has an active `EnterpriseProxyErrorService`,
// and has managed Provisioning Domains configured; returns `mojo::NullRemote()`
// otherwise.
mojo::PendingRemote<network::mojom::WebSocketAuthenticationHandler>
MaybeCreateWebSocketAuthHandler(content::BrowserContext* browser_context,
                                const GURL& url);

// Returns an in-process `WebSocketAuthHandlerCallback` for `url` when
// `browser_context` is non-null, has an active `EnterpriseProxyErrorService`,
// and has managed Provisioning Domains configured; returns a null callback
// otherwise.
WebSocketAuthHandlerCallback MaybeCreateWebSocketAuthCallback(
    content::BrowserContext* browser_context,
    const GURL& url);

}  // namespace enterprise_net

#endif  // CHROME_BROWSER_ENTERPRISE_NET_ENTERPRISE_PROXY_WEBSOCKET_AUTH_HANDLER_H_
