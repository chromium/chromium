// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_CONTEXT_MENU_UI_BUNDLED_LINK_PREVIEW_LINK_PREVIEW_WEB_STATE_DELEGATE_H_
#define IOS_CHROME_BROWSER_CONTEXT_MENU_UI_BUNDLED_LINK_PREVIEW_LINK_PREVIEW_WEB_STATE_DELEGATE_H_

#import "base/functional/callback_forward.h"
#import "ios/web/public/web_state_delegate.h"

class GURL;

namespace url {
class Origin;
}  // namespace url

// WebStateDelegate for the link preview `WebState`. Denies the requests that
// the default implementation of `web::WebStateDelegate` allows or answers by
// showing a prompt (permissions, form reposts, clipboard actions and proxy
// authentication), as the `WebState` cannot show any UI while it is being
// previewed.
class LinkPreviewWebStateDelegate : public web::WebStateDelegate {
 public:
  LinkPreviewWebStateDelegate();
  ~LinkPreviewWebStateDelegate() override;

  LinkPreviewWebStateDelegate(const LinkPreviewWebStateDelegate&) = delete;
  LinkPreviewWebStateDelegate& operator=(const LinkPreviewWebStateDelegate&) =
      delete;

  // WebStateDelegate:
  void ShowRepostFormWarningDialog(
      web::WebState* source,
      web::FormWarningType warning_type,
      base::OnceCallback<void(bool)> callback) override;
  void ShouldAllowCopy(web::WebState* source,
                       base::OnceCallback<void(bool)> callback) override;
  void ShouldAllowPaste(web::WebState* source,
                        base::OnceCallback<void(bool)> callback) override;
  void ShouldAllowCut(web::WebState* source,
                      base::OnceCallback<void(bool)> callback) override;
  void HandlePermissionsDecisionRequest(
      web::WebState* source,
      NSArray<NSNumber*>* permissions,
      const url::Origin& origin,
      web::WebStatePermissionDecisionHandler handler) override;
  void RequestGeolocationPermission(
      web::WebState* source,
      const GURL& origin,
      web::WebStatePermissionDecisionHandler handler) override;
  void OnProxyAuthChallenge(web::WebState* source,
                            NSURLProtectionSpace* protection_space,
                            NSURLCredential* proposed_credential,
                            NSURLResponse* failure_response,
                            ProxyAuthCallback callback) override
      API_AVAILABLE(ios(18.1));
};

#endif  // IOS_CHROME_BROWSER_CONTEXT_MENU_UI_BUNDLED_LINK_PREVIEW_LINK_PREVIEW_WEB_STATE_DELEGATE_H_
