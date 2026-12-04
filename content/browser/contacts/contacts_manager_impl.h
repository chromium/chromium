// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_CONTACTS_CONTACTS_MANAGER_IMPL_H_
#define CONTENT_BROWSER_CONTACTS_CONTACTS_MANAGER_IMPL_H_

#include "base/memory/weak_ptr.h"
#include "content/browser/contacts/contacts_provider.h"
#include "content/common/content_export.h"
#include "content/public/browser/document_service.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "third_party/blink/public/mojom/contacts/contacts_manager.mojom.h"

namespace content {

class RenderFrameHost;

class CONTENT_EXPORT ContactsManagerImpl
    : public DocumentService<blink::mojom::ContactsManager> {
 public:
  static void Create(
      RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::ContactsManager> receiver);

  static ContactsManagerImpl* CreateForTesting(
      RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::ContactsManager> receiver,
      std::unique_ptr<ContactsProvider> provider);

  ContactsManagerImpl(
      RenderFrameHost& render_frame_host,
      mojo::PendingReceiver<blink::mojom::ContactsManager> receiver,
      std::unique_ptr<ContactsProvider> provider,
      base::SelfDeletingPassKey key);
  ContactsManagerImpl(const ContactsManagerImpl&) = delete;
  ContactsManagerImpl& operator=(const ContactsManagerImpl&) = delete;

  void Select(bool multiple,
              bool include_names,
              bool include_emails,
              bool include_tel,
              bool include_addresses,
              bool include_icons,
              SelectCallback mojom_callback) override;

 private:
  ~ContactsManagerImpl() override;

  std::unique_ptr<ContactsProvider> contacts_provider_;

  // The source id to use when reporting back UKM statistics.
  ukm::SourceId source_id_ = ukm::kInvalidSourceId;

  base::WeakPtrFactory<ContactsManagerImpl> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_CONTACTS_CONTACTS_MANAGER_IMPL_H_
