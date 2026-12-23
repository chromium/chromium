// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SYNC_TAB_CONTEXT_TAB_CONTEXT_DECRYPTION_TOKEN_BINDER_H_
#define CHROME_BROWSER_SYNC_TAB_CONTEXT_TAB_CONTEXT_DECRYPTION_TOKEN_BINDER_H_

#include "chrome/common/tab_context_decryption_token_extension.mojom.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace sync_tab_context {

// Binds the `TabContextDecryptionTokenExtension` Mojo interface for `rfh` when
// `syncer::kSyncEncryptedTabContext` is enabled and `rfh` hosts an active,
// live, non-error document in a primary, non-guest page on the allowed origin
// in a dedicated process. Drops `receiver` otherwise.
void BindTabContextDecryptionTokenExtension(
    mojo::PendingAssociatedReceiver<
        chrome::mojom::TabContextDecryptionTokenExtension> receiver,
    content::RenderFrameHost* rfh);

}  // namespace sync_tab_context

#endif  // CHROME_BROWSER_SYNC_TAB_CONTEXT_TAB_CONTEXT_DECRYPTION_TOKEN_BINDER_H_
