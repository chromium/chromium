// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READER_MODE_MODEL_READER_MODE_WEB_STATE_DELEGATE_H_
#define IOS_CHROME_BROWSER_READER_MODE_MODEL_READER_MODE_WEB_STATE_DELEGATE_H_

#import "base/memory/raw_ref.h"
#import "ios/web/public/web_state_delegate.h"

// Proxy class that forwards calls to original web state `WebStateDelegate`
// if the method is supported.
class ReaderModeWebStateDelegate : public web::WebStateDelegate {
 public:
  explicit ReaderModeWebStateDelegate(web::WebState* original_web_state);
  ~ReaderModeWebStateDelegate() override;

  // WebStateDelegate overrides:
  web::WebState* CreateNewWebState(web::WebState* source,
                                   const GURL& url,
                                   const GURL& opener_url,
                                   bool initiated_by_user) override;
  void CloseWebState(web::WebState* source) override;
  web::WebState* OpenURLFromWebState(
      web::WebState*,
      const web::WebState::OpenURLParams&) override;
  web::JavaScriptDialogPresenter* GetJavaScriptDialogPresenter(
      web::WebState*) override;
  void ShowRepostFormWarningDialog(
      web::WebState* source,
      web::FormWarningType warning_type,
      base::OnceCallback<void(bool)> callback) override;
  void OnAuthRequired(web::WebState* source,
                      NSURLProtectionSpace* protection_space,
                      NSURLCredential* proposed_credential,
                      HTTPAuthCallback callback) override;
  void OnAuthRequired(web::WebState* source,
                      NSURLProtectionSpace* protection_space,
                      ClientCertAuthCallback callback) override;
  void HandlePermissionsDecisionRequest(
      web::WebState* source,
      NSArray<NSNumber*>* permissions,
      const url::Origin& origin,
      web::WebStatePermissionDecisionHandler handler) override;
  void ContextMenuConfiguration(
      web::WebState* source,
      const web::ContextMenuParams& params,
      void (^completion_handler)(UIContextMenuConfiguration*)) override;
  void ContextMenuWillCommitWithAnimator(
      web::WebState* source,
      id<UIContextMenuInteractionCommitAnimating> animator) override;
  void ShouldAllowCopy(web::WebState* source,
                       base::OnceCallback<void(bool)> callback) override;
  void ShouldAllowPaste(web::WebState* source,
                        base::OnceCallback<void(bool)> callback) override;
  void ShouldAllowCut(web::WebState* source,
                      base::OnceCallback<void(bool)> callback) override;
  void DidFinishClipboardRead(web::WebState* source) override;

 private:
  // Returns the current WebStateDelegate of `original_web_state_`, or a default
  // WebStateDelegate implementation if `original_web_state_` currently has no
  // delegate (e.g. while detached during a cross-Browser move).
  web::WebStateDelegate& GetDelegateOrDefault() const;

  // Outlives this delegate via the ownership chain: `original_web_state_` ->
  // `ReaderModeTabHelper` -> `reader_mode_web_state_` ->
  // `ReaderModeContentTabHelper` -> `ReaderModeWebStateDelegate`, where
  // `~ReaderModeTabHelper()` (run by `original_web_state_`'s
  // `ClearAllUserData()`) destroys `reader_mode_web_state_` before
  // `original_web_state_` finishes destruction.
  const raw_ref<web::WebState> original_web_state_;
};

#endif  // IOS_CHROME_BROWSER_READER_MODE_MODEL_READER_MODE_WEB_STATE_DELEGATE_H_
