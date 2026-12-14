// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_RENDERER_PASSWORD_MANAGER_REMOTE_ACTOR_CREDENTIAL_SHARING_EXTENSION_H_
#define CHROME_RENDERER_PASSWORD_MANAGER_REMOTE_ACTOR_CREDENTIAL_SHARING_EXTENSION_H_

#include <optional>

#include "base/auto_reset.h"
#include "base/functional/function_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "content/public/renderer/render_frame_observer.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "v8/include/v8-forward.h"
#include "v8/include/v8-promise.h"

namespace blink {
class WebLocalFrame;
}  // namespace blink

namespace content {
class RenderFrame;
}  // namespace content

namespace gin {
class Arguments;
}  // namespace gin

// Exposes the `chrome.requestAgentAuthentication`, `chrome.saveAgentPassword`,
// and `chrome.requestAgentManualAuthentication` JavaScript APIs to authorized
// main frame origins.
class RemoteActorCredentialSharingExtension
    : public content::RenderFrameObserver {
 public:
  static void Create(content::RenderFrame* render_frame);

  // Overrides `blink::Platform::IsLockedToSite()` for renderer tests that run
  // without a full site-isolated browser process.
  static base::AutoReset<std::optional<bool>> SetIsLockedToSiteForTesting(
      bool is_locked_to_site);

  explicit RemoteActorCredentialSharingExtension(
      content::RenderFrame* render_frame);
  ~RemoteActorCredentialSharingExtension() override;
  RemoteActorCredentialSharingExtension(
      const RemoteActorCredentialSharingExtension&) = delete;
  RemoteActorCredentialSharingExtension& operator=(
      const RemoteActorCredentialSharingExtension&) = delete;

  // content::RenderFrameObserver:
  void DidCreateNewDocument() override;
  void DidCreateScriptContext(v8::Local<v8::Context> context,
                              int32_t world_id) override;
  void OnDestruct() override;

 private:
  // Installs the javascript bindings.
  void Install(v8::Local<v8::Context> context);

  // Handles the Javascript call to requestAgentAuthentication.
  void RequestAgentAuthentication(gin::Arguments* args);

  // Handles the Javascript call to saveAgentPassword.
  void SaveAgentPassword(gin::Arguments* args);

  // Handles the Javascript call to requestAgentManualAuthentication.
  void RequestAgentManualAuthentication(gin::Arguments* args);

  // Consumes transient user activation in the renderer (or the one-time
  // same-site opener popup fallback), falling back to querying
  // `is_activation_required` only when no activation is present.
  bool ConsumeValidUserActivation(
      blink::WebLocalFrame* web_frame,
      base::FunctionRef<bool()> is_activation_required);

  // Runs the Javascript callback on completion.
  void RunCompletionCallback(std::unique_ptr<v8::Global<v8::Function>> callback,
                             bool success);

  // Resolves `resolver` in the current main world script context if its
  // creation context still matches (preventing cross-document UXSS leaks).
  void ResolvePromiseInMainWorld(
      std::unique_ptr<v8::Global<v8::Promise::Resolver>> resolver,
      base::FunctionRef<v8::Local<v8::Value>(v8::Isolate*,
                                             v8::Local<v8::Context>)>
          create_result);

  // Resolves the Javascript Promise returned by saveAgentPassword.
  void OnSaveAgentPasswordCompleted(
      std::unique_ptr<v8::Global<v8::Promise::Resolver>> resolver,
      chrome::mojom::SaveAgentPasswordResult result);

  // Resolves the Javascript Promise returned by
  // requestAgentManualAuthentication.
  void OnRequestAgentManualAuthenticationCompleted(
      std::unique_ptr<v8::Global<v8::Promise::Resolver>> resolver,
      chrome::mojom::RequestAgentManualAuthenticationResult result);

  // Helper method to retrieve the remote mojo interface host.
  chrome::mojom::RemoteActorCredentialSharing& GetRemoteInterface();

  // Whether this document was loaded in an opened window/popup via a
  // user-activated navigation and has not yet consumed that initial activation.
  bool has_unconsumed_popup_activation_ = false;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      remote_interface_;

  base::WeakPtrFactory<RemoteActorCredentialSharingExtension> weak_ptr_factory_{
      this};
};

#endif  // CHROME_RENDERER_PASSWORD_MANAGER_REMOTE_ACTOR_CREDENTIAL_SHARING_EXTENSION_H_
