// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/loader/keep_alive_url_loader_service.h"

#include <iterator>
#include <map>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/trace_event/typed_macros.h"
#include "base/unguessable_token.h"
#include "content/browser/loader/keep_alive_url_loader.h"
#include "content/browser/renderer_host/document_associated_data.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/runtime_feature_state/runtime_feature_state_document_data.h"
#include "content/public/browser/url_loader_throttles.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/common/features.h"

namespace {

constexpr size_t kMaxRetryCountsCacheSize = 1000u;

}  // namespace

namespace features {

const base::FeatureParam<size_t> kMaxRetriesPerFactory{
    &blink::features::kFetchRetry, "max_retries_per_factory", 20};
const base::FeatureParam<size_t> kMaxRetriesPerNetworkIsolationKey{
    &blink::features::kFetchRetry, "max_retries_per_nik", 50};

}  // namespace features

namespace content {

KeepAliveURLLoaderService::FactoryContext::FactoryContext(
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
    scoped_refptr<PolicyContainerHost> frame_policy_container_host)
    : factory(shared_url_loader_factory),
      policy_container_host(std::move(frame_policy_container_host)) {
  CHECK(policy_container_host);
}

KeepAliveURLLoaderService::FactoryContext::~FactoryContext() = default;

void KeepAliveURLLoaderService::FactoryContext::OnDidCommitNavigation(
    NavigationHandle* navigation_handle) {
  CHECK(navigation_handle);
  did_commit_navigation = true;
  weak_document_ptr =
      navigation_handle->GetRenderFrameHost()->GetWeakDocumentPtr();
  network_isolation_key =
      navigation_handle->GetRenderFrameHost()->GetNetworkIsolationKey();

  auto* rfh = static_cast<RenderFrameHostImpl*>(
      weak_document_ptr.AsRenderFrameHostIfValid());
  CHECK(rfh);
  // Not using `RenderFrameHostImpl::GetPageUkmSourceId()` which returns nothing
  // on prerendering page.
  ukm_source_id = navigation_handle->GetNextPageUkmSourceId();
  policy_container_host = rfh->policy_container_host();
  CHECK(policy_container_host);

  cached_is_fetch_retry_enabled.reset();
  // Cache the feature flag for the newly committed document while
  // `RenderFrameHostImpl` is guaranteed valid. This preserves feature
  // state for requests dispatched during document unload whose IPCs arrive
  // post-destruction.
  std::ignore = IsFetchRetryEnabled();
}

bool KeepAliveURLLoaderService::FactoryContext::WasInitiatorDocumentDestroyed()
    const {
  return did_commit_navigation && !weak_document_ptr.AsRenderFrameHostIfValid();
}

void KeepAliveURLLoaderService::FactoryContext::
    OnBeforeKeepAliveURLLoaderCreated(
        const network::ResourceRequest& resource_request) {
  if (auto* rfh = static_cast<RenderFrameHostImpl*>(
          weak_document_ptr.AsRenderFrameHostIfValid());
      rfh) {
    rfh->OnKeepAliveRequestCreated(resource_request);
  }
}

void KeepAliveURLLoaderService::FactoryContext::UpdateFactory(
    scoped_refptr<network::SharedURLLoaderFactory> new_factory) {
  factory = new_factory;
}

bool KeepAliveURLLoaderService::FactoryContext::IsFetchRetryEnabled() const {
  if (!base::FeatureList::IsEnabled(blink::features::kFetchRetry)) {
    return false;
  }
  std::optional<bool> overridden_state =
      base::FeatureList::GetStateIfOverridden(blink::features::kFetchRetry);
  if (overridden_state == std::make_optional(true)) {
    return true;
  }
  if (cached_is_fetch_retry_enabled.has_value()) {
    return *cached_is_fetch_retry_enabled;
  }
  if (auto* rfh = static_cast<RenderFrameHostImpl*>(
          weak_document_ptr.AsRenderFrameHostIfValid())) {
    if (auto* document_data =
            RuntimeFeatureStateDocumentData::GetForCurrentDocument(rfh)) {
      cached_is_fetch_retry_enabled =
          document_data->runtime_feature_state_read_context()
              .IsFetchRetryEnabled();
    }
  }
  return cached_is_fetch_retry_enabled.value_or(false);
}

// KeepAliveURLLoaderFactoriesBase is an abstract base class for creating and
// managing all the KeepAliveURLLoader instances created by multiple factories
// of the same `Interface`.
//
// The receivers of those factories should be managed in subclass, which
// implements `Interface` to bind factories from different RFHs.
//
// `Interface` supports mojo interfaces other than URLLoaderFactory as long as
// the provided arguments to a call to Interface::CreateLoader() able to satisfy
// KeepAliveURLLoader ctor's requirement.
//
// The lifetime of an instance of a subclass must be the same as the owning
// KeepAliveURLLoaderService.
template <typename Interface,
          template <typename> class PendingReceiverType,
          template <typename, typename> class ReceiverSetType>
class KeepAliveURLLoaderService::KeepAliveURLLoaderFactoriesBase {
 public:
  explicit KeepAliveURLLoaderFactoriesBase(KeepAliveURLLoaderService* service)
      : service_(service) {
    // `Unretained(this)` is safe because `this` owns `loader_receivers_`.
    loader_receivers_.set_disconnect_handler(base::BindRepeating(
        &KeepAliveURLLoaderFactoriesBase::OnLoaderDisconnected,
        base::Unretained(this)));
  }
  // Not copyable.
  KeepAliveURLLoaderFactoriesBase(const KeepAliveURLLoaderFactoriesBase&) =
      delete;
  KeepAliveURLLoaderFactoriesBase& operator=(
      const KeepAliveURLLoaderFactoriesBase&) = delete;

