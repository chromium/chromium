// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/permissions/chrome_permission_host_impl.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/unguessable_token.h"
#include "chrome/browser/agents/permissions/chrome_permission_prompt_state.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "chrome/common/webui_url_constants.h"
#include "components/surface_embed/browser/surface_embed_handle.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_util.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace agents {

namespace {

constexpr size_t kMaxRequestedTabs = 64;
constexpr size_t kMaxRequestedOrigins = 64;
constexpr size_t kMaxConversationIdLength = 256;

std::optional<std::string> SanitizeConversationId(std::string_view raw_id) {
  std::string_view trimmed = base::TrimWhitespaceASCII(raw_id, base::TRIM_ALL);
  if (trimmed.size() > kMaxConversationIdLength) {
    return std::nullopt;
  }
  return std::string(trimmed);
}

std::vector<int32_t> SanitizeTabIds(const std::vector<int32_t>& raw_ids,
                                    const base::flat_set<int32_t>& exclude) {
  std::vector<int32_t> sanitized;
  base::flat_set<int32_t> seen;
  for (int32_t tab_id : raw_ids) {
    if (tab_id <= 0 || exclude.contains(tab_id) ||
        !seen.insert(tab_id).second) {
      continue;
    }
    sanitized.push_back(tab_id);
    if (sanitized.size() >= kMaxRequestedTabs) {
      break;
    }
  }
  return sanitized;
}

std::vector<url::Origin> SanitizeOrigins(
    const std::vector<url::Origin>& raw_origins) {
  std::vector<url::Origin> sanitized;
  base::flat_set<url::Origin> seen;
  for (const url::Origin& origin : raw_origins) {
    if (origin.opaque() ||
        (origin.scheme() != url::kHttpScheme &&
         origin.scheme() != url::kHttpsScheme) ||
        !seen.insert(origin).second) {
      continue;
    }
    sanitized.push_back(origin);
    if (sanitized.size() >= kMaxRequestedOrigins) {
      break;
    }
  }
  return sanitized;
}

const extensions::Extension* GetEnabledAgentExtension(
    content::RenderFrameHost* rfh) {
  if (!rfh) {
    return nullptr;
  }
  const extensions::ExtensionId extension_id =
      extensions::util::GetExtensionIdFromFrame(rfh);
  if (extension_id.empty()) {
    return nullptr;
  }
  auto* registry = extensions::ExtensionRegistry::Get(rfh->GetBrowserContext());
  if (!registry) {
    return nullptr;
  }
  const extensions::Extension* extension =
      registry->enabled_extensions().GetByID(extension_id);
  if (!extension || !extensions::AgentInfo::IsAgent(*extension)) {
    return nullptr;
  }
  return extension;
}

}  // namespace

class ChromePermissionHostImpl::PromptInstance
    : public mojom::ChromePermissionPrompt,
      public ChromePermissionPromptState::Observer {
 public:
  // `host` must be non-null and outlive `this`.
  PromptInstance(ChromePermissionHostImpl* host,
                 base::UnguessableToken content_id,
                 std::unique_ptr<content::WebContents> web_contents,
                 mojo::PendingReceiver<mojom::ChromePermissionPrompt> prompt,
                 mojo::PendingRemote<mojom::ChromePermissionClient> client)
      : host_(raw_ref<ChromePermissionHostImpl>::from_ptr(host)),
        content_id_(std::move(content_id)),
        web_contents_(std::move(web_contents)),
        receiver_(this, std::move(prompt)),
        client_(std::move(client)) {
    auto* state =
        ChromePermissionPromptState::FromWebContents(web_contents_.get());
    observation_.Observe(state);
    // Safe because `host_` owns this `PromptInstance` via `prompts_`, and
    // `this` owns `receiver_`, so destroying `host_` destroys `receiver_`
    // before the disconnect handler can run.
    receiver_.set_disconnect_handler(
        base::BindOnce(&ChromePermissionHostImpl::OnPromptDisconnected,
                       base::Unretained(&host_.get()), content_id_));
  }

  PromptInstance(const PromptInstance&) = delete;
  PromptInstance& operator=(const PromptInstance&) = delete;
  ~PromptInstance() override = default;

  content::WebContents* web_contents() { return web_contents_.get(); }

  // mojom::ChromePermissionPrompt:
  void UpdateRequest(mojom::ChromePermissionRequestPtr request) override {
    content::RenderFrameHost& rfh = host_->render_frame_host();
    if (!rfh.IsActive()) {
      return;
    }
    auto* state =
        ChromePermissionPromptState::FromWebContents(web_contents_.get());
    if (!state) {
      return;
    }
    const extensions::Extension* extension = GetEnabledAgentExtension(&rfh);
    if (!extension) {
      return;
    }
    std::optional<std::string> conversation_id =
        SanitizeConversationId(request->conversation_id);
    if (!conversation_id.has_value()) {
      return;
    }
    request->conversation_id = std::move(*conversation_id);
    request->actuate_tab_ids = SanitizeTabIds(request->actuate_tab_ids, {});
    const base::flat_set<int32_t> actuate_set(request->actuate_tab_ids.begin(),
                                              request->actuate_tab_ids.end());
    request->read_tab_ids = SanitizeTabIds(request->read_tab_ids, actuate_set);
    request->origins = SanitizeOrigins(request->origins);
    state->UpdateRequest(extension->id(), extension->name(),
                         std::move(request));
  }

  // ChromePermissionPromptState::Observer:
  void OnPreferredOverlaySizeChanged(const base::UnguessableToken& content_id,
                                     const gfx::Size& size) override {
    if (client_.is_bound()) {
      client_->OnPreferredSizeChanged(size);
    }
  }

  void OnDecision(const base::UnguessableToken& content_id,
                  bool allowed) override {
    if (client_.is_bound()) {
      client_->OnDecision(allowed);
    }
  }

 private:
  // Owns this `PromptInstance` via `prompts_`, so `host_` always outlives
  // `this`.
  const raw_ref<ChromePermissionHostImpl> host_;
  base::UnguessableToken content_id_;
  std::unique_ptr<content::WebContents> web_contents_;
  mojo::Receiver<mojom::ChromePermissionPrompt> receiver_;
  mojo::Remote<mojom::ChromePermissionClient> client_;
  base::ScopedObservation<ChromePermissionPromptState,
                          ChromePermissionPromptState::Observer>
      observation_{this};
};

