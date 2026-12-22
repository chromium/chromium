// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/net/enterprise_proxy_websocket_auth_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/enterprise/net/enterprise_proxy_error_service_factory.h"
#include "chrome/browser/enterprise/net/enterprise_proxy_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/enterprise/net/core/enterprise_proxy_error_service.h"
#include "components/enterprise/net/core/enterprise_proxy_service.h"
#include "components/enterprise/net/core/features.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/auth.h"
#include "net/base/ip_endpoint.h"
#include "net/http/http_response_headers.h"

namespace enterprise_net {

namespace {

EnterpriseProxyErrorService* GetActiveEnterpriseProxyErrorService(
    content::BrowserContext* browser_context) {
  if (!browser_context || !IsDynamicRouteFetchingEnabled()) {
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context);
  EnterpriseProxyService* proxy_service =
      EnterpriseProxyServiceFactory::GetForProfile(profile);
  if (!proxy_service || !proxy_service->HasManagedProvisioningDomains()) {
    return nullptr;
  }
  return EnterpriseProxyErrorServiceFactory::GetForProfile(profile);
}

}  // namespace

// static
void EnterpriseProxyWebSocketAuthHandler::Create(
    base::WeakPtr<EnterpriseProxyErrorService> error_service,
    const GURL& destination_url,
    mojo::PendingReceiver<network::mojom::WebSocketAuthenticationHandler>
        receiver) {
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<EnterpriseProxyWebSocketAuthHandler>(
          std::move(error_service), destination_url),
      std::move(receiver));
}

EnterpriseProxyWebSocketAuthHandler::EnterpriseProxyWebSocketAuthHandler(
    base::WeakPtr<EnterpriseProxyErrorService> error_service,
    const GURL& destination_url)
    : error_service_(std::move(error_service)),
      destination_url_(destination_url) {}

EnterpriseProxyWebSocketAuthHandler::~EnterpriseProxyWebSocketAuthHandler() =
    default;

bool EnterpriseProxyWebSocketAuthHandler::TryHandleAuthRequired(
    const net::AuthChallengeInfo& auth_info,
    scoped_refptr<net::HttpResponseHeaders> headers,
    OnAuthRequiredCallback& callback) {
  if (!auth_info.is_proxy || !error_service_) {
    return false;
  }

  const bool first_auth_attempt =
      !seen_challengers_.contains(auth_info.challenger);

  // WebSockets are not associated with a navigation; passing 0 matches
  // subresource and background HTTP requests and skips error-page recording.
  std::optional<EnterpriseProxyErrorService::PendingInterception> interception =
      error_service_->EvaluateProxyAuthChallenge(auth_info, destination_url_,
                                                 headers, /*navigation_id=*/0,
                                                 first_auth_attempt);
  if (!interception.has_value()) {
    return false;
  }

  seen_challengers_.insert(auth_info.challenger);
  error_service_->ResolveProxyAuthChallenge(
      *std::move(interception), mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                                    std::move(callback), std::nullopt));
  return true;
}

void EnterpriseProxyWebSocketAuthHandler::OnAuthRequired(
    const net::AuthChallengeInfo& auth_info,
    const scoped_refptr<net::HttpResponseHeaders>& headers,
    const net::IPEndPoint& remote_endpoint,
    OnAuthRequiredCallback callback) {
  if (!TryHandleAuthRequired(auth_info, headers, callback)) {
    std::move(callback).Run(std::nullopt);
  }
}

mojo::PendingRemote<network::mojom::WebSocketAuthenticationHandler>
MaybeCreateWebSocketAuthHandler(content::BrowserContext* browser_context,
                                const GURL& url) {
  EnterpriseProxyErrorService* error_service =
      GetActiveEnterpriseProxyErrorService(browser_context);
  if (!error_service) {
    return mojo::NullRemote();
  }

  mojo::PendingRemote<network::mojom::WebSocketAuthenticationHandler> handler;
  EnterpriseProxyWebSocketAuthHandler::Create(
      error_service->GetWeakPtr(), url,
      handler.InitWithNewPipeAndPassReceiver());
  return handler;
}

WebSocketAuthHandlerCallback MaybeCreateWebSocketAuthCallback(
    content::BrowserContext* browser_context,
    const GURL& url) {
  EnterpriseProxyErrorService* error_service =
      GetActiveEnterpriseProxyErrorService(browser_context);
  if (!error_service) {
    return base::NullCallback();
  }

  return base::BindRepeating(
      &EnterpriseProxyWebSocketAuthHandler::TryHandleAuthRequired,
      base::Owned(std::make_unique<EnterpriseProxyWebSocketAuthHandler>(
          error_service->GetWeakPtr(), url)));
}

}  // namespace enterprise_net