  // Called when the BrowserContext that owns `service_` is shutting down.
  void Shutdown() {
    // Notifies every loader synchronously which may not have chance to start
    // loading before shutting down. Snapshot WeakPtrs first because
    // `Shutdown()` may start a deferred loader and synchronously remove it if
    // cancelled by a throttle.
    std::vector<base::WeakPtr<KeepAliveURLLoader>> loaders;
    loaders.reserve(weak_ptr_loaders_.size());
    for (const auto& [_, weak_ptr_loader] : weak_ptr_loaders_) {
      loaders.push_back(weak_ptr_loader);
    }
    for (const auto& weak_ptr_loader : loaders) {
      if (weak_ptr_loader) {
        weak_ptr_loader->Shutdown();
      }
    }
  }

  void ClearKeepAliveURLLoaders(
      const StoragePartition::StorageKeyMatcherFunction& storage_key_matcher,
      bool clear_active_loaders,
      bool clear_inactive_loaders,
      std::vector<base::UnguessableToken>& cancelled_active_tokens) {
    std::vector<mojo::ReceiverId> loader_ids_to_remove;
    for (const auto& [loader_id, weak_ptr_loader] : weak_ptr_loaders_) {
      if (!weak_ptr_loader) {
        continue;
      }
      const bool has_active_loader = weak_ptr_loader->HasActiveURLLoader();
      if ((has_active_loader && !clear_active_loaders) ||
          (!has_active_loader && !clear_inactive_loaders)) {
        continue;
      }
      if (weak_ptr_loader->MatchesStorageKeyFilter(storage_key_matcher)) {
        if (has_active_loader) {
          cancelled_active_tokens.push_back(
              weak_ptr_loader->GetKeepAliveToken());
        }
        loader_ids_to_remove.push_back(loader_id);
      }
    }

    for (auto loader_id : loader_ids_to_remove) {
      RemoveLoader(loader_id);
    }
  }

