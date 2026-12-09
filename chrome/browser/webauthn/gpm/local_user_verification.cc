// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm/local_user_verification.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include <objbase.h>

#include <UserConsentVerifierInterop.h>
#include <windows.foundation.h>
#include <windows.security.credentials.ui.h>
#include <wrl/client.h>

#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "base/win/core_winrt_util.h"
#include "base/win/post_async_results.h"
#include "base/win/scoped_hstring.h"
#include "base/win/windows_version.h"
#include "chrome/grit/generated_resources.h"
#include "content/public/browser/render_frame_host.h"
#include "device/fido/win/util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/win/hwnd_util.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/public/cpp/auth/active_session_auth_controller.h"
#include "ash/public/cpp/webauthn_dialog_controller.h"
#include "chromeos/ash/components/osauth/impl/request/webauthn_auth_request.h"
#include "content/public/browser/render_frame_host.h"
#include "ui/aura/window.h"
#endif

namespace webauthn {

namespace {

ScopedLocalUserVerificationOverride* g_override = nullptr;

// Keep a local UV callback alive only while the returned request handle is
// alive, always delivering results asynchronously and suppressing delivery
// after destruction.
class CallbackLocalUserVerificationRequest
    : public LocalUserVerificationRequest {
 public:
  explicit CallbackLocalUserVerificationRequest(
      base::OnceCallback<void(bool)> callback)
      : callback_(std::move(callback)) {}
  ~CallbackLocalUserVerificationRequest() override = default;

  base::OnceCallback<void(bool)> MakeCallback() {
    return base::BindOnce(&CallbackLocalUserVerificationRequest::PostResult,
                          weak_ptr_factory_.GetWeakPtr());
  }

  void PostResult(bool success) {
    if (result_posted_) {
      return;
    }
    result_posted_ = true;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&CallbackLocalUserVerificationRequest::Deliver,
                       weak_ptr_factory_.GetWeakPtr(), success));
  }

 private:
  void Deliver(bool success) {
    auto callback = std::move(callback_);
    std::move(callback).Run(success);
  }

  base::OnceCallback<void(bool)> callback_;
  bool result_posted_ = false;
  base::WeakPtrFactory<CallbackLocalUserVerificationRequest> weak_ptr_factory_{
      this};
};

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
std::unique_ptr<LocalUserVerificationRequest> MakeFailedRequest(
    base::OnceCallback<void(bool)> callback) {
  auto request = std::make_unique<CallbackLocalUserVerificationRequest>(
      std::move(callback));
  request->PostResult(false);
  return request;
}
#endif

#if BUILDFLAG(IS_WIN)
using ABI::Windows::Foundation::IAsyncInfo;
using ABI::Windows::Foundation::IAsyncOperation;
using ABI::Windows::Security::Credentials::UI::IUserConsentVerifierStatics;
using ABI::Windows::Security::Credentials::UI::UserConsentVerificationResult;
using ABI::Windows::Security::Credentials::UI::
    UserConsentVerificationResult_Verified;

class WinLocalUserVerificationRequest : public LocalUserVerificationRequest {
 public:
  WinLocalUserVerificationRequest(
      Microsoft::WRL::ComPtr<IAsyncOperation<UserConsentVerificationResult>>
          async_op,
      base::OnceCallback<void(bool)> callback)
      : async_op_(std::move(async_op)), callback_(std::move(callback)) {}

  ~WinLocalUserVerificationRequest() override { Cancel(); }

  base::OnceCallback<void(bool)> MakeCallback() {
    return base::BindOnce(&WinLocalUserVerificationRequest::OnComplete,
                          weak_ptr_factory_.GetWeakPtr());
  }

  base::OnceCallback<void(bool)> TakeCallback() { return std::move(callback_); }

 private:
  void OnComplete(bool success) {
    async_op_.Reset();
    auto callback = std::move(callback_);
    std::move(callback).Run(success);
  }

