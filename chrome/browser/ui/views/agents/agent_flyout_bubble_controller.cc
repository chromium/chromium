// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"

#include "base/strings/strcat.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "content/public/common/url_constants.h"
#include "net/base/url_util.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace agents {

namespace {

GURL GetFlyoutUrl(const extensions::ExtensionId& extension_id) {
  return net::AppendQueryParameter(
      GURL(base::StrCat({content::kChromeUIScheme, "://",
                         chrome::kChromeUIAgentsFlyoutHost, "/"})),
      "extension_id", extension_id);
}

}  // namespace

AgentFlyoutBubbleController::AgentFlyoutBubbleController(
    BrowserWindowInterface* browser)
    : browser_(browser) {}

AgentFlyoutBubbleController::~AgentFlyoutBubbleController() = default;

void AgentFlyoutBubbleController::Show(
    views::View* anchor,
    const extensions::ExtensionId& extension_id) {
  if (extension_id_ != extension_id || !bubble_manager_) {
    // The agent is part of the WebUI URL, so each agent needs its own bubble
    // manager.
    Close();
    extension_id_ = extension_id;
    bubble_manager_ = WebUIBubbleManager::Create<AgentsFlyoutUI>(
        browser_, GetFlyoutUrl(extension_id), IDS_AGENTS_FLYOUT_TITLE);
  }
  if (IsShowing()) {
    return;
  }
  bubble_manager_->ShowBubble(anchor, views::BubbleBorder::TOP_LEFT);
}

void AgentFlyoutBubbleController::Close() {
  if (bubble_manager_) {
    bubble_manager_->CloseBubble();
  }
}

bool AgentFlyoutBubbleController::IsShowing() const {
  if (!bubble_manager_) {
    return false;
  }
  views::Widget* widget = bubble_manager_->GetBubbleWidget();
  return widget && !widget->IsClosed();
}

}  // namespace agents
