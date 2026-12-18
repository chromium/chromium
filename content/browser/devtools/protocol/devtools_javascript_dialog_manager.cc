// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/protocol/devtools_javascript_dialog_manager.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/unguessable_token.h"
#include "content/browser/devtools/protocol/page.h"
#include "content/browser/devtools/protocol/page_handler.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents_delegate.h"
#include "url/gurl.h"

namespace content::protocol {

namespace {

std::vector<base::WeakPtr<PageHandler>> GetEnabledPageHandlers(
    WebContents* web_contents) {
  std::vector<base::WeakPtr<PageHandler>> result;
  FrameTreeNode* root =
      static_cast<WebContentsImpl*>(web_contents)->GetPrimaryFrameTree().root();
  if (!root) {
    return result;
  }
  DevToolsAgentHostImpl* agent_host =
      RenderFrameDevToolsAgentHost::GetFor(root);
  if (!agent_host) {
    return result;
  }
  for (auto* handler : PageHandler::ForAgentHost(agent_host)) {
    if (handler->enabled()) {
      result.push_back(handler->GetWeakPtr());
    }
  }
  return result;
}

}  // namespace

WEB_CONTENTS_USER_DATA_KEY_IMPL(DevToolsJavaScriptDialogManager);

DevToolsJavaScriptDialogManager::DevToolsJavaScriptDialogManager(
    WebContents* web_contents)
    : WebContentsObserver(web_contents),
      WebContentsUserData<DevToolsJavaScriptDialogManager>(*web_contents) {}

DevToolsJavaScriptDialogManager::~DevToolsJavaScriptDialogManager() = default;

// static
bool DevToolsJavaScriptDialogManager::HasEnabledPageHandlers(
    WebContents* web_contents) {
  return !GetEnabledPageHandlers(web_contents).empty();
}

// static
void DevToolsJavaScriptDialogManager::DidCloseJavaScriptDialog(
    WebContents* web_contents,
    const base::UnguessableToken& frame_id,
    bool success,
    const std::u16string& user_input) {
  if (auto* manager = FromWebContents(web_contents)) {
    manager->ResetPendingDialog();
  }
  std::vector<base::WeakPtr<PageHandler>> handlers =
      GetEnabledPageHandlers(web_contents);
  if (handlers.empty()) {
    return;
  }
  const std::string frame_id_str = frame_id.ToString();
  const std::string user_input_utf8 = base::UTF16ToUTF8(user_input);
  for (const base::WeakPtr<PageHandler>& handler : handlers) {
    if (handler && handler->enabled()) {
      handler->frontend()->JavascriptDialogClosed(frame_id_str, success,
                                                  user_input_utf8);
    }
  }
}

void DevToolsJavaScriptDialogManager::DidRunJavaScriptDialog(
    const GURL& url,
    const base::UnguessableToken& frame_id,
    const std::u16string& message,
    const std::u16string& default_prompt,
    JavaScriptDialogType dialog_type,
    bool has_non_devtools_handlers,
    DialogClosedCallback callback) {
  std::vector<base::WeakPtr<PageHandler>> handlers =
      GetEnabledPageHandlers(&GetWebContents());
  if (handlers.empty()) {
    return;
  }
  // TODO(crbug.com/571032889): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(pending_dialog_.is_null());
  pending_dialog_ = std::move(callback);
  ++pending_dialog_id_;
  pending_dialog_is_before_unload_ = false;
  pending_dialog_has_non_devtools_handler_ = has_non_devtools_handlers;
  std::string type = Page::DialogTypeEnum::Alert;
  if (dialog_type == JAVASCRIPT_DIALOG_TYPE_CONFIRM) {
    type = Page::DialogTypeEnum::Confirm;
  }
  if (dialog_type == JAVASCRIPT_DIALOG_TYPE_PROMPT) {
    type = Page::DialogTypeEnum::Prompt;
  }
  const std::string url_spec = url.spec();
  const std::string frame_id_str = frame_id.ToString();
  const std::string message_utf8 = base::UTF16ToUTF8(message);
  const std::string default_prompt_utf8 = base::UTF16ToUTF8(default_prompt);
  for (const base::WeakPtr<PageHandler>& handler : handlers) {
    if (handler && handler->enabled()) {
      handler->frontend()->JavascriptDialogOpening(
          url_spec, frame_id_str, message_utf8, type, has_non_devtools_handlers,
          default_prompt_utf8);
    }
  }
}

void DevToolsJavaScriptDialogManager::DidRunBeforeUnloadConfirm(
    const GURL& url,
    const base::UnguessableToken& frame_id,
    bool has_non_devtools_handlers,
    DialogClosedCallback callback) {
  std::vector<base::WeakPtr<PageHandler>> handlers =
      GetEnabledPageHandlers(&GetWebContents());
  if (handlers.empty()) {
    return;
  }
  // TODO(crbug.com/573951894): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(pending_dialog_.is_null());
  pending_dialog_ = std::move(callback);
  ++pending_dialog_id_;
  pending_dialog_is_before_unload_ = true;
  pending_dialog_has_non_devtools_handler_ = has_non_devtools_handlers;
  const std::string url_spec = url.spec();
  const std::string frame_id_str = frame_id.ToString();
  for (const base::WeakPtr<PageHandler>& handler : handlers) {
    if (handler && handler->enabled()) {
      handler->frontend()->JavascriptDialogOpening(
          url_spec, frame_id_str, std::string(),
          Page::DialogTypeEnum::Beforeunload, has_non_devtools_handlers,
          std::string());
    }
  }
}

void DevToolsJavaScriptDialogManager::CancelPendingDialog() {
  if (pending_dialog_.is_null() || pending_dialog_has_non_devtools_handler_) {
    return;
  }
  DialogClosedCallback callback = std::move(pending_dialog_);
  ResetPendingDialog();
  std::move(callback).Run(false, std::u16string());
}

void DevToolsJavaScriptDialogManager::OnPageHandlerDisabled() {
  if (!pending_dialog_.is_null() &&
      !HasEnabledPageHandlers(&GetWebContents())) {
    CancelOrResetPendingDialog();
  }
}

void DevToolsJavaScriptDialogManager::OnPageHandlerDisconnected() {
  if (pending_dialog_.is_null()) {
    return;
  }
  // Defer cancellation because PageHandler::SetRenderer() (via
  // DisconnectWebContents()) can be invoked during PrerenderHost::Activate(),
  // where notifying WebContentsObservers is forbidden and could destroy the
  // activating NavigationRequest.
  GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(
          &DevToolsJavaScriptDialogManager::OnPageHandlerDisconnectedTask,
          weak_factory_.GetWeakPtr(), pending_dialog_id_));
}