  void DidObserveNewlyActiveDocumentWithNIK(
      const net::NetworkIsolationKey& nik) {
    for (const auto& [_, weak_ptr_loader] : weak_ptr_loaders_) {
      if (weak_ptr_loader) {
        weak_ptr_loader->DidObserveNewlyActiveDocumentWithNIK(nik);
      }
    }
  }

  // For testing only:
  base::WeakPtr<KeepAliveURLLoader> GetLoaderWithRequestIdForTesting(
      int32_t request_id) const {
    for (const auto& [_, weak_ptr_loader] : weak_ptr_loaders_) {
      if (weak_ptr_loader->request_id() == request_id) {
        return weak_ptr_loader;
      }
    }
    return nullptr;
  }

  size_t NumLoadersForTesting() const {
    return loader_receivers_.size() + disconnected_loaders_.size();
  }
  size_t NumDisconnectedLoadersForTesting() const {
    return disconnected_loaders_.size();
  }
  size_t NumLoadersAttemptingRetryForTesting(bool include_failed_retry) const {
    int count = 0;
    for (const auto& [_, weak_ptr_loader] : weak_ptr_loaders_) {
      if (weak_ptr_loader->IsAttemptingRetry(include_failed_retry)) {
        count++;
      }
    }
    return count;
  }

 protected:
  // Creates a new KeepAliveURLLoader from the factory of the `context` to load
  // `resource_request`. It returns a raw pointer to the loader already stored
  // in `service()`. Note that the caller must manually start the returned
  // loader.
  //
  // On calling, the initiator renderer that triggers this factory method
  // may have already be gone, e.g. a keepalive request initiated from an
  // unload handler. But as long as `context` exists, the necessary data for a
  // loader is ensured to exist.
  KeepAliveURLLoader* CreateKeepAliveURLLoader(
      PendingReceiverType<Interface> receiver,
      const scoped_refptr<FactoryContext>& context,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& resource_request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation) {
    CHECK(context);
    if (!resource_request.keepalive) {
      mojo::ReportBadMessage(
          "Unexpected `resource_request` in "
          "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
          "resource_request.keepalive must be true");
      return nullptr;
    }
    if (resource_request.trusted_params) {
      // Must use untrusted URLLoaderFactory. If not, the requesting renderer
      // should be aborted.
      mojo::ReportBadMessage(
          "Unexpected `resource_request` in "
          "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
          "resource_request.trusted_params must not be set");
      return nullptr;
    }
    if (resource_request.fetch_retry_options.has_value() &&
        !context->IsFetchRetryEnabled()) {
      mojo::ReportBadMessage(
          "Unexpected `resource_request` in "
          "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
          "resource_request.fetch_retry_options must not be set when "
          "FetchRetry is disabled");
      return nullptr;
    }

    // Notifies RenderFrameHostImpl (if any) that a fetch keepalive request is
    // created.
    context->OnBeforeKeepAliveURLLoaderCreated(resource_request);

    // Passes in the pending remote of `client` from a renderer so that `loader`
    // can forward response back to the renderer. If the initiator document has
    // already been destroyed, drop `client` so that the response is handled
    // entirely in the browser, the same as for a request whose renderer
    // disconnects after starting it.
    if (context->WasInitiatorDocumentDestroyed()) {
      client.reset();
    }
    CHECK(context->policy_container_host);
    auto loader = std::make_unique<KeepAliveURLLoader>(
        request_id, options, resource_request, std::move(client),
        traffic_annotation, context->factory,
        // `context` can be destroyed right at the end of this method if the
        // caller renderer is already unloaded, meaning `loader` also needs to
        // hold another refptr to ensure `PolicyContainerHost` alive.
        context->policy_container_host, context->weak_document_ptr,
        context->network_isolation_key, context->ukm_source_id,
        service_->storage_partition_,
        base::BindRepeating(&KeepAliveURLLoaderFactoriesBase::CreateThrottles,
                            base::Unretained(this), context->throttle_factory),
        base::PassKey<KeepAliveURLLoaderService>());
    // Adds a new loader receiver to the set held by `this`, binding the pending
    // `receiver` from a renderer to `raw_loader` with `loader` as its context.
    // The set will keep `loader` alive.
    auto* raw_loader = loader.get();
    auto receiver_id = loader_receivers_.Add(raw_loader, std::move(receiver),
                                             std::move(loader));
    raw_loader->set_on_delete_callback(
        base::BindOnce(&KeepAliveURLLoaderFactoriesBase::RemoveLoader,
                       base::Unretained(this), receiver_id));
    raw_loader->set_check_retry_eligibility_callback(base::BindRepeating(
        &KeepAliveURLLoaderFactoriesBase::CheckRetryEligibility,
        base::Unretained(this), context->network_isolation_key));
    raw_loader->set_on_retry_scheduled_callback(base::BindRepeating(
        &KeepAliveURLLoaderFactoriesBase::OnRetryScheduled,
        base::Unretained(this), context->network_isolation_key));
    weak_ptr_loaders_.emplace(receiver_id, std::move(raw_loader->GetWeakPtr()));

    if (service_->loader_test_observer_) {
      raw_loader->SetObserverForTesting(     // IN-TEST
          service_->loader_test_observer_);  // IN-TEST
    }

    return raw_loader;
  }

