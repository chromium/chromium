// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/net/enterprise_proxy_service_factory.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/concurrent_closures.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/enterprise/net/enterprise_network_auth_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/enterprise/net/core/enterprise_proxy_service.h"
#include "components/enterprise/net/core/features.h"
#include "content/public/browser/storage_partition.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/log/net_log.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "url/origin.h"

namespace {

// Returns the browser-process URL loader factory for `profile`'s default
// storage partition.
scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory(
    Profile* profile) {
  return profile->GetDefaultStoragePartition()
      ->GetURLLoaderFactoryForBrowserProcess();
}

// Clears cached proxy HTTP auth entries matching `proxy_origins` (when
// non-empty) and closes all active and idle connections in `network_context`,
// running `done_callback` once both operations finish.
void FlushNetworkContextProxyState(
    network::mojom::NetworkContext* network_context,
    const std::vector<url::Origin>& proxy_origins,
    base::OnceClosure done_callback) {
  if (!proxy_origins.empty()) {
    auto filter = network::mojom::ClearDataFilter::New();
    filter->type = network::mojom::ClearDataFilter::Type::DELETE_MATCHES;
    filter->origins = proxy_origins;
    network_context->ClearHttpAuthCache(base::Time::Min(), base::Time::Max(),
                                        std::move(filter), base::DoNothing());
  }
  // `ClearHttpAuthCache()` only calls `CloseAllConnections()` when at least one
  // cache entry matched. Always follow up with `CloseAllConnections()` so open
  // HTTP/2 `SpdySession` or keep-alive proxy tunnels whose auth cache entries
  // were already evicted (or non-HTTP/unauthenticated proxies) are also closed,
  // and so `done_callback` fires strictly after both operations complete on
  // this pipe.
  network_context->CloseAllConnections(
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(done_callback)));
}

// Flushes proxy auth cache entries and open connections across every
// initialized NetworkContext belonging to `profile`, running `done_callback`
// once all contexts finish.
void FlushProfileProxyState(base::WeakPtr<Profile> profile,
                            const std::vector<url::Origin>& proxy_origins,
                            base::OnceClosure done_callback) {
  if (!done_callback) {
    done_callback = base::DoNothing();
  }

  // Skip flushing if the profile is gone or shutting down, while still
  // honoring the `done_callback` contract.
  if (!profile || profile->ShutdownStarted()) {
    std::move(done_callback).Run();
    return;
  }

  // Flush each initialized storage partition's NetworkContext concurrently and
  // invoke `done_callback` after all flushes complete.
  base::ConcurrentClosures concurrent;
  profile->ForEachLoadedStoragePartition(
      [&](content::StoragePartition* storage_partition) {
        if (storage_partition->IsNetworkContextInitialized()) {
          FlushNetworkContextProxyState(storage_partition->GetNetworkContext(),
                                        proxy_origins,
                                        concurrent.CreateClosure());
        }
      });
  std::move(concurrent).Done(std::move(done_callback));
}

}  // namespace

// static
enterprise_net::EnterpriseProxyService*
EnterpriseProxyServiceFactory::GetForProfile(Profile* profile) {
  return static_cast<enterprise_net::EnterpriseProxyService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

// static
EnterpriseProxyServiceFactory* EnterpriseProxyServiceFactory::GetInstance() {
  static base::NoDestructor<EnterpriseProxyServiceFactory> instance;
  return instance.get();
}

EnterpriseProxyServiceFactory::EnterpriseProxyServiceFactory()
    : ProfileKeyedServiceFactory(
          "EnterpriseProxyService",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOriginalOnly)
              .WithGuest(ProfileSelection::kNone)
              .WithAshInternals(ProfileSelection::kNone)
              // Built only when EnterpriseNetworkAuthService exists for the
              // profile, which is gated for Isolated mode.
              .WithIsolatedMode(ProfileSelection::kOwnInstance)
              .Build()) {
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(EnterpriseNetworkAuthServiceFactory::GetInstance());
}

EnterpriseProxyServiceFactory::~EnterpriseProxyServiceFactory() = default;

std::unique_ptr<KeyedService>
EnterpriseProxyServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!enterprise_net::IsDynamicRouteFetchingEnabled()) {
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(context);
  // EnterpriseProxyService requires EnterpriseNetworkAuthService, which is not
  // created e.g. for Isolated mode profiles while Milestone 2 is disabled.
  enterprise_net::EnterpriseNetworkAuthService* auth_service =
      EnterpriseNetworkAuthServiceFactory::GetForProfile(profile);
  if (!auth_service) {
    return nullptr;
  }
  return std::make_unique<enterprise_net::EnterpriseProxyService>(
      profile->GetPrefs(), auth_service,
      base::BindRepeating(&GetURLLoaderFactory, profile), net::NetLog::Get(),
      /*user_agent=*/std::nullopt,
      base::BindRepeating(&FlushProfileProxyState, profile->GetWeakPtr()));
}

bool EnterpriseProxyServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool EnterpriseProxyServiceFactory::ServiceIsNULLWhileTesting() const {
  return true;
}
