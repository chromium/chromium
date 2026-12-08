// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/android/permissions_reprompt_controller_android.h"

#include "base/check.h"
#include "components/permissions/android/android_permission_util.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/permissions/permissions_client.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/window_android.h"

namespace permissions {

void PermissionsRepromptControllerAndroid::RepromptPermissionRequest(
    const std::vector<ContentSettingsType>& content_settings_types,
    ContentSettingsType permission_context_content_setting_type,
    RepromptPermissionRequestCallback callback) {
  DCHECK_EQ(permissions::ShouldRepromptUserForPermissions(
                &GetWebContents(), content_settings_types),
            permissions::PermissionRepromptState::kShow)
      << "Caller should check ShouldRepromptUserForPermissions before "
         "reprompting";

  const auto filtered_content_settings_types =
      GetContentSettingsWithMissingRequiredAndroidPermissions(
          content_settings_types, &GetWebContents());
  RepromptPermissionRequestInternal(
      content_settings_types, filtered_content_settings_types,
      permission_context_content_setting_type, std::move(callback));
}

void PermissionsRepromptControllerAndroid::OnRepromptPermissionRequestDone(
    const RequestKey& request_key,
    bool success) {
  auto it = pending_callbacks_.find(request_key);
  CHECK(it != pending_callbacks_.end());

  PendingRequest pending_request = std::move(it->second);
  pending_callbacks_.erase(it);
  pending_request.prompt_showing_scope.RunAndReset();
  for (auto& callback : pending_request.callbacks) {
    std::move(callback).Run(success);
  }
}

void PermissionsRepromptControllerAndroid::RepromptPermissionRequestInternal(
    const std::vector<ContentSettingsType>& content_settings_types,
    const std::vector<ContentSettingsType>& filtered_content_settings_types,
    ContentSettingsType permission_context_content_setting_type,
    RepromptPermissionRequestCallback callback) {
  RequestKey key(filtered_content_settings_types);
  auto coalesce_if_pending = [&]() -> bool {
    auto it = pending_callbacks_.find(key);
    if (it == pending_callbacks_.end()) {
      return false;
    }
    auto& context_set = it->second.context_set;
    // For LOCAL_NETWORK_ACCESS, `callback` MUST be called so no Mojo IPC
    // response callbacks are dropped. For other permission types, simply bail
    // out if we are requesting duplicated requests from the same
    // PermissionContext.
    bool callback_must_be_called = std::ranges::contains(
        content_settings_types, ContentSettingsType::LOCAL_NETWORK_ACCESS);
    if (!callback_must_be_called &&
        context_set.find(permission_context_content_setting_type) !=
            context_set.end()) {
      return true;
    }

    context_set.insert(permission_context_content_setting_type);
    it->second.callbacks.push_back(std::move(callback));
    return true;
  };

  if (coalesce_if_pending()) {
    return;
  }

  base::ScopedClosureRunner prompt_showing_scope;
  if (auto* observer =
          PermissionPromptObserver::FromWebContents(&GetWebContents())) {
    base::WeakPtr<PermissionsRepromptControllerAndroid> weak_this =
        weak_factory_.GetWeakPtr();
    prompt_showing_scope = observer->CreatePromptShowingScope();
    if (!weak_this) {
      // Release the scope before invoking `callback` so
      // `PermissionPromptObserver::is_showing()` is already false if the
      // controller was removed while `WebContents` survived.
      prompt_showing_scope.RunAndReset();
      std::move(callback).Run(/*permission_granted=*/false);
      return;
    }
    // Re-check in case an observer re-entrantly started the same reprompt;
    // that entry already owns its own scope, so release ours and coalesce.
    if (pending_callbacks_.contains(key)) {
      prompt_showing_scope.RunAndReset();
      coalesce_if_pending();
      return;
    }
  }
  PermissionsContextSet new_context_set{
      permission_context_content_setting_type};
  RequestCallbacksList new_callbacks;
  new_callbacks.push_back(std::move(callback));
  pending_callbacks_.emplace(
      key, PendingRequest(std::move(new_context_set), std::move(new_callbacks),
                          std::move(prompt_showing_scope)));
  PermissionsClient::Get()->RepromptForAndroidPermissions(
      &GetWebContents(), content_settings_types,
      filtered_content_settings_types, key.required_permissions,
      key.optional_permissions,
      base::BindOnce(&PermissionsRepromptControllerAndroid::
                         OnRepromptPermissionRequestDone,
                     weak_factory_.GetWeakPtr(), key));
}

PermissionsRepromptControllerAndroid::PermissionsRepromptControllerAndroid(
    content::WebContents* web_contents)
    : content::WebContentsUserData<PermissionsRepromptControllerAndroid>(
          *web_contents) {}

PermissionsRepromptControllerAndroid::~PermissionsRepromptControllerAndroid() {
  auto pending_callbacks = std::move(pending_callbacks_);
  pending_callbacks_.clear();
  for (auto& [key, pending_request] : pending_callbacks) {
    pending_request.prompt_showing_scope.RunAndReset();
  }
  for (auto& [key, pending_request] : pending_callbacks) {
    for (auto& callback : pending_request.callbacks) {
      // If we don't know the state of the OS permission due to destroyed
      // web_content, assume we don't have the permission.
      std::move(callback).Run(/* permission_granted */ false);
    }
  }
}

PermissionsRepromptControllerAndroid::PendingRequest::PendingRequest(
    PermissionsContextSet context_set,
    RequestCallbacksList callbacks,
    base::ScopedClosureRunner prompt_showing_scope)
    : context_set(std::move(context_set)),
      callbacks(std::move(callbacks)),
      prompt_showing_scope(std::move(prompt_showing_scope)) {}

PermissionsRepromptControllerAndroid::PendingRequest::PendingRequest(
    PendingRequest&&) noexcept = default;
PermissionsRepromptControllerAndroid::PendingRequest&
PermissionsRepromptControllerAndroid::PendingRequest::operator=(
    PendingRequest&&) noexcept = default;
PermissionsRepromptControllerAndroid::PendingRequest::~PendingRequest() =
    default;

PermissionsRepromptControllerAndroid::RequestKey::RequestKey(
    const std::vector<ContentSettingsType>& content_setting_types) {
  AppendRequiredAndOptionalAndroidPermissionsForContentSettings(
      content_setting_types, required_permissions, optional_permissions);
}

PermissionsRepromptControllerAndroid::RequestKey::RequestKey(
    const RequestKey& RequestKey) = default;
PermissionsRepromptControllerAndroid::RequestKey::RequestKey(
    RequestKey&& RequestKey) = default;

PermissionsRepromptControllerAndroid::RequestKey::~RequestKey() = default;

bool PermissionsRepromptControllerAndroid::RequestKey::operator<(
    const RequestKey& rhs) const {
  return std::tie(required_permissions, optional_permissions) <
         std::tie(rhs.required_permissions, rhs.optional_permissions);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(PermissionsRepromptControllerAndroid);

}  // namespace permissions
