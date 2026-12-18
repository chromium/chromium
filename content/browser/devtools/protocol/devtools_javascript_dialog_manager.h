// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_PROTOCOL_DEVTOOLS_JAVASCRIPT_DIALOG_MANAGER_H_
#define CONTENT_BROWSER_DEVTOOLS_PROTOCOL_DEVTOOLS_JAVASCRIPT_DIALOG_MANAGER_H_

#include <cstdint>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "content/browser/devtools/protocol/protocol.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/javascript_dialog_type.h"

class GURL;

namespace base {
class UnguessableToken;
}  // namespace base

namespace content {

class NavigationHandle;
class WebContents;

namespace protocol {

// Manages JavaScript dialogs (alert/confirm/prompt/beforeunload) for a
// WebContents across all enabled PageHandlers attached to its primary main
// frame's RenderFrameDevToolsAgentHost.
class DevToolsJavaScriptDialogManager
    : public WebContentsObserver,
      public WebContentsUserData<DevToolsJavaScriptDialogManager> {
 public:
  using DialogClosedCallback = JavaScriptDialogManager::DialogClosedCallback;

  DevToolsJavaScriptDialogManager(const DevToolsJavaScriptDialogManager&) =
      delete;
  DevToolsJavaScriptDialogManager& operator=(
      const DevToolsJavaScriptDialogManager&) = delete;
  ~DevToolsJavaScriptDialogManager() override;

  static bool HasEnabledPageHandlers(WebContents* web_contents);
  static void DidCloseJavaScriptDialog(WebContents* web_contents,
                                       const base::UnguessableToken& frame_id,
                                       bool success,
                                       const std::u16string& user_input);

  void DidRunJavaScriptDialog(const GURL& url,
                              const base::UnguessableToken& frame_id,
                              const std::u16string& message,
                              const std::u16string& default_prompt,
                              JavaScriptDialogType dialog_type,
                              bool has_non_devtools_handlers,
                              DialogClosedCallback callback);
  void DidRunBeforeUnloadConfirm(const GURL& url,
                                 const base::UnguessableToken& frame_id,
                                 bool has_non_devtools_handlers,
                                 DialogClosedCallback callback);
  void CancelPendingDialog();
  void OnPageHandlerDisabled();
  void OnPageHandlerDisconnected();

  Response HandleJavaScriptDialog(bool accept,
                                  std::optional<std::string> prompt_text);

 private:
  explicit DevToolsJavaScriptDialogManager(WebContents* web_contents);
  friend class WebContentsUserData<DevToolsJavaScriptDialogManager>;

  // WebContentsObserver:
  void DidStartNavigation(NavigationHandle* navigation_handle) override;

  void OnPageHandlerDisconnectedTask(uint64_t dialog_id);
  void CancelOrResetPendingDialog();
  void ResetPendingDialog();

  DialogClosedCallback pending_dialog_;
  uint64_t pending_dialog_id_ = 0;
  bool pending_dialog_is_before_unload_ = false;
  bool pending_dialog_has_non_devtools_handler_ = false;
  base::WeakPtrFactory<DevToolsJavaScriptDialogManager> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace protocol
}  // namespace content

#endif  // CONTENT_BROWSER_DEVTOOLS_PROTOCOL_DEVTOOLS_JAVASCRIPT_DIALOG_MANAGER_H_
