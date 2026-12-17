// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/permissions/chrome_permission_prompt_state.h"

#include <string>
#include <utility>

#include "base/unguessable_token.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/size.h"

namespace agents {

WEB_CONTENTS_USER_DATA_KEY_IMPL(ChromePermissionPromptState);

void ChromePermissionPromptState::Observer::OnPromptStateChanged() {}

void ChromePermissionPromptState::Observer::OnPreferredOverlaySizeChanged(
    const base::UnguessableToken& content_id,
    const gfx::Size& size) {}

void ChromePermissionPromptState::Observer::OnDecision(
    const base::UnguessableToken& content_id,
    bool allowed) {}

ChromePermissionPromptState::ChromePermissionPromptState(
    content::WebContents* web_contents,
    base::UnguessableToken content_id)
    : content::WebContentsUserData<ChromePermissionPromptState>(*web_contents),
      content_id_(std::move(content_id)) {}

ChromePermissionPromptState::~ChromePermissionPromptState() = default;

void ChromePermissionPromptState::UpdateRequest(
    extensions::ExtensionId requester_extension_id,
    std::string requester_label,
    mojom::ChromePermissionRequestPtr request) {
  ++request_id_;
  requester_extension_id_ = std::move(requester_extension_id);
  requester_label_ = std::move(requester_label);
  current_request_ = std::move(request);
  last_decision_ = Decision::kNone;
  NotifyPromptStateChanged();
}

void ChromePermissionPromptState::RecordDecision(bool allowed) {
  if (!current_request_ || last_decision_ != Decision::kNone) {
    return;
  }
  last_decision_ = allowed ? Decision::kAllowed : Decision::kDenied;
  for (Observer& observer : observers_) {
    observer.OnDecision(content_id_, allowed);
  }
  NotifyPromptStateChanged();
}

void ChromePermissionPromptState::SetPreferredOverlaySize(
    const gfx::Size& size) {
  if (size.IsEmpty() || size == preferred_overlay_size_) {
    return;
  }
  preferred_overlay_size_ = size;
  for (Observer& observer : observers_) {
    observer.OnPreferredOverlaySizeChanged(content_id_,
                                           preferred_overlay_size_);
  }
}

void ChromePermissionPromptState::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ChromePermissionPromptState::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void ChromePermissionPromptState::NotifyPromptStateChanged() {
  for (Observer& observer : observers_) {
    observer.OnPromptStateChanged();
  }
}

}  // namespace agents
