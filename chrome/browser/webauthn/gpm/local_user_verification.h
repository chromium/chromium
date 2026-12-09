// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEBAUTHN_GPM_LOCAL_USER_VERIFICATION_H_
#define CHROME_BROWSER_WEBAUTHN_GPM_LOCAL_USER_VERIFICATION_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "content/public/browser/global_routing_id.h"

namespace webauthn {

// Handle for an in-flight local system user verification prompt. Destroying
// this handle cancels the prompt where supported by the platform (e.g.
// invalidating the `LAContext` on macOS) and suppresses any subsequent
// invocation of the callback passed to `PerformLocalUserVerification()`.
class LocalUserVerificationRequest {
 public:
  LocalUserVerificationRequest() = default;
  LocalUserVerificationRequest(const LocalUserVerificationRequest&) = delete;
  LocalUserVerificationRequest& operator=(const LocalUserVerificationRequest&) =
      delete;
  virtual ~LocalUserVerificationRequest() = default;
};

// Check whether the current platform supports local system user verification
// (e.g. Touch ID / device password on macOS, Windows Hello on Windows, or
// in-session auth on ChromeOS).
void IsLocalUserVerificationSupported(base::OnceCallback<void(bool)> callback);

// Prompt the user for local system user verification and invoke `callback`
// asynchronously with whether verification succeeded. Return a non-null handle
// that keeps the request active until destroyed. Callers must only invoke this
// when `IsLocalUserVerificationSupported()` reported true.
[[nodiscard]] std::unique_ptr<LocalUserVerificationRequest>
PerformLocalUserVerification(
    content::GlobalRenderFrameHostId render_frame_host_id,
    const std::string& rp_id,
    base::OnceCallback<void(bool)> callback);

class ScopedLocalUserVerificationOverride {
 public:
  using VerifyCallback =
      base::RepeatingCallback<void(base::OnceCallback<void(bool)>)>;

  explicit ScopedLocalUserVerificationOverride(bool supported,
                                               bool verify_result = true);
  ScopedLocalUserVerificationOverride(bool supported,
                                      VerifyCallback verify_callback);
  ScopedLocalUserVerificationOverride(
      const ScopedLocalUserVerificationOverride&) = delete;
  ScopedLocalUserVerificationOverride& operator=(
      const ScopedLocalUserVerificationOverride&) = delete;
  ~ScopedLocalUserVerificationOverride();

  static ScopedLocalUserVerificationOverride* Get();

  bool supported() const { return supported_; }
  int verify_call_count() const { return verify_call_count_; }
  void Verify(base::OnceCallback<void(bool)> callback);

 private:
  const bool supported_;
  VerifyCallback verify_callback_;
  int verify_call_count_ = 0;
  raw_ptr<ScopedLocalUserVerificationOverride> previous_;
};

#if BUILDFLAG(IS_MAC)
namespace internal {

bool IsLocalUserVerificationSupportedMac();
std::unique_ptr<LocalUserVerificationRequest> PerformLocalUserVerificationMac(
    const std::string& rp_id,
    base::OnceCallback<void(bool)> callback);

}  // namespace internal
#endif

}  // namespace webauthn

#endif  // CHROME_BROWSER_WEBAUTHN_GPM_LOCAL_USER_VERIFICATION_H_
