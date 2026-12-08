// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/android/permission_prompt/permission_dialog.h"

#include "base/android/jni_string.h"
#include "components/permissions/android/permission_prompt/permission_dialog_delegate.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/strings/grit/components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/strings/grit/ui_strings.h"

namespace permissions {

using base::android::ConvertUTF16ToJavaString;

PermissionDialog::PermissionDialog(content::WebContents* web_contents,
                                   Delegate* delegate)
    : PermissionPromptAndroid(web_contents, delegate) {
  DCHECK(web_contents);
  CreatePermissionDialogDelegate();
}

PermissionDialog::~PermissionDialog() = default;

// static
std::unique_ptr<PermissionDialog> PermissionDialog::Create(
    content::WebContents* web_contents,
    Delegate* delegate) {
  auto prompt = std::make_unique<PermissionDialog>(web_contents, delegate);
  if (!prompt->permission_dialog_delegate() ||
      prompt->permission_dialog_delegate()->IsJavaDelegateDestroyed()) {
    return nullptr;
  }
  if (auto* observer =
          PermissionPromptObserver::FromWebContents(web_contents)) {
    prompt->prompt_showing_scope_ = observer->CreatePromptShowingScope();
  }
  return prompt;
}

PermissionPromptDisposition PermissionDialog::GetPromptDisposition() const {
  return PermissionPromptDisposition::MODAL_DIALOG;
}

bool PermissionDialog::IsUpgradeToPrecise() const {
  return GetGeolocationPromptType() == GeolocationPromptType::kUpgradeToPrecise;
}

std::u16string PermissionDialog::GetPositiveButtonText(bool is_one_time) const {
  if (IsUpgradeToPrecise()) {
    return l10n_util::GetStringUTF16(IDS_GEOLOCATION_UPGRADE_CHANGE_TO_PRECISE);
  }
  return is_one_time
             ? l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW_WHILE_VISITING)
             : l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW);
}
std::u16string PermissionDialog::GetNegativeButtonText(bool is_one_time) const {
  if (IsUpgradeToPrecise()) {
    return l10n_util::GetStringUTF16(IDS_GEOLOCATION_UPGRADE_KEEP_APPROXIMATE);
  }
  return is_one_time ? l10n_util::GetStringUTF16(IDS_PERMISSION_NEVER_ALLOW)
                     : l10n_util::GetStringUTF16(IDS_PERMISSION_DENY);
}
std::u16string PermissionDialog::GetPositiveEphemeralButtonText(
    bool is_one_time) const {
  if (IsUpgradeToPrecise()) {
    return l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW_THIS_TIME);
  }
  return is_one_time ? l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW_THIS_TIME)
                     : std::u16string();
}

}  // namespace permissions
