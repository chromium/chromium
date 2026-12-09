// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm/local_user_verification.h"

#import <Foundation/Foundation.h>
#import <LocalAuthentication/LocalAuthentication.h>

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "crypto/apple/keychain_v2.h"
#include "device/fido/strings/grit/fido_strings.h"
#include "ui/base/l10n/l10n_util.h"

namespace webauthn::internal {

namespace {

class MacLocalUserVerificationRequest : public LocalUserVerificationRequest {
 public:
  MacLocalUserVerificationRequest(const std::string& rp_id,
                                  base::OnceCallback<void(bool)> callback)
      : context_([[LAContext alloc] init]), callback_(std::move(callback)) {
    std::u16string reason = l10n_util::GetStringFUTF16(
        IDS_WEBAUTHN_TOUCH_ID_PROMPT_REASON, base::UTF8ToUTF16(rp_id));
    __block base::OnceCallback<void(bool)> reply_callback =
        base::BindPostTaskToCurrentDefault(
            base::BindOnce(&MacLocalUserVerificationRequest::OnComplete,
                           weak_ptr_factory_.GetWeakPtr()));
    [context_
         evaluatePolicy:LAPolicyDeviceOwnerAuthentication
        localizedReason:base::SysUTF16ToNSString(reason)
                  reply:^(BOOL success, NSError* error) {
                    std::move(reply_callback).Run(static_cast<bool>(success));
                  }];
  }

  ~MacLocalUserVerificationRequest() override {
    // Invalidating the LAContext dismisses any pending Touch ID / password
    // sheet. Simply releasing `context_` does not dismiss an active prompt.
    [context_ invalidate];
  }

 private:
  void OnComplete(bool success) {
    // Release `context_` before invoking `callback_` (which may destroy
    // `this`) so the destructor does not needlessly invalidate a completed
    // context.
    context_ = nil;
    std::move(callback_).Run(success);
  }

  LAContext* __strong context_;
  base::OnceCallback<void(bool)> callback_;
  base::WeakPtrFactory<MacLocalUserVerificationRequest> weak_ptr_factory_{this};
};

}  // namespace

bool IsLocalUserVerificationSupportedMac() {
  return crypto::apple::KeychainV2::GetInstance().LAContextCanEvaluatePolicy(
      LAPolicyDeviceOwnerAuthentication, /*error=*/nil);
}

std::unique_ptr<LocalUserVerificationRequest> PerformLocalUserVerificationMac(
    const std::string& rp_id,
    base::OnceCallback<void(bool)> callback) {
  return std::make_unique<MacLocalUserVerificationRequest>(rp_id,
                                                           std::move(callback));
}

}  // namespace webauthn::internal
