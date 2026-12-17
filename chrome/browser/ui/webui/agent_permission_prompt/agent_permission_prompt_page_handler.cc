// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_page_handler.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "chrome/grit/generated_resources.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

constexpr int32_t kMaxOverlayDimension = 2000;

agent_permission_prompt::mojom::Decision ToMojomDecision(
    agents::ChromePermissionPromptState::Decision decision) {
  switch (decision) {
    case agents::ChromePermissionPromptState::Decision::kNone:
      return agent_permission_prompt::mojom::Decision::kNone;
    case agents::ChromePermissionPromptState::Decision::kAllowed:
      return agent_permission_prompt::mojom::Decision::kAllowed;
    case agents::ChromePermissionPromptState::Decision::kDenied:
      return agent_permission_prompt::mojom::Decision::kDenied;
  }
}

std::vector<agent_permission_prompt::mojom::TabEntryPtr> BuildTabEntries(
    Profile* profile,
    const std::vector<int32_t>& tab_ids) {
  std::vector<agent_permission_prompt::mojom::TabEntryPtr> entries;
  if (!profile) {
    return entries;
  }
  entries.reserve(tab_ids.size());
  for (int32_t tab_id : tab_ids) {
    extensions::WindowController* window = nullptr;
    content::WebContents* contents = nullptr;
    if (!extensions::ExtensionTabUtil::GetTabById(
            tab_id, profile, /*include_incognito=*/false, &window, &contents,
            nullptr) ||
        !window || !contents || contents->IsPrivileged() ||
        DevToolsWindow::IsDevToolsWindow(contents)) {
      continue;
    }
    auto entry = agent_permission_prompt::mojom::TabEntry::New();
    entry->tab_id = tab_id;
    std::string tab_title = base::UTF16ToUTF8(contents->GetTitle());
    const GURL& gurl = contents->GetLastCommittedURL();
    if (gurl.is_valid()) {
      entry->url = gurl.spec();
      std::string display_url =
          base::UTF16ToUTF8(url_formatter::FormatUrlForSecurityDisplay(
              gurl, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC));
      if (!tab_title.empty()) {
        entry->title = std::move(tab_title);
        entry->subtitle = !display_url.empty() ? display_url : entry->url;
      } else if (!display_url.empty()) {
        entry->title = std::move(display_url);
      } else {
        entry->title = entry->url;
      }
    } else if (!tab_title.empty()) {
      entry->title = std::move(tab_title);
    } else {
      entry->title =
          l10n_util::GetStringUTF8(IDS_AGENT_PERMISSION_PROMPT_UNKNOWN_TAB);
    }
    entries.push_back(std::move(entry));
  }
  return entries;
}

}  // namespace

AgentPermissionPromptPageHandler::AgentPermissionPromptPageHandler(
    content::WebContents* web_contents,
    mojo::PendingRemote<agent_permission_prompt::mojom::Page> page,
    mojo::PendingReceiver<agent_permission_prompt::mojom::PageHandler> receiver)
    : web_contents_(web_contents),
      page_(std::move(page)),
      receiver_(this, std::move(receiver)) {
  if (auto* state = GetPromptState()) {
    observation_.Observe(state);
  }
}

AgentPermissionPromptPageHandler::~AgentPermissionPromptPageHandler() = default;

void AgentPermissionPromptPageHandler::GetState(GetStateCallback callback) {
  std::move(callback).Run(BuildPromptState());
}

void AgentPermissionPromptPageHandler::Approve(uint64_t request_id) {
  auto* state = GetPromptState();
  if (!state || !state->current_request() ||
      state->request_id() != request_id ||
      state->last_decision() !=
          agents::ChromePermissionPromptState::Decision::kNone) {
    return;
  }
  state->RecordDecision(/*allowed=*/true);
}

void AgentPermissionPromptPageHandler::Deny(uint64_t request_id) {
  auto* state = GetPromptState();
  if (!state || !state->current_request() ||
      state->request_id() != request_id ||
      state->last_decision() !=
          agents::ChromePermissionPromptState::Decision::kNone) {
    return;
  }
  state->RecordDecision(/*allowed=*/false);
}

void AgentPermissionPromptPageHandler::SetPreferredSize(const gfx::Size& size) {
  if (size.width() <= 0 || size.height() <= 0) {
    return;
  }
  if (auto* state = GetPromptState()) {
    state->SetPreferredOverlaySize(
        gfx::Size(std::min(size.width(), kMaxOverlayDimension),
                  std::min(size.height(), kMaxOverlayDimension)));
  }
}

void AgentPermissionPromptPageHandler::OnPromptStateChanged() {
  if (page_.is_bound() && page_.is_connected()) {
    page_->OnPromptStateChanged(BuildPromptState());
  }
}

agents::ChromePermissionPromptState*
AgentPermissionPromptPageHandler::GetPromptState() {
  if (!web_contents_) {
    return nullptr;
  }
  return agents::ChromePermissionPromptState::FromWebContents(web_contents_);
}

agent_permission_prompt::mojom::PromptStatePtr
AgentPermissionPromptPageHandler::BuildPromptState() {
  auto payload = agent_permission_prompt::mojom::PromptState::New();
  auto* state = GetPromptState();
  const auto* request = state ? state->current_request() : nullptr;
  Profile* profile =
      web_contents_
          ? Profile::FromBrowserContext(web_contents_->GetBrowserContext())
          : nullptr;

  payload->request_id = state ? state->request_id() : 0;
  payload->requester = state ? state->requester_label() : "";
  payload->last_decision =
      state ? ToMojomDecision(state->last_decision())
            : agent_permission_prompt::mojom::Decision::kNone;

  if (request) {
    payload->read_tabs = BuildTabEntries(profile, request->read_tab_ids);
    payload->actuate_tabs = BuildTabEntries(profile, request->actuate_tab_ids);
    for (const url::Origin& origin : request->origins) {
      auto origin_entry = agent_permission_prompt::mojom::OriginEntry::New();
      origin_entry->origin = origin.Serialize();
      std::string display_label =
          base::UTF16ToUTF8(url_formatter::FormatOriginForSecurityDisplay(
              origin, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC));
      origin_entry->display_label = !display_label.empty()
                                        ? std::move(display_label)
                                        : origin_entry->origin;
      payload->origins.push_back(std::move(origin_entry));
    }
  }
  return payload;
}