 private:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> CreateThrottles(
      const ContentBrowserClient::FetchLaterURLLoaderThrottleFactory&
          throttle_factory) {
    if (service_->url_loader_throttles_getter_for_testing_) {
      return service_->url_loader_throttles_getter_for_testing_
          .Run();  // IN-TEST
    }

    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    if (throttle_factory) {
      throttles = throttle_factory.Run();
    }

    // These throttles are also run by `blink::ThrottlingURLLoader`. However,
    // they have to be re-run here in case of handling in-browser redirects.
    // There is already a similar use case that also runs throttles in browser
    // in `SearchPrefetchRequest::StartPrefetchRequest()`. The review discussion
    // in https://crrev.com/c/2552723/3 suggests that running them again in
    // browser is fine.
    auto browser_throttles = CreateContentBrowserURLLoaderThrottlesForKeepAlive(
        service_->storage_partition_->browser_context(), FrameTreeNodeId());
    throttles.insert(throttles.end(),
                     std::make_move_iterator(browser_throttles.begin()),
                     std::make_move_iterator(browser_throttles.end()));
    return throttles;
  }

  void OnLoaderDisconnected() {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
    auto disconnected_loader_receiver_id = loader_receivers_.current_receiver();

    // The context of `disconnected_loader_receiver_id`, a KeepAliveURLLoader
    // object, has been removed from `loader_receivers_`, but it has to stay
    // alive to handle subsequent updates from network service. Move it into
    // `disconnected_loaders_` before calling `OnURLLoaderDisconnected()`,
    // because starting a deferred loader may synchronously cancel and remove
    // it.
    auto it = disconnected_loaders_
                  .emplace(disconnected_loader_receiver_id,
                           std::move(loader_receivers_.current_context()))
                  .first;

    // Let the KeepAliveURLLoader object itself aware of being disconnected.
    it->second->OnURLLoaderDisconnected();
  }

  void RemoveLoader(mojo::ReceiverId loader_receiver_id) {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
    TRACE_EVENT("loading", "KeepAliveURLLoaderFactoriesBase::RemoveLoader",
                "loader_id", loader_receiver_id);

    loader_receivers_.Remove(loader_receiver_id);
    disconnected_loaders_.erase(loader_receiver_id);
    weak_ptr_loaders_.erase(loader_receiver_id);
  }

  bool CheckRetryEligibility(const net::NetworkIsolationKey& key) {
    if (retry_count_ < features::kMaxRetriesPerFactory.Get()) {
      return service_->CheckRetryEligibility(key);
    }
    return false;
  }

