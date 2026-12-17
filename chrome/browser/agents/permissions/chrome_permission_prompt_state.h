// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_PERMISSIONS_CHROME_PERMISSION_PROMPT_STATE_H_
#define CHROME_BROWSER_AGENTS_PERMISSIONS_CHROME_PERMISSION_PROMPT_STATE_H_

#include <stdint.h>

#include <string>

#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/unguessable_token.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom-forward.h"
#include "content/public/browser/web_contents_user_data.h"
#include "extensions/common/extension_id.h"
#include "ui/gfx/geometry/size.h"

namespace content {
class WebContents;
}  // namespace content

namespace agents {

// Per-prompt display, sizing, and request state attached to each embedded
// chrome://agent-permission-prompt/ WebContents.
class ChromePermissionPromptState
    : public content::WebContentsUserData<ChromePermissionPromptState> {
 public:
  enum class Decision {
    kNone,
    kAllowed,
    kDenied,
  };

  class Observer : public base::CheckedObserver {
   public:
    virtual void OnPromptStateChanged();
    virtual void OnPreferredOverlaySizeChanged(
        const base::UnguessableToken& content_id,
        const gfx::Size& size);
    virtual void OnDecision(const base::UnguessableToken& content_id,
                            bool allowed);
  };

  ChromePermissionPromptState(const ChromePermissionPromptState&) = delete;
  ChromePermissionPromptState& operator=(const ChromePermissionPromptState&) =
      delete;
  ~ChromePermissionPromptState() override;

  const base::UnguessableToken& content_id() const { return content_id_; }
  uint64_t request_id() const { return request_id_; }

  void UpdateRequest(extensions::ExtensionId requester_extension_id,
                     std::string requester_label,
                     mojom::ChromePermissionRequestPtr request);

  // Records a single-shot decision for the active request and notifies
  // observers. Ignored if there is no active request or a decision has already
  // been recorded for the current request.
  void RecordDecision(bool allowed);

  const mojom::ChromePermissionRequest* current_request() const {
    return current_request_.get();
  }
  const extensions::ExtensionId& requester_extension_id() const {
    return requester_extension_id_;
  }
  const std::string& requester_label() const { return requester_label_; }
  Decision last_decision() const { return last_decision_; }

  void SetPreferredOverlaySize(const gfx::Size& size);
  const gfx::Size& preferred_overlay_size() const {
    return preferred_overlay_size_;
  }

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

 private:
  friend WebContentsUserData;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  ChromePermissionPromptState(content::WebContents* web_contents,
                              base::UnguessableToken content_id);

  void NotifyPromptStateChanged();

  base::UnguessableToken content_id_;
  uint64_t request_id_ = 0;
  mojom::ChromePermissionRequestPtr current_request_;
  extensions::ExtensionId requester_extension_id_;
  std::string requester_label_;
  Decision last_decision_ = Decision::kNone;
  gfx::Size preferred_overlay_size_;
  base::ObserverList<Observer> observers_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_PERMISSIONS_CHROME_PERMISSION_PROMPT_STATE_H_
