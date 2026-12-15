// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_BACKGROUND_SYNC_ONE_SHOT_BACKGROUND_SYNC_SERVICE_IMPL_H_
#define CONTENT_BROWSER_BACKGROUND_SYNC_ONE_SHOT_BACKGROUND_SYNC_SERVICE_IMPL_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "content/browser/background_sync/background_sync_manager.h"
#include "content/browser/background_sync/background_sync_registration_helper.h"
#include "content/common/content_export.h"
#include "content/public/browser/weak_document_ptr.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/background_sync/background_sync.mojom.h"

namespace content {

class BackgroundSyncContextImpl;
class RenderFrameHost;

class CONTENT_EXPORT OneShotBackgroundSyncServiceImpl
    : public blink::mojom::OneShotBackgroundSyncService {
 public:
  // Creates a document-scoped OneShotBackgroundSyncService bound to
  // `render_frame_host`.
  static void CreateForFrame(
      RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::OneShotBackgroundSyncService>
          receiver);

  OneShotBackgroundSyncServiceImpl(
      scoped_refptr<BackgroundSyncContextImpl> background_sync_context,
      const blink::StorageKey& storage_key,
      RenderProcessHost* render_process_host,
      std::optional<WeakDocumentPtr> weak_document_ptr = std::nullopt);

  OneShotBackgroundSyncServiceImpl(const OneShotBackgroundSyncServiceImpl&) =
      delete;
  OneShotBackgroundSyncServiceImpl& operator=(
      const OneShotBackgroundSyncServiceImpl&) = delete;

  ~OneShotBackgroundSyncServiceImpl() override;

  // blink::mojom::OneShotBackgroundSyncService methods:
  void Register(blink::mojom::SyncRegistrationOptionsPtr options,
                int64_t sw_registration_id,
                RegisterCallback callback) override;
  void DidResolveRegistration(blink::mojom::BackgroundSyncRegistrationInfoPtr
                                  registration_info) override;
  void GetRegistrations(int64_t sw_registration_id,
                        GetRegistrationsCallback callback) override;

 private:
  const scoped_refptr<BackgroundSyncContextImpl> background_sync_context_;

  blink::StorageKey storage_key_;

  std::unique_ptr<BackgroundSyncRegistrationHelper> registration_helper_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_BACKGROUND_SYNC_ONE_SHOT_BACKGROUND_SYNC_SERVICE_IMPL_H_