  void OnRetryScheduled(const net::NetworkIsolationKey& key) {
    CHECK(CheckRetryEligibility(key));
    retry_count_++;
    service_->OnRetryScheduled(key);
  }

  // The total amount of retries scheduled for loaders owned by this factory.
  size_t retry_count_ = 0;

  // Guaranteed to exist, as `service_` owns this.
  raw_ptr<KeepAliveURLLoaderService> service_;

  // Holds all the KeepAliveURLLoader connected with remotes in renderers.
  // Each of them corresponds to the handling of one pending keepalive request.
  // Once a receiver is disconnected, its context should be moved to
  // `disconnected_loaders_`.
  ReceiverSetType<Interface, std::unique_ptr<KeepAliveURLLoader>>
      loader_receivers_;

  // Holds all the KeepAliveURLLoader that has been disconnected from renderers.
  // They should be kept alive until the request completes or fails.
  // The key is the mojo::ReceiverId assigned by `loader_receivers_`.
  std::map<mojo::ReceiverId, std::unique_ptr<KeepAliveURLLoader>>
      disconnected_loaders_;

  // Stores WeakPtr to all the instances of KeepAliveURLLoader created by this
  // group of factories, i.e. loaders from `loader_receivers_` and
  // `disconnected_loaders_`, to allow direct access to them when necessary.
  std::map<mojo::ReceiverId, base::WeakPtr<KeepAliveURLLoader>>
      weak_ptr_loaders_;
};

// A mojom::URLLoaderFactory to handle fetch keepalive requests.
//
// This factory can handle requests from multiple remotes of URLLoaderFactory
// from different renderers.
//
// Users should call `BindFactory()` first to register a pending receiver with
// this factory. A receiver stays until it gets disconnected from its remote in
// a renderer. Hence, its lifetime is roughly equal to the lifetime of its
// initiating renderer.
//
// On requested by a remote, i.e. calling
// `network::mojom::URLLoaderFactory::CreateLoaderAndStart()`, this factory will
// create a `KeepAliveURLLoader` to load a keepalive request. The loader will be
// held by the parent class until it either completes or fails to load the
// request. Note that a loader may outlive the FactoryContext that has created
// itself.
//
// See the "Implementation Details" section of the design doc
// https://docs.google.com/document/d/1ZzxMMBvpqn8VZBZKnb7Go8TWjnrGcXuLS_USwVVRUvY
class KeepAliveURLLoaderService::KeepAliveURLLoaderFactories final
    : public KeepAliveURLLoaderService::KeepAliveURLLoaderFactoriesBase<
          network::mojom::URLLoader,
          mojo::PendingReceiver,
          mojo::ReceiverSet>,
      public network::mojom::URLLoaderFactory {
 public:
  explicit KeepAliveURLLoaderFactories(KeepAliveURLLoaderService* service)
      : KeepAliveURLLoaderFactoriesBase(service) {}

  // Creates a `FactoryContext` to hold a refptr to
  // `network::SharedURLLoaderFactory`, which is constructed with
  // `subresource_proxying_factory_bundle`, and then bound with `receiver`.
  // `policy_container_host` must not be null.
  base::WeakPtr<FactoryContext> BindFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      scoped_refptr<network::SharedURLLoaderFactory>
          subresource_proxying_factory_bundle,
      scoped_refptr<PolicyContainerHost> policy_container_host) {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
    CHECK(policy_container_host);
    TRACE_EVENT("loading", "KeepAliveURLLoaderFactories::BindFactory");

    // Adds a new factory receiver to the set, binding the pending `receiver`
    // from to `this` with a new context that has frame-specific data and keeps
    // reference to `subresource_proxying_factory_bundle`.
    auto context = base::MakeRefCounted<FactoryContext>(
        std::move(subresource_proxying_factory_bundle),
        std::move(policy_container_host));
    auto weak_context = context->weak_ptr_factory.GetWeakPtr();
    loader_factory_receivers_.Add(this, std::move(receiver),
                                  std::move(context));
    return weak_context;
  }

