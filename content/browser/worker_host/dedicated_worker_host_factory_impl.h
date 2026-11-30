// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WORKER_HOST_DEDICATED_WORKER_HOST_FACTORY_IMPL_H_
#define CONTENT_BROWSER_WORKER_HOST_DEDICATED_WORKER_HOST_FACTORY_IMPL_H_

#include "base/memory/self_deleting.h"
#include "content/browser/network/cross_origin_embedder_policy_reporter.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/common/content_export.h"
#include "content/public/browser/dedicated_worker_creator.h"
#include "content/public/browser/document_service.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/common/child_process_id.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/isolation_info.h"
#include "net/storage_access_api/status.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/client_security_state.mojom-forward.h"
#include "services/network/public/mojom/cross_origin_embedder_policy.mojom-forward.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom.h"
#include "url/origin.h"

namespace content {

class RenderFrameHost;

// A factory for creating DedicatedWorkerHosts. Its lifetime is scoped to the
// current document of the ancestor RenderFrameHost via DocumentService. It
// lives on the UI thread.
//
// A factory instance creates at most one `DedicatedWorkerHost` instance.
class CONTENT_EXPORT DedicatedWorkerHostFactoryImpl final
    : public DocumentService<blink::mojom::DedicatedWorkerHostFactory> {
 public:
  using CreateWorkerHostCallback = base::OnceCallback<void(
      const network::CrossOriginEmbedderPolicy&,
      mojo::PendingRemote<blink::mojom::BackForwardCacheControllerHost>)>;

  // Creates and binds an instance scoped to `ancestor_render_frame_host`'s
  // current document.
  //
  // `creator_client_security_state` specifies the client security state of
  // the creator frame or worker. Must not be nullptr.
  // `creator_policies` specifies the security policies of the creator.
  // `creator_network_restrictions_id` specifies the network restrictions of
  // the creator as per its connection allowlists.
  static void Create(
      RenderFrameHost& ancestor_render_frame_host,
      mojo::PendingReceiver<blink::mojom::DedicatedWorkerHostFactory> receiver,
      ChildProcessId worker_process_id,
      DedicatedWorkerCreator creator,
      WeakDocumentPtr ancestor_document,
      const blink::StorageKey& creator_storage_key,
      const net::IsolationInfo& isolation_info,
      network::mojom::ClientSecurityStatePtr creator_client_security_state,
      const PolicyContainerPolicies& creator_policies,
      base::WeakPtr<CrossOriginEmbedderPolicyReporter> creator_coep_reporter,
      const base::UnguessableToken& creator_network_restrictions_id);

  DedicatedWorkerHostFactoryImpl(
      RenderFrameHost& ancestor_render_frame_host,
      mojo::PendingReceiver<blink::mojom::DedicatedWorkerHostFactory> receiver,
      ChildProcessId worker_process_id,
      DedicatedWorkerCreator creator,
      WeakDocumentPtr ancestor_document,
      const blink::StorageKey& creator_storage_key,
      const net::IsolationInfo& isolation_info,
      network::mojom::ClientSecurityStatePtr creator_client_security_state,
      const PolicyContainerPolicies& creator_policies,
      base::WeakPtr<CrossOriginEmbedderPolicyReporter> creator_coep_reporter,
      const base::UnguessableToken& creator_network_restrictions_id,
      base::SelfDeletingPassKey key);

  DedicatedWorkerHostFactoryImpl(const DedicatedWorkerHostFactoryImpl&) =
      delete;
  DedicatedWorkerHostFactoryImpl& operator=(
      const DedicatedWorkerHostFactoryImpl&) = delete;

 private:
  // `this` can only be destroyed by DocumentService.
  ~DedicatedWorkerHostFactoryImpl() override;

  // blink::mojom::DedicatedWorkerHostFactory:
  void CreateWorkerHostAndStartScriptLoad(
      const blink::DedicatedWorkerToken& token,
      const GURL& script_url,
      network::mojom::CredentialsMode credentials_mode,
      blink::mojom::FetchClientSettingsObjectPtr
          outside_fetch_client_settings_object,
      mojo::PendingRemote<blink::mojom::BlobURLToken> blob_url_token,
      mojo::PendingRemote<blink::mojom::DedicatedWorkerHostFactoryClient>
          client,
      const network::ParsedPermissionsPolicy& allow_parameter) override;

  // The ID of the RenderProcessHost where the worker will live.
  const ChildProcessId worker_process_id_;

  // See comments on the corresponding members of DedicatedWorkerHost.
  const DedicatedWorkerCreator creator_;
  const WeakDocumentPtr ancestor_document_;

  // Storage key is used for storage partitioning, and for retrieving the
  // worker's origin.
  const blink::StorageKey creator_storage_key_;
  const net::IsolationInfo isolation_info_;

  // The client security state of the creator execution context.
  // Non-nullptr before a worker is created, i.e. `CreateWorkerHost()` or
  // `CreateWorkerHostAndStartScriptLoad()` is called. Nullptr afterwards.
  network::mojom::ClientSecurityStatePtr creator_client_security_state_;

  // The policies of the creator context.
  const PolicyContainerPolicies creator_policies_;

  base::WeakPtr<CrossOriginEmbedderPolicyReporter> creator_coep_reporter_;

  const base::UnguessableToken creator_network_restrictions_id_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_WORKER_HOST_DEDICATED_WORKER_HOST_FACTORY_IMPL_H_
