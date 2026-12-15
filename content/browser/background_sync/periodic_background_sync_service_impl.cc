// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/background_sync/periodic_background_sync_service_impl.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/memory/self_deleting.h"
#include "content/browser/background_sync/background_sync_context_impl.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/document_service.h"
#include "content/public/browser/render_frame_host.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"

namespace content {

namespace {

// Deletes the PeriodicBackgroundSyncServiceImpl when the connected document is
// destroyed or navigates cross-document.
class DocumentHelper
    : public DocumentService<blink::mojom::PeriodicBackgroundSyncService> {
 public:
  DocumentHelper(
      std::unique_ptr<PeriodicBackgroundSyncServiceImpl> service,
      RenderFrameHost& render_frame_host,
      mojo::PendingReceiver<blink::mojom::PeriodicBackgroundSyncService>
          receiver,
      base::SelfDeletingPassKey key)
      : DocumentService(render_frame_host, std::move(receiver), key),
        service_(std::move(service)) {
    CHECK(service_);
  }

  DocumentHelper(const DocumentHelper&) = delete;
  DocumentHelper& operator=(const DocumentHelper&) = delete;

  // blink::mojom::PeriodicBackgroundSyncService:
  void Register(blink::mojom::SyncRegistrationOptionsPtr options,
                int64_t sw_registration_id,
                RegisterCallback callback) override {
    service_->Register(std::move(options), sw_registration_id,
                       std::move(callback));
  }
  void Unregister(int64_t sw_registration_id,
                  const std::string& tag,
                  UnregisterCallback callback) override {
    service_->Unregister(sw_registration_id, tag, std::move(callback));
  }
  void GetRegistrations(int64_t sw_registration_id,
                        GetRegistrationsCallback callback) override {
    service_->GetRegistrations(sw_registration_id, std::move(callback));
  }

 private:
  ~DocumentHelper() override = default;

  const std::unique_ptr<PeriodicBackgroundSyncServiceImpl> service_;
};

}  // namespace

// static
void PeriodicBackgroundSyncServiceImpl::CreateForFrame(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::PeriodicBackgroundSyncService>
        receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(render_frame_host);
  auto* storage_partition = static_cast<StoragePartitionImpl*>(
      render_frame_host->GetStoragePartition());
  base::MakeSelfDeleting<DocumentHelper>(
      std::make_unique<PeriodicBackgroundSyncServiceImpl>(
          storage_partition->GetBackgroundSyncContext(),
          render_frame_host->GetStorageKey(), render_frame_host->GetProcess(),
          render_frame_host->GetWeakDocumentPtr()),
      *render_frame_host, std::move(receiver));
}

PeriodicBackgroundSyncServiceImpl::PeriodicBackgroundSyncServiceImpl(
    scoped_refptr<BackgroundSyncContextImpl> background_sync_context,
    const blink::StorageKey& storage_key,
    RenderProcessHost* render_process_host,
    std::optional<WeakDocumentPtr> weak_document_ptr)
    : background_sync_context_(std::move(background_sync_context)),
      storage_key_(storage_key) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  CHECK(background_sync_context_, base::NotFatalUntil::M159);

  registration_helper_ = std::make_unique<BackgroundSyncRegistrationHelper>(
      background_sync_context_, render_process_host,
      std::move(weak_document_ptr));
  CHECK(registration_helper_, base::NotFatalUntil::M159);
}

PeriodicBackgroundSyncServiceImpl::~PeriodicBackgroundSyncServiceImpl() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
}

void PeriodicBackgroundSyncServiceImpl::Register(
    blink::mojom::SyncRegistrationOptionsPtr options,
    int64_t sw_registration_id,
    RegisterCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  CHECK(options, base::NotFatalUntil::M159);

  if (options->min_interval < 0) {
    registration_helper_->NotifyInvalidOptionsProvided(std::move(callback));
    return;
  }

  if (!registration_helper_->ValidateSWRegistrationID(sw_registration_id,
                                                      storage_key_)) {
    std::move(callback).Run(blink::mojom::BackgroundSyncError::STORAGE,
                            /* options= */ nullptr);
    return;
  }

  registration_helper_->Register(std::move(options), sw_registration_id,
                                 std::move(callback));
}

void PeriodicBackgroundSyncServiceImpl::Unregister(
    int64_t sw_registration_id,
    const std::string& tag,
    UnregisterCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  if (!registration_helper_->ValidateSWRegistrationID(sw_registration_id,
                                                      storage_key_)) {
    std::move(callback).Run(blink::mojom::BackgroundSyncError::STORAGE);
    return;
  }

  BackgroundSyncManager* background_sync_manager =
      background_sync_context_->background_sync_manager();
  CHECK(background_sync_manager, base::NotFatalUntil::M159);
  background_sync_manager->UnregisterPeriodicSync(
      sw_registration_id, tag,
      base::BindOnce(&PeriodicBackgroundSyncServiceImpl::OnUnregisterResult,
                     weak_ptr_factory_.GetWeakPtr(),
                     mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                         std::move(callback),
                         blink::mojom::BackgroundSyncError::STORAGE)));
}

void PeriodicBackgroundSyncServiceImpl::GetRegistrations(
    int64_t sw_registration_id,
    GetRegistrationsCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  if (!registration_helper_->ValidateSWRegistrationID(sw_registration_id,
                                                      storage_key_)) {
    std::move(callback).Run(blink::mojom::BackgroundSyncError::STORAGE,
                            /* registrations= */ {});
    return;
  }

  BackgroundSyncManager* background_sync_manager =
      background_sync_context_->background_sync_manager();
  CHECK(background_sync_manager, base::NotFatalUntil::M159);

  background_sync_manager->GetPeriodicSyncRegistrations(
      sw_registration_id,
      base::BindOnce(
          &BackgroundSyncRegistrationHelper::OnGetRegistrationsResult,
          registration_helper_->GetWeakPtr(),
          mojo::WrapCallbackWithDefaultInvokeIfNotRun(
              std::move(callback), blink::mojom::BackgroundSyncError::STORAGE,
              std::vector<blink::mojom::SyncRegistrationOptionsPtr>())));
}

void PeriodicBackgroundSyncServiceImpl::OnUnregisterResult(
    UnregisterCallback callback,
    BackgroundSyncStatus status) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  if (!registration_helper_->IsContextValid(/*allow_inactive_document=*/true)) {
    std::move(callback).Run(blink::mojom::BackgroundSyncError::STORAGE);
    return;
  }

  std::move(callback).Run(
      static_cast<blink::mojom::BackgroundSyncError>(status));
}

}  // namespace content
