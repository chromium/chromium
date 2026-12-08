// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/signin_ui_error.h"

#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/not_fatal_until.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "ui/base/l10n/l10n_util.h"

namespace {

std::u16string ErrorTypeToString(SigninUIError::Type error_type) {
  return u"Error " + base::NumberToString16(std::to_underlying(error_type));
}

std::u16string GetGoogleServiceAuthErrorMessage(
    const GoogleServiceAuthError& error) {
  switch (error.state()) {
    case GoogleServiceAuthError::INVALID_GAIA_CREDENTIALS:
      if (error.GetInvalidGaiaCredentialsReason() ==
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER) {
        return l10n_util::GetStringUTF16(
            IDS_SIGNIN_ERROR_INVALID_CREDENTIALS_REJECTED_BY_SERVER);
      }
      break;
    case GoogleServiceAuthError::CONNECTION_FAILED:
      return l10n_util::GetStringFUTF16(
          IDS_SIGNIN_ERROR_CONNECTION_FAILED,
          base::NumberToString16(error.GetNetworkError()));
    case GoogleServiceAuthError::SERVICE_UNAVAILABLE:
      if (error.error_message().empty()) {
        return l10n_util::GetStringUTF16(IDS_SIGNIN_ERROR_SERVICE_UNAVAILABLE);
      }
      break;
    case GoogleServiceAuthError::REQUEST_CANCELED:
      return l10n_util::GetStringUTF16(IDS_SIGNIN_ERROR_REQUEST_CANCELED);
    case GoogleServiceAuthError::ACCOUNT_NOT_FOUND:
    case GoogleServiceAuthError::UNEXPECTED_SERVICE_RESPONSE:
    case GoogleServiceAuthError::SERVICE_ERROR:
    case GoogleServiceAuthError::SCOPE_LIMITED_UNRECOVERABLE_ERROR:
    case GoogleServiceAuthError::CHALLENGE_RESPONSE_REQUIRED:
    case GoogleServiceAuthError::DEVICE_MANAGEMENT_ERROR:
      break;
    case GoogleServiceAuthError::NONE:
    case GoogleServiceAuthError::NUM_STATES:
      NOTREACHED();
  }

  // Other error states are not expected to reach the sign-in error UI. Report a
  // non-fatal dump so missing translations can be detected and added if new
  // states become reachable (https://crbug.com/41377018), while falling back to
  // the non-localized `ToString()` message.
  std::string error_string = error.ToString();
  SCOPED_CRASH_KEY_NUMBER("SigninUIError", "state",
                          std::to_underlying(error.state()));
  SCOPED_CRASH_KEY_STRING64("SigninUIError", "error", error_string);
  base::debug::DumpWithoutCrashing();
  return base::UTF8ToUTF16(error_string);
}

}  // namespace

// ------------------------------ SigninUIError --------------------------------

// static
SigninUIError SigninUIError::Ok() {
  return SigninUIError(Type::kOk, std::string(), std::u16string());
}

// static
SigninUIError SigninUIError::UsernameNotAllowedByPatternFromPrefs(
    std::string_view email) {
  return SigninUIError(
      Type::kUsernameNotAllowedByPatternFromPrefs, email,
      l10n_util::GetStringUTF16(IDS_SIGN_IN_LOGIN_NAME_PROHIBITED));
}

// static
SigninUIError SigninUIError::WrongReauthAccount(
    std::string_view email,
    std::string_view current_email) {
  return SigninUIError(
      Type::kWrongReauthAccount, email,
      l10n_util::GetStringFUTF16(IDS_SYNC_WRONG_EMAIL,
                                 base::UTF8ToUTF16(current_email)));
}

// static
SigninUIError SigninUIError::AccountAlreadyUsedByAnotherProfile(
    std::string_view email,
    const base::FilePath& another_profile_path) {
  SigninUIError error(
      Type::kAccountAlreadyUsedByAnotherProfile, email,
      l10n_util::GetStringUTF16(IDS_SYNC_USER_NAME_IN_USE_ERROR));
  error.another_profile_path_ = another_profile_path;
  return error;
}

// static
SigninUIError SigninUIError::ProfileWasUsedByAnotherAccount(
    std::string_view email,
    std::string_view last_email) {
  return SigninUIError(
      Type::kProfileWasUsedByAnotherAccount, email,
      l10n_util::GetStringFUTF16(IDS_SYNC_USED_PROFILE_ERROR,
                                 base::UTF8ToUTF16(last_email)));
}

// static
SigninUIError SigninUIError::FromGoogleServiceAuthError(
    std::string_view email,
    const GoogleServiceAuthError& error) {
  return SigninUIError(Type::kFromGoogleServiceAuthError, email,
                       GetGoogleServiceAuthErrorMessage(error));
}

#if BUILDFLAG(IS_WIN)
// static
SigninUIError SigninUIError::FromCredentialProviderUiExitCode(
    std::string_view email,
    credential_provider::UiExitCodes exit_code) {
  SigninUIError error(Type::kFromCredentialProviderUiExitCode, email,
                      base::NumberToString16(exit_code));
  error.credential_provider_exit_code_ = exit_code;
  return error;
}
#endif

SigninUIError SigninUIError::NoProfile(std::string_view email) {
  return SigninUIError(Type::kNoProfile, email,
                       ErrorTypeToString(Type::kNoProfile));
}

SigninUIError SigninUIError::SigninDisallowed(std::string_view email) {
  return SigninUIError(Type::kSigninDisallowed, email,
                       ErrorTypeToString(Type::kSigninDisallowed));
}

SigninUIError SigninUIError::SigninCookiesDisallowed(std::string_view email) {
  return SigninUIError(Type::kSigninCookiesDisallowed, email,
                       ErrorTypeToString(Type::kSigninCookiesDisallowed));
}