  // `network::mojom::URLLoaderFactory` overrides:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> receiver,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& resource_request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
    TRACE_EVENT("loading", "KeepAliveURLLoaderFactories::CreateLoaderAndStart",
                "request_id", request_id);
    if (!base::FeatureList::IsEnabled(
            blink::features::kKeepAliveInBrowserMigration)) {
      mojo::ReportBadMessage(
          "Unexpected call to "
          "KeepAliveURLLoaderFactories::CreateLoaderAndStart()");
      return;
    }
    if (resource_request.is_fetch_later_api) {
      mojo::ReportBadMessage(
          "Unexpected `resource_request.is_fetch_later_api` in "
          "KeepAliveURLLoaderFactories::CreateLoaderAndStart(): "
          "must not be set");
      return;
    }

    auto* raw_loader = CreateKeepAliveURLLoader(
        std::move(receiver), loader_factory_receivers_.current_context(),
        request_id, options, resource_request, std::move(client),
        traffic_annotation);
    if (!raw_loader) {
      return;
    }

    // `raw_loader` must only be started after the above setup.
    // For non-FetchLater requests, they should be started immediately.
    // WARNING: `Start()` may synchronously delete `raw_loader`, so do not
    // access `raw_loader` after this call.
    raw_loader->Start();
  }
  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

    loader_factory_receivers_.Add(this, std::move(receiver),
                                  loader_factory_receivers_.current_context());
  }

 private:
  // Guaranteed to exist, as `service_` owns this object.
  raw_ptr<KeepAliveURLLoaderService> service_;

  // Receives `network::mojom::URLLoaderFactory` requests from renderers.
  // A receiver is added into this set after calling `BindFactory()`, and will
  // be removed once it is disconnected from the corresponding remote (usually
  // in a renderer).
  mojo::ReceiverSet<network::mojom::URLLoaderFactory,
                    scoped_refptr<FactoryContext>>
      loader_factory_receivers_;
};