Response DevToolsJavaScriptDialogManager::HandleJavaScriptDialog(
    bool accept,
    std::optional<std::string> prompt_text) {
  if (pending_dialog_.is_null()) {
    return Response::InvalidParams("No dialog is showing");
  }

  std::u16string prompt_override;
  if (prompt_text.has_value()) {
    prompt_override = base::UTF8ToUTF16(prompt_text.value());
  }
  DialogClosedCallback callback = std::move(pending_dialog_);
  ResetPendingDialog();
  base::WeakPtr<WebContents> weak_web_contents = GetWebContents().GetWeakPtr();
  std::move(callback).Run(accept, prompt_override);

  // Clean up the dialog UI if any.
  if (weak_web_contents && weak_web_contents->GetDelegate()) {
    JavaScriptDialogManager* manager =
        weak_web_contents->GetDelegate()->GetJavaScriptDialogManager(
            weak_web_contents.get());
    if (manager) {
      manager->HandleJavaScriptDialog(
          weak_web_contents.get(), accept,
          prompt_text.has_value() ? &prompt_override : nullptr);
    }
  }

  return Response::Success();
}

void DevToolsJavaScriptDialogManager::DidStartNavigation(
    NavigationHandle* navigation_handle) {
  if (navigation_handle->IsInPrimaryMainFrame() &&
      !pending_dialog_is_before_unload_) {
    CancelPendingDialog();
  }
}

void DevToolsJavaScriptDialogManager::OnPageHandlerDisconnectedTask(
    uint64_t dialog_id) {
  if (pending_dialog_.is_null() || pending_dialog_id_ != dialog_id ||
      HasEnabledPageHandlers(&GetWebContents())) {
    return;
  }
  CancelOrResetPendingDialog();
}

void DevToolsJavaScriptDialogManager::CancelOrResetPendingDialog() {
  // Leave dialog hanging if there is a manager that can take care of it,
  // cancel and send ack otherwise.
  if (pending_dialog_has_non_devtools_handler_) {
    ResetPendingDialog();
    return;
  }
  CancelPendingDialog();
}

void DevToolsJavaScriptDialogManager::ResetPendingDialog() {
  pending_dialog_.Reset();
  pending_dialog_is_before_unload_ = false;
  pending_dialog_has_non_devtools_handler_ = false;
}

}  // namespace content::protocol