  void Cancel() {
    weak_ptr_factory_.InvalidateWeakPtrs();
    callback_.Reset();
    if (async_op_) {
      Microsoft::WRL::ComPtr<IAsyncInfo> async_info;
      if (SUCCEEDED(async_op_.As(&async_info))) {
        async_info->Cancel();
      }
    }
  }

  Microsoft::WRL::ComPtr<IAsyncOperation<UserConsentVerificationResult>>
      async_op_;
  base::OnceCallback<void(bool)> callback_;
  base::WeakPtrFactory<WinLocalUserVerificationRequest> weak_ptr_factory_{this};
};

std::unique_ptr<LocalUserVerificationRequest> PerformLocalUserVerificationWin(
    content::GlobalRenderFrameHostId render_frame_host_id,
    const std::string& rp_id,
    base::OnceCallback<void(bool)> callback) {
  auto* rfh = content::RenderFrameHost::FromID(render_frame_host_id);
  if (!rfh) {
    return MakeFailedRequest(std::move(callback));
  }
  std::u16string message = l10n_util::GetStringFUTF16(
      IDS_WEBAUTHN_TOUCH_ID_ASSERTION_DESC, base::UTF8ToUTF16(rp_id));
  auto hstring_message =
      base::win::ScopedHString::Create(base::UTF16ToWide(message));

  Microsoft::WRL::ComPtr<IAsyncOperation<UserConsentVerificationResult>>
      async_op;
  HRESULT hr = E_FAIL;
  if (base::win::GetVersion() >= base::win::Version::WIN11) {
    HWND hwnd = rfh->GetNativeView()
                    ? views::HWNDForNativeView(rfh->GetNativeView())
                    : nullptr;
    if (hwnd) {
      Microsoft::WRL::ComPtr<IUserConsentVerifierInterop> interop_factory;
      hr = base::win::GetActivationFactory<
          IUserConsentVerifierInterop,
          RuntimeClass_Windows_Security_Credentials_UI_UserConsentVerifier>(
          &interop_factory);
      if (SUCCEEDED(hr)) {
        hr = interop_factory->RequestVerificationForWindowAsync(
            hwnd, hstring_message.get(),
            __uuidof(IAsyncOperation<UserConsentVerificationResult>),
            &async_op);
      }
    }
  }
  if (FAILED(hr) || !async_op) {
    Microsoft::WRL::ComPtr<IUserConsentVerifierStatics> factory;
    hr = base::win::GetActivationFactory<
        IUserConsentVerifierStatics,
        RuntimeClass_Windows_Security_Credentials_UI_UserConsentVerifier>(
        &factory);
    if (FAILED(hr)) {
      return MakeFailedRequest(std::move(callback));
    }
    hr = factory->RequestVerificationAsync(hstring_message.get(), &async_op);
    if (FAILED(hr) || !async_op) {
      return MakeFailedRequest(std::move(callback));
    }
  }

  auto* raw_async_op = async_op.Get();
  auto request = std::make_unique<WinLocalUserVerificationRequest>(
      std::move(async_op), std::move(callback));
  auto [on_success_cb, on_async_error_cb] =
      base::SplitOnceCallback(request->MakeCallback());
  hr = base::win::PostAsyncHandlers(
      raw_async_op,
      base::BindOnce(
          [](base::OnceCallback<void(bool)> cb,
             UserConsentVerificationResult result) {
            std::move(cb).Run(result == UserConsentVerificationResult_Verified);
          },
          std::move(on_success_cb)),
      base::BindOnce([](base::OnceCallback<void(bool)> cb,
                        HRESULT) { std::move(cb).Run(false); },
                     std::move(on_async_error_cb)));
  if (FAILED(hr)) {
    return MakeFailedRequest(request->TakeCallback());
  }
  return request;
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_CHROMEOS)
std::unique_ptr<LocalUserVerificationRequest>
PerformLocalUserVerificationChromeOS(
    content::GlobalRenderFrameHostId render_frame_host_id,
    const std::string& rp_id,
    base::OnceCallback<void(bool)> callback) {
  if (ash::features::IsWebAuthNAuthDialogMergeEnabled()) {
    auto request = std::make_unique<CallbackLocalUserVerificationRequest>(
        std::move(callback));
    if (!ash::ActiveSessionAuthController::Get()->ShowAuthDialog(
            std::make_unique<ash::WebAuthNAuthRequest>(
                rp_id, request->MakeCallback()))) {
      request->PostResult(false);
    }
    return request;
  }
  auto* rfh = content::RenderFrameHost::FromID(render_frame_host_id);
  if (!rfh || !rfh->GetNativeView()) {
    return MakeFailedRequest(std::move(callback));
  }
  aura::Window* window = rfh->GetNativeView()->GetToplevelWindow();
  if (!window) {
    return MakeFailedRequest(std::move(callback));
  }
  auto request = std::make_unique<CallbackLocalUserVerificationRequest>(
      std::move(callback));
  ash::WebAuthNDialogController::Get()->ShowAuthenticationDialog(
      window, rp_id, request->MakeCallback());
  return request;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

ScopedLocalUserVerificationOverride::ScopedLocalUserVerificationOverride(
    bool supported,
    bool verify_result)
    : ScopedLocalUserVerificationOverride(
          supported,
          base::BindRepeating(
              [](bool result, base::OnceCallback<void(bool)> callback) {
                std::move(callback).Run(result);
              },
              verify_result)) {}

ScopedLocalUserVerificationOverride::ScopedLocalUserVerificationOverride(
    bool supported,
    VerifyCallback verify_callback)
    : supported_(supported),
      verify_callback_(std::move(verify_callback)),
      previous_(g_override) {
  g_override = this;
}

ScopedLocalUserVerificationOverride::~ScopedLocalUserVerificationOverride() {
  CHECK_EQ(g_override, this);
  g_override = previous_;
}

// static
ScopedLocalUserVerificationOverride*
ScopedLocalUserVerificationOverride::Get() {
  return g_override;
}

void ScopedLocalUserVerificationOverride::Verify(
    base::OnceCallback<void(bool)> callback) {
  ++verify_call_count_;
  verify_callback_.Run(std::move(callback));
}

void IsLocalUserVerificationSupported(base::OnceCallback<void(bool)> callback) {
  if (auto* override = ScopedLocalUserVerificationOverride::Get()) {
    std::move(callback).Run(override->supported());
    return;
  }
#if BUILDFLAG(IS_MAC)
  std::move(callback).Run(internal::IsLocalUserVerificationSupportedMac());
#elif BUILDFLAG(IS_WIN)
  device::fido::win::DeviceHasBiometricsAvailable(std::move(callback));
#elif BUILDFLAG(IS_CHROMEOS)
  std::move(callback).Run(true);
#else
  std::move(callback).Run(false);
#endif
}

std::unique_ptr<LocalUserVerificationRequest> PerformLocalUserVerification(
    content::GlobalRenderFrameHostId render_frame_host_id,
    const std::string& rp_id,
    base::OnceCallback<void(bool)> callback) {
  if (auto* override = ScopedLocalUserVerificationOverride::Get()) {
    auto request = std::make_unique<CallbackLocalUserVerificationRequest>(
        std::move(callback));
    override->Verify(request->MakeCallback());
    return request;
  }
#if BUILDFLAG(IS_MAC)
  return internal::PerformLocalUserVerificationMac(rp_id, std::move(callback));
#elif BUILDFLAG(IS_WIN)
  return PerformLocalUserVerificationWin(render_frame_host_id, rp_id,
                                         std::move(callback));
#elif BUILDFLAG(IS_CHROMEOS)
  return PerformLocalUserVerificationChromeOS(render_frame_host_id, rp_id,
                                              std::move(callback));
#else
  NOTREACHED();
#endif
}

}  // namespace webauthn