// FetchLaterLoaderFactories handles requests from multiple remotes of
// FetchLaterLoaderFactory from different renderers.
//
// See also
// https://docs.google.com/document/d/1ZzxMMBvpqn8VZBZKnb7Go8TWjnrGcXuLS_USwVVRUvY
class KeepAliveURLLoaderService::FetchLaterLoaderFactories final
    : public KeepAliveURLLoaderService::KeepAliveURLLoaderFactoriesBase<
          blink::mojom::FetchLaterLoader,
          mojo::PendingAssociatedReceiver,
          mojo::AssociatedReceiverSet>,
      public blink::mojom::FetchLaterLoaderFactory {
 public:
  explicit FetchLaterLoaderFactories(KeepAliveURLLoaderService* service)
      : KeepAliveURLLoaderFactoriesBase(service) {}

  // Creates a `FactoryContext` to hold a refptr to `shared_url_loader_factory`,
  // and then bound with `receiver`.
  // `policy_container_host` must not be null.
  base::WeakPtr<FactoryContext> BindFactory(
      mojo::PendingAssociatedReceiver<blink::mojom::FetchLaterLoaderFactory>
          receiver,
      scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
      scoped_refptr<PolicyContainerHost> policy_container_host,
      WebContents* web_contents) {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
    CHECK(policy_container_host);
    TRACE_EVENT("loading", "FetchLaterLoaderFactories::BindFactory");

    // Adds a new factory receiver to the set, binding the pending `receiver`
    // from to `this` with a new context that has frame-specific data and keeps
    // reference to `shared_url_loader_factory`.
    auto context = base::MakeRefCounted<FactoryContext>(
        std::move(shared_url_loader_factory), std::move(policy_container_host));
    if (web_contents) {
      context->throttle_factory =
          GetContentClient()
              ->browser()
              ->CreateFetchLaterURLLoaderThrottleFactory(web_contents);
    }
    auto weak_context = context->weak_ptr_factory.GetWeakPtr();
    loader_factory_receivers_.Add(this, std::move(receiver),
                                  std::move(context));
    return weak_context;
  }

  // `blink::mojom::FetchLaterLoaderFactory` overrides:
  void CreateLoader(
      mojo::PendingAssociatedReceiver<blink::mojom::FetchLaterLoader> receiver,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& resource_request,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
    TRACE_EVENT("loading", "FetchLaterLoaderFactories::CreateLoader",
                "request_id", request_id);
    if (!base::FeatureList::IsEnabled(blink::features::kFetchLaterAPI)) {
      mojo::ReportBadMessage(
          "Unexpected call to "
          "FetchLaterLoaderFactories::CreateLoader()");
      return;
    }
    if (!resource_request.is_fetch_later_api) {
      mojo::ReportBadMessage(
          "Unexpected `resource_request.is_fetch_later_api` in "
          "FetchLaterLoaderFactories::CreateLoader(): must be set");
      return;
    }

    CreateKeepAliveURLLoader(std::move(receiver),
                             loader_factory_receivers_.current_context(),
                             request_id, options, resource_request,
                             mojo::NullRemote(), traffic_annotation);
    // See also `OnLoaderDisconnected()` for when `raw_loader` will be started.
  }

  void Clone(
      mojo::PendingAssociatedReceiver<blink::mojom::FetchLaterLoaderFactory>
          receiver) override {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

    loader_factory_receivers_.Add(this, std::move(receiver),
                                  loader_factory_receivers_.current_context());
  }

 private:
  // Receives `blink::mojom::FetchLaterLoaderFactory` requests from renderers.
  // A receiver is added into this set after calling `BindFactory()`, and will
  // be removed once it is disconnected from the corresponding remote in a
  // renderer.
  mojo::AssociatedReceiverSet<blink::mojom::FetchLaterLoaderFactory,
                              scoped_refptr<FactoryContext>>
      loader_factory_receivers_;
};

KeepAliveURLLoaderService::KeepAliveURLLoaderService(
    StoragePartitionImpl* storage_partition)
    : storage_partition_(storage_partition),
      retry_counts_(kMaxRetryCountsCacheSize) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(storage_partition_);

  url_loader_factories_ = std::make_unique<KeepAliveURLLoaderFactories>(this);
  fetch_later_loader_factories_ =
      std::make_unique<FetchLaterLoaderFactories>(this);
}

KeepAliveURLLoaderService::~KeepAliveURLLoaderService() = default;

base::WeakPtr<KeepAliveURLLoaderService::FactoryContext>
KeepAliveURLLoaderService::BindFactory(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
    scoped_refptr<network::SharedURLLoaderFactory>
        subresource_proxying_factory_bundle,
    scoped_refptr<PolicyContainerHost> policy_container_host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(subresource_proxying_factory_bundle);
  CHECK(policy_container_host);

  return url_loader_factories_->BindFactory(
      std::move(receiver), std::move(subresource_proxying_factory_bundle),
      std::move(policy_container_host));
}

base::WeakPtr<KeepAliveURLLoaderService::FactoryContext>
KeepAliveURLLoaderService::BindFetchLaterLoaderFactory(
    mojo::PendingAssociatedReceiver<blink::mojom::FetchLaterLoaderFactory>
        receiver,
    scoped_refptr<network::SharedURLLoaderFactory>
        subresource_proxying_factory_bundle,
    scoped_refptr<PolicyContainerHost> policy_container_host,
    WebContents* web_contents) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(subresource_proxying_factory_bundle);
  CHECK(policy_container_host);

  return fetch_later_loader_factories_->BindFactory(
      std::move(receiver), std::move(subresource_proxying_factory_bundle),
      std::move(policy_container_host), web_contents);
}

