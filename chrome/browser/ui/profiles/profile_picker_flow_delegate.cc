// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/profiles/profile_picker_flow_delegate.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/not_fatal_until.h"
#include "base/notreached.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "third_party/skia/include/core/SkColor.h"

namespace {

class ProfilePickerFlowDelegateHolder
    : public content::WebContentsUserData<ProfilePickerFlowDelegateHolder> {
 public:
  ~ProfilePickerFlowDelegateHolder() override = default;

  ProfilePickerFlowDelegate& delegate() { return *delegate_; }

 private:
  friend class content::WebContentsUserData<ProfilePickerFlowDelegateHolder>;

  ProfilePickerFlowDelegateHolder(content::WebContents* web_contents,
                                  ProfilePickerFlowDelegate& delegate)
      : content::WebContentsUserData<ProfilePickerFlowDelegateHolder>(
            *web_contents),
        delegate_(delegate) {}

  const raw_ref<ProfilePickerFlowDelegate> delegate_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(ProfilePickerFlowDelegateHolder);

ProfilePickerFlowDelegate* GetDelegateFromWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  auto* holder = ProfilePickerFlowDelegateHolder::FromWebContents(web_contents);
  return holder ? &holder->delegate() : nullptr;
}

}  // namespace

ProfilePickerFlowDelegate::ScopedBinding::ScopedBinding(
    content::WebContents* web_contents,
    ProfilePickerFlowDelegate* delegate)
    : web_contents_(CHECK_DEREF(web_contents).GetWeakPtr()) {
  CHECK(delegate);
  CHECK(!ProfilePickerFlowDelegateHolder::FromWebContents(web_contents));
  ProfilePickerFlowDelegateHolder::CreateForWebContents(web_contents,
                                                        *delegate);
}

ProfilePickerFlowDelegate::ScopedBinding::~ScopedBinding() {
  if (web_contents_) {
    web_contents_->RemoveUserData(
        ProfilePickerFlowDelegateHolder::UserDataKey());
  }
}

ProfilePickerFlowDelegate::~ProfilePickerFlowDelegate() = default;

// static
ProfilePickerFlowDelegate* ProfilePickerFlowDelegate::FromWebContents(
    base::PassKey<ProfilePickerHandler>,
    content::WebContents* web_contents) {
  return GetDelegateFromWebContents(web_contents);
}

// static
ProfilePickerFlowDelegate* ProfilePickerFlowDelegate::FromWebContentsForTesting(
    content::WebContents* web_contents) {
  return GetDelegateFromWebContents(web_contents);
}

void ProfilePickerFlowDelegate::SwitchToSignIn(
    ProfilePicker::ProfileInfo profile_info,
    base::OnceCallback<void(bool)> switch_finished_callback) {
  // TODO(crbug.com/40237338): Remove the fallback once `NOTREACHED` becomes
  // unconditionally fatal in M165.
  NOTREACHED(base::NotFatalUntil::M165);
  if (switch_finished_callback) {
    std::move(switch_finished_callback).Run(false);
  }
}

void ProfilePickerFlowDelegate::SwitchToReauth(
    Profile* profile,
    base::OnceCallback<void(bool)> switch_finished_callback,
    base::OnceCallback<void(const ForceSigninUIError&)> on_error_callback) {
  // TODO(crbug.com/40237338): Remove the fallback once `NOTREACHED` becomes
  // unconditionally fatal in M165.
  NOTREACHED(base::NotFatalUntil::M165);
  if (switch_finished_callback) {
    std::move(switch_finished_callback).Run(false);
  }
}

void ProfilePickerFlowDelegate::SwitchToSignedOutPostIdentityFlow(
    std::optional<SkColor> profile_color) {
  // TODO(crbug.com/40237338): Remove the milestone once `NOTREACHED` becomes
  // unconditionally fatal in M165.
  NOTREACHED(base::NotFatalUntil::M165);
}

void ProfilePickerFlowDelegate::CancelSignInFlow() {
  // TODO(crbug.com/40237338): Remove the milestone once `NOTREACHED` becomes
  // unconditionally fatal in M165.
  NOTREACHED(base::NotFatalUntil::M165);
}

void ProfilePickerFlowDelegate::ConfirmProfileSwitchToLockedProfile(
    const base::FilePath& profile_path) {
  // TODO(crbug.com/40237338): Remove the milestone once `NOTREACHED` becomes
  // unconditionally fatal in M165.
  NOTREACHED(base::NotFatalUntil::M165);
}
