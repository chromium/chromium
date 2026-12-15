// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/background_sync/one_shot_background_sync_service_impl.h"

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

namespace content {

namespace {

// Deletes the OneShotBackgroundSyncServiceImpl when the connected document is
// destroyed or navigates cross-document.
class DocumentHelper
    : public DocumentService<blink::mojom::OneShotBackgroundSyncService> {
 public:
  DocumentHelper(
      std::unique_ptr<OneShotBackgroundSyncServiceImpl> service,
      RenderFrameHost& render_frame_host,
      mojo::PendingReceiver<blink::mojom::OneShotBackgroundSyncService>
          receiver,
      base::SelfDeletingPassKey key)
      : DocumentService(render_frame_host, std::move(receiver), key),
        service_(std::move(service)) {
    CHECK(service_);
  }

  DocumentHelper(const DocumentHelper&) = delete;
  DocumentHelper& operator=(const DocumentHelper&) = delete;

  // blink::mojom::OneShotBackgroundSyncService:
  void Register(blink::mojom::SyncRegistrationOptionsPtr options,
                int64_t sw_registration_id,
                RegisterCallback callback) override {
    service_->Register(std::move(options), sw_registration_id,
                       std::move(callback));
  }
  void DidResolveRegistration(blink::mojom::BackgroundSyncRegistrationInfoPtr
                                  registration_info) override {
    service_->DidResolveRegistration(std::move(registration_info));
  }
  void GetRegistrations(int64_t sw_registration_id,
                        GetRegistrationsCallback callback) override {
    service_->GetRegistrations(sw_registration_id, std::move(callback));
  }

 private:
  ~DocumentHelper() override = default;

  const std::unique_ptr<OneShotBackgroundSyncServiceImpl> service_;
};

}  // namespace

// static
void OneShotBackgroundSyncServiceImpl::CreateForFrame(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::OneShotBackgroundSyncService>
        receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(render_frame_host);
  auto* storage_partition = static_cast<StoragePartitionImpl*>(
      render_frame_host->GetStoragePartition());
  base::MakeSelfDeleting<DocumentHelper>(
      std::make_unique<OneShotBackgroundSyncServiceImpl>(
          storage_partition->GetBackgroundSyncContext(),
          render_frame_host->GetStorageKey(), render_frame_host->GetProcess(),
          render_frame_host->GetWeakDocumentPtr()),
      *render_frame_host, std::move(receiver));
}

OneShotBackgroundSyncServiceImpl::OneShotBackgroundSyncServiceImpl(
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
}

OneShotBackgroundSyncServiceImpl::~OneShotBackgroundSyncServiceImpl() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
}

void OneShotBackgroundSyncServiceImpl::Register(
    blink::mojom::SyncRegistrationOptionsPtr options,
    int64_t sw_registration_id,
    RegisterCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  CHECK(options, base::NotFatalUntil::M159);

  if (options->min_interval != -1) {
    registration_helper_->NotifyInvalidOptionsProvided(std::move(callback));
    return;
  }

  if (!registration_helper_->ValidateSWRegistrationID(sw_registration_id,
                                                      storage_key_)) {
    std::move(callback).Run(blink::mojom::BackgroundSyncError::STORAGE,
                            /* registrations= */ nullptr);
    return;
  }

  registration_helper_->Register(std::move(options), sw_registration_id,
                                 std::move(callback));
}

void OneShotBackgroundSyncServiceImpl::DidResolveRegistration(
    blink::mojom::BackgroundSyncRegistrationInfoPtr registration_info) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  if (!registration_info ||
      !registration_helper_->ValidateSWRegistrationID(
          registration_info->service_worker_registration_id, storage_key_,
          /*allow_inactive_document=*/true)) {
    return;
  }

  registration_helper_->DidResolveRegistration(std::move(registration_info));
}

void OneShotBackgroundSyncServiceImpl::GetRegistrations(
    int64_t sw_registration_id,
    GetRegistrationsCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  if (!registration_helper_->ValidateSWRegistrationID(sw_registration_id,
                                                      storage_key_)) {
    std::move(callback).Run(blink::mojom::BackgroundSyncError::STORAGE,
                            /* options= */ {});
    return;
  }

  BackgroundSyncManager* background_sync_manager =
      background_sync_context_->background_sync_manager();
  CHECK(background_sync_manager, base::NotFatalUntil::M159);

  background_sync_manager->GetOneShotSyncRegistrations(
      sw_registration_id,
      base::BindOnce(
          &BackgroundSyncRegistrationHelper::OnGetRegistrationsResult,
          registration_helper_->GetWeakPtr(),
          mojo::WrapCallbackWithDefaultInvokeIfNotRun(
              std::move(callback), blink::mojom::BackgroundSyncError::STORAGE,
              std::vector<blink::mojom::SyncRegistrationOptionsPtr>())));
}

}  // namespace content
