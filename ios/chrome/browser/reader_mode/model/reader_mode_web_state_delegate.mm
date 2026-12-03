// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/model/reader_mode_web_state_delegate.h"

#import "base/check_deref.h"
#import "base/check_op.h"
#import "base/no_destructor.h"

namespace {

// Concrete subclass of `web::WebStateDelegate` (whose destructor is protected)
// used as a fallback when the host WebState has no delegate.
class DefaultWebStateDelegate final : public web::WebStateDelegate {
 public:
  DefaultWebStateDelegate() = default;
  ~DefaultWebStateDelegate() override = default;
};

}  // namespace

ReaderModeWebStateDelegate::ReaderModeWebStateDelegate(
    web::WebState* original_web_state)
    : original_web_state_(CHECK_DEREF(original_web_state)) {}

ReaderModeWebStateDelegate::~ReaderModeWebStateDelegate() = default;

web::WebState* ReaderModeWebStateDelegate::CreateNewWebState(
    web::WebState* source,
    const GURL& url,
    const GURL& opener_url,
    bool initiated_by_user) {
  // Override the source forwarded to `CreateNewWebState` so the host WebState
  // will be considered as the source for the new WebState created as a result
  // of the navigation action.
  return GetDelegateOrDefault().CreateNewWebState(
      &original_web_state_.get(), url, opener_url, initiated_by_user);
}

void ReaderModeWebStateDelegate::CloseWebState(web::WebState* source) {
  NOTREACHED();
}

web::WebState* ReaderModeWebStateDelegate::OpenURLFromWebState(
    web::WebState* web_state,
    const web::WebState::OpenURLParams& params) {
  NOTREACHED();
}

web::JavaScriptDialogPresenter*
ReaderModeWebStateDelegate::GetJavaScriptDialogPresenter(
    web::WebState* web_state) {
  return nullptr;
}

void ReaderModeWebStateDelegate::ShowRepostFormWarningDialog(
    web::WebState* source,
    web::FormWarningType warning_type,
    base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(false);
}

void ReaderModeWebStateDelegate::OnAuthRequired(
    web::WebState* source,
    NSURLProtectionSpace* protection_space,
    NSURLCredential* credential,
    HTTPAuthCallback callback) {
  std::move(callback).Run(nullptr, nullptr);
}

void ReaderModeWebStateDelegate::OnAuthRequired(
    web::WebState* source,
    NSURLProtectionSpace* protection_space,
    ClientCertAuthCallback callback) {
  std::move(callback).Run(nullptr);
}

void ReaderModeWebStateDelegate::HandlePermissionsDecisionRequest(
    web::WebState* source,
    NSArray<NSNumber*>* permissions,
    const url::Origin& origin,
    web::WebStatePermissionDecisionHandler handler) {
  handler(web::PermissionDecisionDeny);
}

void ReaderModeWebStateDelegate::ContextMenuConfiguration(
    web::WebState* source,
    const web::ContextMenuParams& params,
    void (^completion_handler)(UIContextMenuConfiguration*)) {
  GetDelegateOrDefault().ContextMenuConfiguration(source, params,
                                                  completion_handler);
}

void ReaderModeWebStateDelegate::ContextMenuWillCommitWithAnimator(
    web::WebState* source,
    id<UIContextMenuInteractionCommitAnimating> animator) {
  GetDelegateOrDefault().ContextMenuWillCommitWithAnimator(source, animator);
}

void ReaderModeWebStateDelegate::ShouldAllowCopy(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  GetDelegateOrDefault().ShouldAllowCopy(source, std::move(callback));
}

void ReaderModeWebStateDelegate::ShouldAllowPaste(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  GetDelegateOrDefault().ShouldAllowPaste(source, std::move(callback));
}

void ReaderModeWebStateDelegate::ShouldAllowCut(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  GetDelegateOrDefault().ShouldAllowCut(source, std::move(callback));
}

void ReaderModeWebStateDelegate::DidFinishClipboardRead(web::WebState* source) {
  GetDelegateOrDefault().DidFinishClipboardRead(source);
}

web::WebStateDelegate& ReaderModeWebStateDelegate::GetDelegateOrDefault()
    const {
  if (web::WebStateDelegate* delegate = original_web_state_->GetDelegate()) {
    CHECK_NE(delegate, this);
    return *delegate;
  }
  static base::NoDestructor<DefaultWebStateDelegate> default_delegate;
  return *default_delegate;
}