SigninUIError SigninUIError::NoIdentityManager(std::string_view email) {
  return SigninUIError(Type::kNoIdentityManager, email,
                       ErrorTypeToString(Type::kNoIdentityManager));
}

SigninUIError::SigninUIError(const SigninUIError& other) = default;
SigninUIError& SigninUIError::operator=(const SigninUIError& other) = default;

bool SigninUIError::IsOk() const {
  return type_ == Type::kOk;
}

SigninUIError::Type SigninUIError::type() const {
  return type_;
}

const std::u16string& SigninUIError::email() const {
  return email_;
}

const std::u16string& SigninUIError::message() const {
  return message_;
}

const base::FilePath& SigninUIError::another_profile_path() const {
  CHECK(type() == Type::kAccountAlreadyUsedByAnotherProfile,
        base::NotFatalUntil::M162);
  return another_profile_path_;
}

#if BUILDFLAG(IS_WIN)
credential_provider::UiExitCodes SigninUIError::credential_provider_exit_code()
    const {
  CHECK(type() == Type::kFromCredentialProviderUiExitCode,
        base::NotFatalUntil::M162);
  return credential_provider_exit_code_;
}
#endif

SigninUIError::SigninUIError(Type type,
                             std::string_view email,
                             const std::u16string& error_message)
    : type_(type), email_(base::UTF8ToUTF16(email)), message_(error_message) {}

// ---------------------------- ForceSigninUIError -----------------------------

ForceSigninUIError::ForceSigninUIError(const ForceSigninUIError& other) =
    default;
ForceSigninUIError& ForceSigninUIError::operator=(
    const ForceSigninUIError& other) = default;

// static
ForceSigninUIError ForceSigninUIError::ErrorNone() {
  return ForceSigninUIError(Type::kNone, std::string());
}

// static
ForceSigninUIError ForceSigninUIError::ReauthNotAllowed() {
  return ForceSigninUIError(Type::kReauthNotAllowed, std::string());
}

// static
ForceSigninUIError ForceSigninUIError::ReauthWrongAccount(
    const std::string& email) {
  CHECK(!email.empty());
  return ForceSigninUIError(Type::kReauthWrongAccount, email);
}

// static
ForceSigninUIError ForceSigninUIError::ReauthTimeout() {
  return ForceSigninUIError(Type::kReauthTimeout, std::string());
}

// static
ForceSigninUIError ForceSigninUIError::SigninPatternNotMatching(
    const std::string& email) {
  CHECK(!email.empty());
  return ForceSigninUIError(Type::kSigninPatternNotMatching, email);
}

// static
ForceSigninUIError ForceSigninUIError::ReauthNotSupportedByGlicFlow() {
  return ForceSigninUIError(Type::kReauthNotSupportedByGlicFlow, std::string());
}

// static
ForceSigninUIError
ForceSigninUIError::ReauthNotSupportedByOmniboxEverywhereFlow() {
  return ForceSigninUIError(Type::kReauthNotSupportedByOmniboxEverywhereFlow,
                            std::string());
}

ForceSigninUIError::UiTexts ForceSigninUIError::GetErrorTexts() const {
  CHECK_NE(type_, Type::kNone);
  switch (type_) {
    case Type::kReauthNotAllowed:
      return {
          l10n_util::GetStringUTF16(
              IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_DIALOG_NOT_ALLOWED_TITLE),
          l10n_util::GetStringUTF16(
              IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_DIALOG_NOT_ALLOWED_BODY)};
    case Type::kReauthWrongAccount:
      CHECK(!email_.empty());
      return {
          l10n_util::GetStringUTF16(
              IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_DIALOG_WRONG_ACCOUNT_TITLE),
          l10n_util::GetStringFUTF16(
              IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_DIALOG_WRONG_ACCOUNT_BODY,
              base::UTF8ToUTF16(email_))};
    case Type::kReauthTimeout:
      return {l10n_util::GetStringUTF16(
                  IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_TIMEOUT_TITLE),
              l10n_util::GetStringUTF16(
                  IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_TIMEOUT_BODY)};
    case Type::kSigninPatternNotMatching:
      CHECK(!email_.empty());
      return {l10n_util::GetStringFUTF16(IDS_SIGNIN_ERROR_EMAIL_TITLE,
                                         base::UTF8ToUTF16(email_)),
              l10n_util::GetStringUTF16(IDS_SIGN_IN_LOGIN_NAME_PROHIBITED)};
    case Type::kReauthNotSupportedByGlicFlow:
      return {
          l10n_util::GetStringUTF16(
              IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_DIALOG_NOT_SUPPORTED_BY_GLIC_FLOW_TITLE),
          l10n_util::GetStringUTF16(
              IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_DIALOG_NOT_SUPPORTED_BY_GLIC_FLOW_BODY)};
    case Type::kReauthNotSupportedByOmniboxEverywhereFlow:
      return {
          l10n_util::GetStringUTF16(
              IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_DIALOG_NOT_SUPPORTED_BY_OMNIBOX_EVERYWHERE_FLOW_TITLE),
          l10n_util::GetStringUTF16(
              IDS_PROFILE_PICKER_FORCE_SIGN_IN_ERROR_DIALOG_NOT_SUPPORTED_BY_OMNIBOX_EVERYWHERE_FLOW_BODY)};
    case Type::kNone:
      NOTREACHED();
  }
}

ForceSigninUIError::Type ForceSigninUIError::type() const {
  return type_;
}

ForceSigninUIError::ForceSigninUIError(Type type, const std::string& email)
    : type_(type), email_(email) {}
