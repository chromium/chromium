// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_RENDERER_AGENTS_PERMISSIONS_CHROME_PERMISSION_ELEMENT_AGENT_H_
#define CHROME_RENDERER_AGENTS_PERMISSIONS_CHROME_PERMISSION_ELEMENT_AGENT_H_

#include <stdint.h>

#include <optional>
#include <string>

#include "base/memory/weak_ptr.h"
#include "base/unguessable_token.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "content/public/renderer/render_frame_observer.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "v8/include/v8-forward.h"
#include "v8/include/v8-persistent-handle.h"

namespace content {
class RenderFrame;
}  // namespace content

namespace agents {

// Injects the <chrome-agent-permission> custom element into top-level
// chrome-extension:// frames and asks ChromePermissionHost to create a
// browser-owned WebContents embedded via SurfaceEmbed (<embed>) inside its
// closed shadow DOM.
class ChromePermissionElementAgent : public content::RenderFrameObserver {
 public:
  explicit ChromePermissionElementAgent(content::RenderFrame* render_frame);
  ChromePermissionElementAgent(const ChromePermissionElementAgent&) = delete;
  ChromePermissionElementAgent& operator=(const ChromePermissionElementAgent&) =
      delete;
  ~ChromePermissionElementAgent() override;

  // content::RenderFrameObserver:
  void DidCreateScriptContext(v8::Local<v8::Context> context,
                              int32_t world_id) override;
  void WillReleaseScriptContext(v8::Local<v8::Context> context,
                                int32_t world_id) override;
  void OnDestruct() override;

 private:
  void HandleCreatePrompt(v8::Local<v8::Function> callback);
  void OnPromptCreated(v8::Global<v8::Function> callback,
                       const std::optional<base::UnguessableToken>& content_id);
  void HandleDestroyPrompt(const std::string& content_id);

  void EnsureHostBound();

  mojo::Remote<mojom::ChromePermissionHost> host_;

  base::WeakPtrFactory<ChromePermissionElementAgent> weak_factory_{this};
};

}  // namespace agents

#endif  // CHROME_RENDERER_AGENTS_PERMISSIONS_CHROME_PERMISSION_ELEMENT_AGENT_H_
