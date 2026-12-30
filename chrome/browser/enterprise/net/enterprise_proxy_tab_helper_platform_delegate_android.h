// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_NET_ENTERPRISE_PROXY_TAB_HELPER_PLATFORM_DELEGATE_ANDROID_H_
#define CHROME_BROWSER_ENTERPRISE_NET_ENTERPRISE_PROXY_TAB_HELPER_PLATFORM_DELEGATE_ANDROID_H_

#include <memory>
#include <optional>

#include "base/functional/callback_forward.h"
#include "chrome/browser/enterprise/net/enterprise_proxy_tab_helper_delegate.h"

struct CoreAccountId;
class TabAndroid;

namespace enterprise_net {

// Android implementation of
// `EnterpriseProxyTabHelperDelegate::PlatformDelegate` using the
// enterprise-owned native bottom-sheet sign-in and OS credential update JNI
// bridge (`EnterpriseProxySigninBridge`).
class EnterpriseProxyTabHelperPlatformDelegateAndroid
    : public EnterpriseProxyTabHelperDelegate::PlatformDelegate {
 public:
  // Thin abstraction over `EnterpriseProxySigninBridge` JNI calls for testing.
  class Bridge {
   public:
    virtual ~Bridge() = default;

    // Starts the native bottom-sheet sign-in flow and invokes `callback` once
    // with the outcome (`true` on sign-in completion, `false` on early exit,
    // user dismissal, or coordinator destruction). `selected_account_id`
    // optionally preselects a specific account (e.g. a managed/enterprise
    // account); `std::nullopt` lets the bottom sheet choose its default (or
    // show the 0-account flow when no accounts exist). `tab` may be null, in
    // which case `callback` is invoked with `false`.
    virtual void StartSignInFlow(
        TabAndroid* tab,
        std::optional<CoreAccountId> selected_account_id,
        base::OnceCallback<void(bool)> callback) = 0;

    // Launches the OS credential-update flow and invokes `callback` once with
    // the outcome (`false` on early exit or user cancellation). `tab` may be
    // null, in which case `callback` is invoked with `false`.
    virtual void StartUpdateCredentialsFlow(
        TabAndroid* tab,
        const CoreAccountId& account_id,
        base::OnceCallback<void(bool)> callback) = 0;
  };

  EnterpriseProxyTabHelperPlatformDelegateAndroid();
  // `bridge` must be non-null.
  explicit EnterpriseProxyTabHelperPlatformDelegateAndroid(
      std::unique_ptr<Bridge> bridge);
  EnterpriseProxyTabHelperPlatformDelegateAndroid(
      const EnterpriseProxyTabHelperPlatformDelegateAndroid&) = delete;
  EnterpriseProxyTabHelperPlatformDelegateAndroid& operator=(
      const EnterpriseProxyTabHelperPlatformDelegateAndroid&) = delete;
  ~EnterpriseProxyTabHelperPlatformDelegateAndroid() override;

  // EnterpriseProxyTabHelperDelegate::PlatformDelegate:
  void StartSignInFlow(Profile* profile,
                       content::WebContents* web_contents,
                       base::OnceCallback<void(bool)> callback) override;
  void StartReauthFlow(Profile* profile,
                       content::WebContents* web_contents,
                       const CoreAccountId& account_id,
                       base::OnceCallback<void(bool)> callback) override;

 private:
  std::unique_ptr<Bridge> bridge_;
};

}  // namespace enterprise_net

#endif  // CHROME_BROWSER_ENTERPRISE_NET_ENTERPRISE_PROXY_TAB_HELPER_PLATFORM_DELEGATE_ANDROID_H_