void KeepAliveURLLoaderService::Shutdown() {
  // Only fetch_later_loader_factories_ needs shutdown notification to handle
  // its non-started loaders.
  fetch_later_loader_factories_->Shutdown();
  // Notifies fetch keepalive loader factories for it to log debugging metrics.
  url_loader_factories_->Shutdown();
}

void KeepAliveURLLoaderService::DidObserveNewlyActiveDocumentWithNIK(
    const net::NetworkIsolationKey& nik) {
  url_loader_factories_->DidObserveNewlyActiveDocumentWithNIK(nik);
  fetch_later_loader_factories_->DidObserveNewlyActiveDocumentWithNIK(nik);
}

bool KeepAliveURLLoaderService::CheckRetryEligibility(
    const net::NetworkIsolationKey& key) {
  auto it = retry_counts_.Get(key);
  if (it == retry_counts_.end()) {
    return true;
  }
  return it->second < features::kMaxRetriesPerNetworkIsolationKey.Get();
}

void KeepAliveURLLoaderService::OnRetryScheduled(
    const net::NetworkIsolationKey& key) {
  CHECK(CheckRetryEligibility(key));
  auto it = retry_counts_.Get(key);
  if (it == retry_counts_.end()) {
    retry_counts_.Put(key, 1);
  } else {
    retry_counts_.Put(key, it->second + 1);
  }
}

base::WeakPtr<KeepAliveURLLoader>
KeepAliveURLLoaderService::GetLoaderWithRequestIdForTesting(
    int32_t request_id) const {
  if (auto loader = url_loader_factories_->GetLoaderWithRequestIdForTesting(
          request_id)) {  // IN-TEST
    return loader;
  }
  return fetch_later_loader_factories_->GetLoaderWithRequestIdForTesting(
      request_id);  // IN-TEST
}

std::vector<base::UnguessableToken>
KeepAliveURLLoaderService::ClearKeepAliveURLLoaders(
    const StoragePartition::StorageKeyMatcherFunction& storage_key_matcher,
    bool clear_active_loaders,
    bool clear_inactive_loaders) {
  std::vector<base::UnguessableToken> cancelled_active_tokens;
  url_loader_factories_->ClearKeepAliveURLLoaders(
      storage_key_matcher, clear_active_loaders, clear_inactive_loaders,
      cancelled_active_tokens);
  fetch_later_loader_factories_->ClearKeepAliveURLLoaders(
      storage_key_matcher, clear_active_loaders, clear_inactive_loaders,
      cancelled_active_tokens);
  return cancelled_active_tokens;
}

size_t KeepAliveURLLoaderService::NumLoadersForTesting() const {
  return url_loader_factories_->NumLoadersForTesting() +         // IN-TEST
         fetch_later_loader_factories_->NumLoadersForTesting();  // IN-TEST
}

size_t KeepAliveURLLoaderService::NumDisconnectedLoadersForTesting() const {
  return url_loader_factories_->NumDisconnectedLoadersForTesting() +  // IN-TEST
         fetch_later_loader_factories_
             ->NumDisconnectedLoadersForTesting();  // IN-TEST
}

size_t KeepAliveURLLoaderService::NumLoadersAttemptingRetryForTesting(
    bool include_failed_retry) const {
  return url_loader_factories_->NumLoadersAttemptingRetryForTesting(
             include_failed_retry) +  // IN-TEST
         fetch_later_loader_factories_->NumLoadersAttemptingRetryForTesting(
             include_failed_retry);  // IN-TEST
}

void KeepAliveURLLoaderService::SetLoaderObserverForTesting(
    scoped_refptr<KeepAliveURLLoader::TestObserver> observer) {
  loader_test_observer_ = observer;
}

void KeepAliveURLLoaderService::SetURLLoaderThrottlesGetterForTesting(
    KeepAliveURLLoader::URLLoaderThrottlesGetter
        url_loader_throttles_getter_for_testing) {
  url_loader_throttles_getter_for_testing_ =
      std::move(url_loader_throttles_getter_for_testing);
}

}  // namespace content
