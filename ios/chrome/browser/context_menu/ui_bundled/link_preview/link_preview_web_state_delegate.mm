// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/context_menu/ui_bundled/link_preview/link_preview_web_state_delegate.h"

#import "base/functional/callback.h"
#import "ios/web/public/permissions/permissions.h"

LinkPreviewWebStateDelegate::LinkPreviewWebStateDelegate() = default;

LinkPreviewWebStateDelegate::~LinkPreviewWebStateDelegate() = default;

#pragma mark - WebStateDelegate

void LinkPreviewWebStateDelegate::ShowRepostFormWarningDialog(
    web::WebState* source,
    web::FormWarningType warning_type,
    base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(false);
}

void LinkPreviewWebStateDelegate::ShouldAllowCopy(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(false);
}

void LinkPreviewWebStateDelegate::ShouldAllowPaste(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(false);
}

void LinkPreviewWebStateDelegate::ShouldAllowCut(
    web::WebState* source,
    base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(false);
}

void LinkPreviewWebStateDelegate::HandlePermissionsDecisionRequest(
    web::WebState* source,
    NSArray<NSNumber*>* permissions,
    const url::Origin& origin,
    web::WebStatePermissionDecisionHandler handler) {
  handler(web::PermissionDecisionDeny);
}

void LinkPreviewWebStateDelegate::RequestGeolocationPermission(
    web::WebState* source,
    const GURL& origin,
    web::WebStatePermissionDecisionHandler handler) {
  handler(web::PermissionDecisionDeny);
}

void LinkPreviewWebStateDelegate::OnProxyAuthChallenge(
    web::WebState* source,
    NSURLProtectionSpace* protection_space,
    NSURLCredential* proposed_credential,
    NSURLResponse* failure_response,
    ProxyAuthCallback callback) {
  // Cancel the challenge. Answering without an error rejects the protection
  // space, which lets iOS prompt for credentials.
  std::move(callback).Run(/*username=*/nil, /*password=*/nil,
                          [NSError errorWithDomain:NSURLErrorDomain
                                              code:NSURLErrorCancelled
                                          userInfo:nil]);
}
