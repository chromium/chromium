// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_SMART_CARD_SMART_CARD_SERVICE_H_
#define CONTENT_BROWSER_SMART_CARD_SMART_CARD_SERVICE_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "base/containers/flat_set.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/memory/self_deleting.h"
#include "content/browser/smart_card/smart_card_histograms.h"
#include "content/common/content_export.h"
#include "content/public/browser/document_service.h"
#include "content/public/browser/smart_card_delegate.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/device/public/mojom/smart_card.mojom.h"
#include "third_party/blink/public/mojom/smart_card/smart_card.mojom.h"

namespace content {

class RenderFrameHost;

// SmartCardService provides an implementation of the SmartCardService mojom
// interface. This interface is used by Blink to implement the Web Smart Card
// API.
class CONTENT_EXPORT SmartCardService
    : public DocumentService<blink::mojom::SmartCardService>,
      public SmartCardDelegate::PermissionObserver {
 public:
  // Use this when creating from a document.
  static void Create(RenderFrameHost*,
                     mojo::PendingReceiver<blink::mojom::SmartCardService>);

  SmartCardService(
      RenderFrameHost& render_frame_host,
      mojo::PendingReceiver<blink::mojom::SmartCardService> receiver,
      mojo::PendingRemote<device::mojom::SmartCardContextFactory>
          context_factory,
      base::SelfDeletingPassKey key);

  // blink::mojom::SmartCardService overrides:
  void CreateContext(CreateContextCallback callback) override;

  // SmartCardDelegate::PermissionObserver overrides:
  void OnPermissionRevoked(const url::Origin& origin) override;

 private:
  class ContextWrapper;
  class ConnectionWrapper;
  class TransactionWrapper;

  ~SmartCardService() override;
  void OnContextCreated(CreateContextCallback callback,
                        ::device::mojom::SmartCardCreateContextResultPtr);
  void RemoveContextWrapper(ContextWrapper* wrapper);
  void OnConnectionCreated();
  void OnConnectionClosed(SmartCardConnectionClosedReason reason);
  uint64_t permission_revocation_generation() const {
    return permission_revocation_generation_;
  }

  size_t active_connection_count_ = 0;
  uint64_t permission_revocation_generation_ = 0;

  // Used to filter a reader name coming from an application, before
  // it can be shown to the user in a permission prompt.
  base::flat_set<std::string> valid_reader_names_;

  mojo::Remote<device::mojom::SmartCardContextFactory> context_factory_;
  base::flat_set<std::unique_ptr<ContextWrapper>, base::UniquePtrComparator>
      context_wrappers_;
  base::WeakPtrFactory<SmartCardService> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_SMART_CARD_SMART_CARD_SERVICE_H_
