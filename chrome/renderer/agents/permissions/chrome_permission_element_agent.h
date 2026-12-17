// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_RENDERER_AGENTS_PERMISSIONS_CHROME_PERMISSION_ELEMENT_AGENT_H_
#define CHROME_RENDERER_AGENTS_PERMISSIONS_CHROME_PERMISSION_ELEMENT_AGENT_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/function_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/unguessable_token.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "content/public/renderer/render_frame_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "v8/include/v8-forward.h"
#include "v8/include/v8-persistent-handle.h"

namespace content {
class RenderFrame;
}  // namespace content

namespace gfx {
class Size;
}  // namespace gfx

namespace agents {

// Injects the <chrome-agent-permission> custom element into top-level
// chrome-extension:// frames, embeds a browser-owned WebContents via
// SurfaceEmbed (<embed>) inside its closed shadow DOM, and bridges permission
// configuration and browser-side sizing/decision callbacks over per-prompt
// ChromePermissionPrompt / ChromePermissionClient Mojo pipes.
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
  class PromptBinding;

  void HandleCreatePrompt(v8::Local<v8::Function> callback);
  void OnPromptCreated(
      mojo::PendingRemote<mojom::ChromePermissionPrompt> prompt_remote,
      mojo::PendingReceiver<mojom::ChromePermissionClient> client_receiver,
      v8::Global<v8::Function> callback,
      const std::optional<base::UnguessableToken>& content_id);
  void HandleDestroyPrompt(const std::string& content_id);
  void HandleUpdateRequest(const std::string& content_id,
                           std::string conversation_id,
                           std::vector<int32_t> read_tab_ids,
                           std::vector<int32_t> actuate_tab_ids,
                           std::vector<std::string> origins);
  void HandleRegisterCallbacks(v8::Local<v8::Function> on_preferred_size,
                               v8::Local<v8::Function> on_decision);

  bool InvokeMainWorldCallback(
      const v8::Global<v8::Function>& global_callback,
      base::FunctionRef<std::vector<v8::Local<v8::Value>>(v8::Isolate*)>
          build_args);
  void DispatchPreferredSize(const base::UnguessableToken& content_id,
                             const gfx::Size& size);
  void DispatchDecision(const base::UnguessableToken& content_id, bool allowed);

  void EnsureHostBound();
  void ResetScriptHandles();

  mojo::Remote<mojom::ChromePermissionHost> host_;
  base::flat_map<base::UnguessableToken, std::unique_ptr<PromptBinding>>
      prompts_;

  v8::Global<v8::Function> on_preferred_size_callback_;
  v8::Global<v8::Function> on_decision_callback_;

  base::WeakPtrFactory<ChromePermissionElementAgent> weak_factory_{this};
};

}  // namespace agents

#endif  // CHROME_RENDERER_AGENTS_PERMISSIONS_CHROME_PERMISSION_ELEMENT_AGENT_H_