DOCUMENT_USER_DATA_KEY_IMPL(ChromePermissionHostImpl);

// static
void ChromePermissionHostImpl::Create(
    content::RenderFrameHost* rfh,
    mojo::PendingReceiver<mojom::ChromePermissionHost> receiver) {
  if (!base::FeatureList::IsEnabled(features::kAgents) ||
      !base::FeatureList::IsEnabled(features::kAgentsPermissionElement)) {
    return;
  }
  if (!rfh || rfh->GetParentOrOuterDocument() || rfh->IsErrorDocument() ||
      rfh->GetLastCommittedOrigin().scheme() != extensions::kExtensionScheme) {
    return;
  }
  Profile* profile = Profile::FromBrowserContext(rfh->GetBrowserContext());
  if (!profile || !profile->IsRegularProfile()) {
    return;
  }
  if (!GetEnabledAgentExtension(rfh)) {
    return;
  }
  GetOrCreateForCurrentDocument(rfh)->BindReceiver(std::move(receiver));
}

ChromePermissionHostImpl::ChromePermissionHostImpl(
    content::RenderFrameHost* rfh)
    : DocumentUserData(rfh) {}

ChromePermissionHostImpl::~ChromePermissionHostImpl() = default;

void ChromePermissionHostImpl::BindReceiver(
    mojo::PendingReceiver<mojom::ChromePermissionHost> receiver) {
  receiver_.reset();
  receiver_.Bind(std::move(receiver));
}

void ChromePermissionHostImpl::CreatePrompt(
    mojo::PendingReceiver<mojom::ChromePermissionPrompt> prompt,
    mojo::PendingRemote<mojom::ChromePermissionClient> client,
    CreatePromptCallback callback) {
  if (!render_frame_host().IsActive() ||
      prompts_.size() >= kMaxPromptsPerDocument) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  std::unique_ptr<content::WebContents> prompt_contents =
      content::WebContents::Create(content::WebContents::CreateParams(
          render_frame_host().GetBrowserContext()));
  surface_embed::SurfaceEmbedHandle::CreateForWebContents(
      prompt_contents.get());
  auto* handle =
      surface_embed::SurfaceEmbedHandle::FromWebContents(prompt_contents.get());
  const base::UnguessableToken content_id = handle->id();

  ChromePermissionPromptState::CreateForWebContents(prompt_contents.get(),
                                                    content_id);

  prompt_contents->GetController().LoadURL(
      GURL(chrome::kChromeUIAgentPermissionPromptURL), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());

  auto instance = std::make_unique<PromptInstance>(
      this, content_id, std::move(prompt_contents), std::move(prompt),
      std::move(client));
  prompts_.emplace(content_id, std::move(instance));
  std::move(callback).Run(content_id);
}

void ChromePermissionHostImpl::OnPromptDisconnected(
    const base::UnguessableToken& content_id) {
  auto it = prompts_.find(content_id);
  if (it == prompts_.end()) {
    return;
  }
  std::unique_ptr<PromptInstance> removed = std::move(it->second);
  prompts_.erase(it);
}

bool ChromePermissionHostImpl::HasPrompt(
    const base::UnguessableToken& content_id) const {
  return prompts_.contains(content_id);
}

std::vector<content::WebContents*>
ChromePermissionHostImpl::GetPromptWebContentsForTesting() {
  std::vector<content::WebContents*> result;
  result.reserve(prompts_.size());
  for (const auto& [id, instance] : prompts_) {
    result.push_back(instance->web_contents());
  }
  return result;
}

}  // namespace agents
