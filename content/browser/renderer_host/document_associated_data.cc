// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/document_associated_data.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/map_util.h"
#include "base/containers/queue.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/not_fatal_until.h"
#include "content/browser/navigation_or_document_handle.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/page_factory.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/document_service.h"
#include "content/public/browser/document_service_internal.h"
#include "content/public/browser/render_frame_host.h"
#include "net/cookies/cookie_setting_override.h"
#include "services/network/public/cpp/constants.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/blink/public/common/tokens/tokens.h"

namespace content {

namespace {
auto& GetDocumentTokenMap() {
  static base::NoDestructor<
      absl::flat_hash_map<blink::DocumentToken, RenderFrameHostImpl*>>
      map;
  return *map;
}
}  // namespace

RenderFrameHostImpl* DocumentAssociatedData::GetDocumentFromToken(
    base::PassKey<RenderFrameHostImpl>,
    const blink::DocumentToken& token) {
  return base::FindPtrOrNull(GetDocumentTokenMap(), token);
}

DocumentAssociatedData::DocumentAssociatedData(
    RenderFrameHostImpl& document,
    const blink::DocumentToken& token,
    const base::UnguessableToken& devtools_navigation_token)
    : token_(token),
      // Independent of `token_` so initial empty documents (and post-crash
      // reuse) have a browser-allocated loaderId without exposing
      // `DocumentToken` across processes. Updated via
      // `set_devtools_navigation_token()` only when a cross-document navigation
      // commits into a reused speculative or early-swapped RenderFrameHost.
      devtools_navigation_token_(devtools_navigation_token),
      network_restrictions_id_(
          base::MakeRefCounted<base::RefCountedData<base::UnguessableToken>>(
              network::GetNoOpNetworkRestrictionsId())),
      weak_factory_(&document) {
  CHECK(!devtools_navigation_token_.is_empty());
  auto [_, inserted] = GetDocumentTokenMap().insert({token_, &document});
  CHECK(inserted);

  // Only create page object for the main document as the PageImpl is 1:1 with
  // main document.
  if (!document.GetParent()) {
    PageDelegate* page_delegate = document.frame_tree()->page_delegate();
    CHECK(page_delegate, base::NotFatalUntil::M158);
    owned_page_ = PageFactory::Create(document, *page_delegate);
  }
}

DocumentAssociatedData::~DocumentAssociatedData() {
  TRACE_EVENT0("navigation", "DocumentAssociatedData::~DocumentAssociatedData");
  base::ScopedUmaHistogramTimer histogram_timer(
      "Navigation.DocumentAssociatedDataDestructor");
  decltype(services_) services;
  std::swap(services_, services);
  for (auto& service : services) {
    service->WillBeDestroyed(
        DocumentServiceDestructionReason::kEndOfDocumentLifetime);
    service->ResetAndDeleteThisInternal({});
  }

  // Explicitly clear all user data here, so that the other fields of
  // DocumentAssociatedData are still valid while user data is being destroyed.
  ClearAllUserData();

  // Explicitly clear all PageUserData here before destruction of |owned_page_|
  // (A std::unique_ptr's stored pointer value is (intentionally) undefined
  // during destruction (e.g. it could be nullptr)), so that |owned_page_| and
  // the other fields of DocumentAssociatedData are still valid and accessible
  // from RenderFrameHost interface while its page user data is being destroyed.
  if (owned_page_) {
    owned_page_->ClearAllUserData();
  }

  // Remove any network restrictions for this document from the network service.
  // The network_restrictions_id is ref-counted: multiple documents may share
  // the same id (e.g. initial empty documents inherit their creator's id).
  // Only the last document holding a reference should schedule the clearing.
  if (network_restrictions_id_->HasOneRef()) {
    StoragePartitionImpl* storage_partition =
        GetWeakPtr()->GetStoragePartition();
    if (storage_partition->HasNetworkRestrictions(
            network_restrictions_id_->data)) {
      storage_partition->ClearNetworkRestrictionsAfterDelay({
          network_restrictions_id_->data,
      });
    }
  }

  // Last in case any DocumentService / DocumentUserData service destructors try
  // to look up RenderFrameHosts by DocumentToken.
  CHECK_EQ(1u, GetDocumentTokenMap().erase(token_));
}

void DocumentAssociatedData::set_navigation_or_document_handle(
    scoped_refptr<NavigationOrDocumentHandle> handle) {
  navigation_or_document_handle_ = std::move(handle);
}

void DocumentAssociatedData::SetNetworkRestrictionsId(
    base::UnguessableToken network_restrictions_id) {
  CHECK(!network_restrictions_id.is_empty(), base::NotFatalUntil::M165);
  CHECK_EQ(network_restrictions_id_->data,
           network::GetNoOpNetworkRestrictionsId(), base::NotFatalUntil::M165);
  network_restrictions_id_ =
      base::MakeRefCounted<base::RefCountedData<base::UnguessableToken>>(
          network_restrictions_id);
}

void DocumentAssociatedData::ShareNetworkRestrictionsId(
    scoped_refptr<base::RefCountedData<base::UnguessableToken>>
        network_restrictions_id) {
  CHECK(network_restrictions_id, base::NotFatalUntil::M165);
  CHECK_EQ(network_restrictions_id_->data,
           network::GetNoOpNetworkRestrictionsId(), base::NotFatalUntil::M165);
  network_restrictions_id_ = std::move(network_restrictions_id);
}

base::UnguessableToken DocumentAssociatedData::NetworkRestrictionsId() const {
  CHECK(network_restrictions_id_, base::NotFatalUntil::M165);
  return network_restrictions_id_->data;
}

const scoped_refptr<base::RefCountedData<base::UnguessableToken>>&
DocumentAssociatedData::NetworkRestrictionsIdHandle() const {
  return network_restrictions_id_;
}

void DocumentAssociatedData::AddService(
    internal::DocumentServiceBase* service,
    base::PassKey<internal::DocumentServiceBase>) {
  services_.push_back(service);
}

void DocumentAssociatedData::RemoveService(
    internal::DocumentServiceBase* service,
    base::PassKey<internal::DocumentServiceBase>) {
  std::erase(services_, service);
}

void DocumentAssociatedData::AddPostPrerenderingActivationStep(
    base::OnceClosure callback) {
  CHECK_EQ(GetSafeRef()->GetLifecycleState(),
           RenderFrameHost::LifecycleState::kPrerendering);
  post_prerendering_activation_callbacks_.push(std::move(callback));
}

void DocumentAssociatedData::RunPostPrerenderingActivationSteps() {
  CHECK_NE(GetSafeRef()->GetLifecycleState(),
           RenderFrameHost::LifecycleState::kPrerendering);
  while (!post_prerendering_activation_callbacks_.empty()) {
    std::move(post_prerendering_activation_callbacks_.front()).Run();
    post_prerendering_activation_callbacks_.pop();
  }
}

void DocumentAssociatedData::PutCookieSettingOverride(
    net::CookieSettingOverride cookie_setting_override) {
  cookie_setting_overrides_.Put(cookie_setting_override);
}

void DocumentAssociatedData::SetCrashReportContextRegion(
    base::UnsafeSharedMemoryRegion region) {
  crash_report_storage_region_ = std::move(region);
}

void DocumentAssociatedData::RemoveCookieSettingOverride(
    net::CookieSettingOverride cookie_setting_override) {
  cookie_setting_overrides_.Remove(cookie_setting_override);
}

uint64_t DocumentAssociatedData::BindContextMenuClient(
    mojo::PendingAssociatedRemote<blink::mojom::ContextMenuClient> client) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (++next_context_menu_request_id_ == 0) {
    ++next_context_menu_request_id_;
  }
  active_context_menu_request_id_ = next_context_menu_request_id_;
  context_menu_client_.reset();
  context_menu_client_.Bind(std::move(client));
  context_menu_client_.reset_on_disconnect();
  return active_context_menu_request_id_;
}

void DocumentAssociatedData::ResetContextMenuClient() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  active_context_menu_request_id_ = 0;
  context_menu_client_.reset();
}

void DocumentAssociatedData::ExecuteCustomContextMenuCommand(
    uint64_t request_id,
    uint32_t action) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (request_id != 0 && active_context_menu_request_id_ == request_id &&
      context_menu_client_) {
    context_menu_client_->CustomContextMenuAction(action);
  }
}

void DocumentAssociatedData::NotifyContextMenuClosed(
    uint64_t request_id,
    const GURL& link_followed) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (request_id == 0 || active_context_menu_request_id_ != request_id) {
    return;
  }
  auto client = std::move(context_menu_client_);
  active_context_menu_request_id_ = 0;
  if (client) {
    client->ContextMenuClosed(link_followed);
  }
}

}  // namespace content
