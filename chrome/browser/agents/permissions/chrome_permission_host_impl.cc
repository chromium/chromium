// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/permissions/chrome_permission_host_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/profiles/profile.h"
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
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {

DOCUMENT_USER_DATA_KEY_IMPL(ChromePermissionHostImpl);

// static
void ChromePermissionHostImpl::Create(
    content::RenderFrameHost* rfh,
    mojo::PendingReceiver<mojom::ChromePermissionHost> receiver) {
  if (!rfh || rfh->GetParentOrOuterDocument() || rfh->IsErrorDocument() ||
      rfh->GetLastCommittedOrigin().scheme() != extensions::kExtensionScheme) {
    return;
  }
  Profile* profile = Profile::FromBrowserContext(rfh->GetBrowserContext());
  if (!profile || !profile->IsRegularProfile()) {
    return;
  }
  const extensions::ExtensionId extension_id =
      extensions::util::GetExtensionIdFromFrame(rfh);
  const extensions::Extension* extension =
      !extension_id.empty() ? extensions::ExtensionRegistry::Get(profile)
                                  ->enabled_extensions()
                                  .GetByID(extension_id)
                            : nullptr;
  if (!extension || !extensions::AgentInfo::IsAgent(*extension)) {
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

void ChromePermissionHostImpl::CreatePrompt(CreatePromptCallback callback) {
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

  prompt_contents->GetController().LoadURL(
      GURL(chrome::kChromeUIAgentPermissionPromptURL), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());

  prompts_.emplace(content_id, std::move(prompt_contents));
  std::move(callback).Run(content_id);
}

void ChromePermissionHostImpl::DestroyPrompt(
    const base::UnguessableToken& content_id) {
  prompts_.erase(content_id);
}

bool ChromePermissionHostImpl::HasPrompt(
    const base::UnguessableToken& content_id) const {
  return prompts_.contains(content_id);
}

std::vector<content::WebContents*>
ChromePermissionHostImpl::GetPromptWebContentsForTesting() {
  std::vector<content::WebContents*> result;
  result.reserve(prompts_.size());
  for (const auto& [id, contents] : prompts_) {
    result.push_back(contents.get());
  }
  return result;
}

}  // namespace agents
