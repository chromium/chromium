// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/net/enterprise_proxy_tab_helper_platform_delegate_android.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/check.h"
#include "base/functional/callback.h"
#include "base/task/bind_post_task.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/account_managed_status_finder.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "content/public/browser/web_contents.h"
#include "google_apis/gaia/core_account_id.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/EnterpriseProxySigninBridge_jni.h"

namespace enterprise_net {

namespace {

class JniBridge
    : public EnterpriseProxyTabHelperPlatformDelegateAndroid::Bridge {
 public:
  // EnterpriseProxyTabHelperPlatformDelegateAndroid::Bridge:
  void StartSignInFlow(TabAndroid* tab,
                       std::optional<CoreAccountId> selected_account_id,
                       base::OnceCallback<void(bool)> callback) override {
    callback = base::BindPostTaskToCurrentDefault(std::move(callback));
    if (!tab) {
      std::move(callback).Run(false);
      return;
    }
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_EnterpriseProxySigninBridge_startSigninFlow(
        env, tab->GetJavaObject(), selected_account_id, std::move(callback));
  }

  void StartUpdateCredentialsFlow(
      TabAndroid* tab,
      const CoreAccountId& account_id,
      base::OnceCallback<void(bool)> callback) override {
    callback = base::BindPostTaskToCurrentDefault(std::move(callback));
    if (!tab) {
      std::move(callback).Run(false);
      return;
    }
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_EnterpriseProxySigninBridge_startUpdateCredentialsFlow(
        env, tab->GetJavaObject(), account_id, std::move(callback));
  }
};

// Pre-selects the most likely enterprise account on the device:
// 1. Extended `AccountInfo` known to be managed (`IsManaged() == kTrue`).
// 2. Email domain that may be enterprise (`MayBeEnterpriseUserBasedOnEmail`)
//    and is not known to be unmanaged (`IsManaged() != kFalse`).
// 3. `std::nullopt` when no enterprise candidate exists, letting the bottom
//    sheet choose its own default account (or show the 0-account flow).
std::optional<CoreAccountId> SelectDefaultAccountId(
    const signin::IdentityManager& identity_manager,
    const std::vector<CoreAccountInfo>& accounts) {
  for (const CoreAccountInfo& account : accounts) {
    AccountInfo extended_info =
        identity_manager.FindExtendedAccountInfo(account);
    if (extended_info.IsManaged() == signin::Tribool::kTrue) {
      return account.account_id;
    }
  }
  for (const CoreAccountInfo& account : accounts) {
    if (!signin::AccountManagedStatusFinder::MayBeEnterpriseUserBasedOnEmail(
            account.email)) {
      continue;
    }
    AccountInfo extended_info =
        identity_manager.FindExtendedAccountInfo(account);
    if (extended_info.IsManaged() != signin::Tribool::kFalse) {
      return account.account_id;
    }
  }
  return std::nullopt;
}

}  // namespace

// static
std::unique_ptr<EnterpriseProxyTabHelperDelegate::PlatformDelegate>
EnterpriseProxyTabHelperDelegate::PlatformDelegate::Create() {
  return std::make_unique<EnterpriseProxyTabHelperPlatformDelegateAndroid>();
}

EnterpriseProxyTabHelperPlatformDelegateAndroid::
    EnterpriseProxyTabHelperPlatformDelegateAndroid()
    : EnterpriseProxyTabHelperPlatformDelegateAndroid(
          std::make_unique<JniBridge>()) {}

EnterpriseProxyTabHelperPlatformDelegateAndroid::
    EnterpriseProxyTabHelperPlatformDelegateAndroid(
        std::unique_ptr<Bridge> bridge)
    : bridge_(std::move(bridge)) {
  CHECK(bridge_);
}

EnterpriseProxyTabHelperPlatformDelegateAndroid::
    ~EnterpriseProxyTabHelperPlatformDelegateAndroid() = default;

void EnterpriseProxyTabHelperPlatformDelegateAndroid::StartSignInFlow(
    Profile* profile,
    content::WebContents* web_contents,
    base::OnceCallback<void(bool)> callback) {
  signin::IdentityManager* identity_manager =
      profile ? IdentityManagerFactory::GetForProfile(profile) : nullptr;
  TabAndroid* tab =
      web_contents ? TabAndroid::FromWebContents(web_contents) : nullptr;
  if (!identity_manager || !tab) {
    std::move(callback).Run(false);
    return;
  }

  std::optional<CoreAccountId> selected_account_id = SelectDefaultAccountId(
      *identity_manager, identity_manager->GetAccountsWithRefreshTokens());
  bridge_->StartSignInFlow(tab, std::move(selected_account_id),
                           std::move(callback));
}

void EnterpriseProxyTabHelperPlatformDelegateAndroid::StartReauthFlow(
    Profile* profile,
    content::WebContents* web_contents,
    const CoreAccountId& account_id,
    base::OnceCallback<void(bool)> callback) {
  TabAndroid* tab = (profile && web_contents)
                        ? TabAndroid::FromWebContents(web_contents)
                        : nullptr;
  if (!tab) {
    std::move(callback).Run(false);
    return;
  }

  bridge_->StartUpdateCredentialsFlow(tab, account_id, std::move(callback));
}

}  // namespace enterprise_net
