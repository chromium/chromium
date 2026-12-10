// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_LOGIN_SIGNIN_TOKEN_HANDLE_CHECKER_H_
#define CHROME_BROWSER_ASH_LOGIN_SIGNIN_TOKEN_HANDLE_CHECKER_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/account_id/account_id.h"
#include "google_apis/gaia/gaia_oauth_client.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace ash {

extern const char kTokenCheckResponseTime[];

// This class is responsible for executing token handle checks on
// behalf of `TokenHandleStore`. A check queries the tokeninfo endpoint and, if
// the token handle has expired, whether the user signs in with their Gaia
// password. Destroying a `TokenHandleChecker` cancels its pending check.
class TokenHandleChecker : public gaia::GaiaOAuthClient::Delegate {
 public:
  // Status of the token handle.
  enum class Status {
    kValid,    // The token is valid and reauthentication is not required.
    kInvalid,  // The token is invalid and reauthentication is required.
    kExpired,  // The token is valid but expired. This can happen if the user
               // changed password on the same device. Reauthentication is
               // required.
    // The token is expired, but the user does not sign in with their Gaia
    // password, so reauthentication is not required.
    kExpiredWithoutGaiaPassword,
    kUnknown,  // The token status is unknown.
  };

  // Takes an account id, and a callback.
  // Responds on the callback with -
  // `true` if the given account id uses Gaia password for authentication.
  // `false` if the given account id does not use Gaia password for
  // authentication. `nullopt` if the given account id uses an unknown
  // authentication scheme.
  using DoesUserHaveGaiaPasswordCallback = base::RepeatingCallback<
      void(const AccountId&, base::OnceCallback<void(std::optional<bool>)>)>;

  using OnTokenChecked = base::OnceCallback<
      void(const AccountId&, const std::string&, const Status&)>;

  TokenHandleChecker(
      const AccountId& account_id,
      std::string_view token,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      DoesUserHaveGaiaPasswordCallback does_user_have_gaia_password);

  TokenHandleChecker(const TokenHandleChecker&) = delete;
  TokenHandleChecker& operator=(const TokenHandleChecker&) = delete;

  ~TokenHandleChecker() override;

  // Start the token handle check by querying the tokeninfo endpoint with
  // `token_`. `callback` may destroy `this`.
  void StartCheck(OnTokenChecked callback);

 private:
  // gaia::GaiaOAuthClient::Delegate overrides.
  void OnOAuthError() override;
  void OnNetworkError(int response_code) override;
  void OnGetTokenInfoResponse(const base::DictValue& token_info) override;

  // Completes the validation request. For an expired token handle, this first
  // determines whether the user signs in with their Gaia password.
  // `outcome` denotes the status of token handle.
  // `should_record_response_time` denotes if response time metrics should be
  // logged.
  void SendCallbackResponse(const Status& outcome,
                            bool should_record_response_time);

  // Completes the check of an expired token handle.
  void OnUserHasGaiaPasswordDetermined(
      std::optional<bool> user_has_gaia_password);

  // Runs `callback_` with `status` and copies of `account_id_` and `token_`, so
  // that the callback may destroy `this`.
  void RunCallback(const Status& status);

  void RecordTokenCheckResponseTime();

  const AccountId account_id_;
  const std::string token_;
  base::TimeTicks tokeninfo_response_start_time_;
  gaia::GaiaOAuthClient gaia_client_;
  DoesUserHaveGaiaPasswordCallback does_user_have_gaia_password_;
  OnTokenChecked callback_;
  base::WeakPtrFactory<TokenHandleChecker> weak_factory_{this};
};

}  // namespace ash

#endif  // CHROME_BROWSER_ASH_LOGIN_SIGNIN_TOKEN_HANDLE_CHECKER_H_
