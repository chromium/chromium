// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_BACKGROUND_SYNC_BACKGROUND_SYNC_REGISTRATION_HELPER_H_
#define CONTENT_BROWSER_BACKGROUND_SYNC_BACKGROUND_SYNC_REGISTRATION_HELPER_H_

#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "content/browser/background_sync/background_sync_status.h"
#include "content/public/browser/background_sync_registration.h"
#include "content/public/browser/weak_document_ptr.h"
#include "third_party/blink/public/mojom/background_sync/background_sync.mojom.h"

namespace blink {
class StorageKey;
}  // namespace blink

namespace content {

class BackgroundSyncContextImpl;
class RenderProcessHost;

// Used by OneShotBackgroundSyncService and PeriodicBackgroundSyncService to
// create and get BackgroundSync registrations.
class BackgroundSyncRegistrationHelper {
 public:
  using RegisterCallback =
      base::OnceCallback<void(blink::mojom::BackgroundSyncError status,
                              blink::mojom::SyncRegistrationOptionsPtr result)>;
  using GetRegistrationsCallback = base::OnceCallback<void(
      blink::mojom::BackgroundSyncError status,
      std::vector<blink::mojom::SyncRegistrationOptionsPtr> results)>;

  BackgroundSyncRegistrationHelper(
      scoped_refptr<BackgroundSyncContextImpl> background_sync_context,
      RenderProcessHost* render_process_host,
      std::optional<WeakDocumentPtr> weak_document_ptr = std::nullopt);

  BackgroundSyncRegistrationHelper(const BackgroundSyncRegistrationHelper&) =
      delete;
  BackgroundSyncRegistrationHelper& operator=(
      const BackgroundSyncRegistrationHelper&) = delete;

  ~BackgroundSyncRegistrationHelper();

  bool IsContextValid(bool allow_inactive_document = false) const;
  bool ValidateSWRegistrationID(int64_t sw_registration_id,
                                const blink::StorageKey& storage_key,
                                bool allow_inactive_document = false);

  void Register(blink::mojom::SyncRegistrationOptionsPtr options,
                int64_t sw_registration_id,
                RegisterCallback callback);
  void DidResolveRegistration(
      blink::mojom::BackgroundSyncRegistrationInfoPtr registration_info);
  void OnRegisterResult(RegisterCallback callback,
                        BackgroundSyncStatus status,
                        std::unique_ptr<BackgroundSyncRegistration> result);
  void NotifyInvalidOptionsProvided(RegisterCallback callback) const;
  void OnGetRegistrationsResult(
      GetRegistrationsCallback callback,
      BackgroundSyncStatus status,
      std::vector<std::unique_ptr<BackgroundSyncRegistration>>
          result_registrations);

  base::WeakPtr<BackgroundSyncRegistrationHelper> GetWeakPtr();

 private:
  const scoped_refptr<BackgroundSyncContextImpl> background_sync_context_;
  int render_process_host_id_;
  // Weakly refers to the originating document (or ancestor document for a
  // dedicated worker). `std::nullopt` for service workers, which are not tied
  // to a document lifecycle.
  std::optional<WeakDocumentPtr> weak_document_ptr_;
  base::WeakPtrFactory<BackgroundSyncRegistrationHelper> weak_ptr_factory_{
      this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_BACKGROUND_SYNC_BACKGROUND_SYNC_REGISTRATION_HELPER_H_
