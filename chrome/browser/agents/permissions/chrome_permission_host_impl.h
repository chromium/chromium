// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_PERMISSIONS_CHROME_PERMISSION_HOST_IMPL_H_
#define CHROME_BROWSER_AGENTS_PERMISSIONS_CHROME_PERMISSION_HOST_IMPL_H_

#include <stddef.h>

#include <memory>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/unguessable_token.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "content/public/browser/document_user_data.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace agents {

// Browser-side host for `<chrome-agent-permission>` elements, scoped to a
// single document via `DocumentUserData` and bound through `Create()`. Only
// binds for top-level `chrome-extension://` documents of agent extensions in
// regular profiles, creates and owns `chrome://agent-permission-prompt/`
// WebContents exposed via `surface_embed::SurfaceEmbedHandle`, and caps live
// prompts per document across rebinds.
class ChromePermissionHostImpl
    : public content::DocumentUserData<ChromePermissionHostImpl>,
      public mojom::ChromePermissionHost {
 public:
  // Upper bound on live prompt WebContents instances owned per document to
  // prevent unbounded allocation by a misbehaving renderer.
  static constexpr size_t kMaxPromptsPerDocument = 16;

  static void Create(
      content::RenderFrameHost* rfh,
      mojo::PendingReceiver<mojom::ChromePermissionHost> receiver);

  ChromePermissionHostImpl(const ChromePermissionHostImpl&) = delete;
  ChromePermissionHostImpl& operator=(const ChromePermissionHostImpl&) = delete;
  ~ChromePermissionHostImpl() override;

  // mojom::ChromePermissionHost:
  void CreatePrompt(mojo::PendingReceiver<mojom::ChromePermissionPrompt> prompt,
                    mojo::PendingRemote<mojom::ChromePermissionClient> client,
                    CreatePromptCallback callback) override;

  // Returns whether `content_id` identifies a live prompt WebContents owned by
  // this document.
  bool HasPrompt(const base::UnguessableToken& content_id) const;

  std::vector<content::WebContents*> GetPromptWebContentsForTesting();

 private:
  class PromptInstance;

  friend DocumentUserData;
  DOCUMENT_USER_DATA_KEY_DECL();

  explicit ChromePermissionHostImpl(content::RenderFrameHost* rfh);

  void BindReceiver(
      mojo::PendingReceiver<mojom::ChromePermissionHost> receiver);
  void OnPromptDisconnected(const base::UnguessableToken& content_id);

  mojo::Receiver<mojom::ChromePermissionHost> receiver_{this};
  // Live per-prompt instances owned by this document, keyed by their
  // SurfaceEmbedHandle ID.
  base::flat_map<base::UnguessableToken, std::unique_ptr<PromptInstance>>
      prompts_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_PERMISSIONS_CHROME_PERMISSION_HOST_IMPL_H_
