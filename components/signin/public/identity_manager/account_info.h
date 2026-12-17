// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_ACCOUNT_INFO_H_
#define COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_ACCOUNT_INFO_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/compiler_specific.h"
#include "base/gtest_prod_util.h"
#include "build/build_config.h"
#include "components/signin/internal/identity_manager/account_info_util.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/account_capabilities.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "ui/gfx/image/image.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/scoped_java_ref.h"
#include "components/signin/public/android/jni_headers/AccountInfo_shared_jni.h"
#include "components/signin/public/android/jni_headers/CoreAccountInfo_shared_jni.h"
#endif

class AccountTrackerService;

// Value representing no picture URL associated with an account.
extern const char kNoPictureURLFound[];

// Stores the basic information about an account that is always known
// about the account (from the moment it is added to the system until
// it is removed). It will infrequently, if ever, change.
struct CoreAccountInfo {
  CoreAccountInfo();
  ~CoreAccountInfo();

  CoreAccountInfo(const CoreAccountInfo& other);
  CoreAccountInfo(CoreAccountInfo&& other) noexcept;

  CoreAccountInfo& operator=(const CoreAccountInfo& other);
  CoreAccountInfo& operator=(CoreAccountInfo&& other) noexcept;

  CoreAccountId account_id;
  GaiaId gaia;

  // Displaying the `email` in display fields (e.g. Android View) can be
  // restricted. Please verify displayability using
  // `AccountInfo::CanHaveEmailAddressDisplayed()`.
  std::string email;

  bool is_under_advanced_protection = false;

  // Returns true if all fields in the account info are empty.
  bool IsEmpty() const;
};

// Stores all the information known about an account. Part of the information
// may only become available asynchronously, which is indicated by optional
// return values.
class AccountInfo {
 public:
  class Builder;

  AccountInfo();
  ~AccountInfo();

  AccountInfo(const AccountInfo& other);
  AccountInfo(AccountInfo&& other) noexcept;

  AccountInfo& operator=(const AccountInfo& other);
  AccountInfo& operator=(AccountInfo&& other) noexcept;

  // Returns basic information about the account that is always known.
  const CoreAccountInfo& GetCoreAccountInfo() const LIFETIME_BOUND;

  // Returns an account ID.
  //
  // The account ID is always known but `GetAccountId()`
  // may return an empty object in the following scenarios:
  // 1. `AccountInfo` itself is empty.
  // 2. `AccountInfo` is still being initialized inside of the signin component.
  //
  // TODO(crbug.com/458409080): eliminate case 1 by replacing empty
  // `AccountInfo`s with `std::optional<AccountInfo>`.
  // TODO(crbug.com/40268200): eliminate case 2 when migration to Gaia ID
  // completes and we always can create `CoreAccountId` from `GaiaId`.
  const CoreAccountId& GetAccountId() const LIFETIME_BOUND;

  // Returns Gaia ID of the account.
  //
  // The Gaia ID is always known but `GetGaiaId()` may return an empty object in
  // the following scenarios:
  // 1. `AccountInfo` itself is empty.
  // 2. The account is under migration and its Gaia ID isn't known yet (ChromeOS
  // only).
  // 3. `AccountInfo` was created by calling
  // `AccountTrackerService::StartTrackingAccount()` without providing a Gaia
  // ID.
  //
  // TODO(crbug.com/458409080): eliminate case 1 by replacing empty
  // `AccountInfo`s with `std::optional<AccountInfo>`.
  // TODO(crbug.com/40268200): eliminate case 2 when migration to Gaia ID
  // completes and all accounts have populated Gaia ID.
  // TODO(crbug.com/40283608): eliminate case 3 when the account tracker stops
  // tracking new incomplete accounts.
  const GaiaId& GetGaiaId() const LIFETIME_BOUND;

  // Returns email address of the account.
  //
  // Displaying the email in display fields (e.g. Android View) can be
  // restricted. Please verify displayability using
  // `CanHaveEmailAddressDisplayed()`.
  //
  // The email is always known but `GetEmail()` may return an empty string in
  // the following scenarios:
  // 1. `AccountInfo` itself is empty.
  // 2. `AccountInfo` was created by calling
  // `AccountTrackerService::StartTrackingAccount()` without providing an email.
  //
  // TODO(crbug.com/458409080): eliminate case 1 by replacing empty
  // `AccountInfo`s with `std::optional<AccountInfo>`.
  // TODO(crbug.com/40283608): eliminate case 2 when the account tracker stops
  // tracking new incomplete accounts.
  std::string_view GetEmail() const LIFETIME_BOUND;

  // Returns whether the account is under advanced protection.
  bool IsUnderAdvancedProtection() const;

  // Returns the full name of the account.
  // Returns std::nullopt if the value is unknown yet.
  std::optional<std::string_view> GetFullName() const LIFETIME_BOUND;

  // Returns the given name of the account.
  // Returns std::nullopt if the value is unknown yet.
  std::optional<std::string_view> GetGivenName() const LIFETIME_BOUND;

  // Returns the hosted domain of the account. Might be empty if an account
  // doesn't have a hosted domain.
  // Returns std::nullopt if the value is unknown yet.
  std::optional<std::string_view> GetHostedDomain() const LIFETIME_BOUND;

  // Returns the URL of the account avatar. Might be empty if the account
  // doesn't have a usable avatar.
  // Returns std::nullopt if the value is unknown yet.
  std::optional<std::string_view> GetAvatarUrl() const LIFETIME_BOUND;

  // Returns the last downloaded account avatar URL with size.
  // Returns std::nullopt if the avatar image hasn't been downloaded yet.
  std::optional<std::string_view> GetLastDownloadedAvatarUrlWithSize() const
      LIFETIME_BOUND;

  // Returns the account avatar image.
  // Returns std::nullopt if the avatar image hasn't been downloaded yet.
  std::optional<gfx::Image> GetAvatarImage() const;

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Returns access point used to add the account, which is also updated on
  // reauth. The access point is not updated when signing in to Chrome, only
  // when the token is updated or refreshed.
  std::optional<signin_metrics::AccessPoint> GetLastAuthenticationAccessPoint()
      const;
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  // Returns the account capabilities.
  const AccountCapabilities& GetAccountCapabilities() const LIFETIME_BOUND;

  // Returns whether this is a child account.
  signin::Tribool IsChildAccount() const;

  // Returns the locale of the account.
  // Returns std::nullopt if the value is unknown yet.
  std::optional<std::string_view> GetLocale() const LIFETIME_BOUND;

  // Returns true if all fields in the account info are empty.
  bool IsEmpty() const;

  // Returns true if all non-optional fields in this account info are filled.
  // Note: IsValid() does not check if `access_point`, `is_child_account`,
  // `capabilities` or `locale` are filled.
  // Deprecated: check availability of specific fields instead.
  bool IsValid() const;

  // Updates the empty fields of |this| with |other|. Returns whether at least
  // one field was updated.
  bool UpdateWith(const AccountInfo& other);

  // Returns `kTrue` the given `hosted_domain` is managed (different from
  // kNoHostedDomainFound). Returns `kFalse` for gmail.com and other non-managed
  // domains like yahoo.com. Returns `kUnknown` if `hosted_domain` is still
  // unknown (empty).
  static signin::Tribool IsManaged(const std::string& hosted_domain);

  // Returns true if the account has no hosted domain but is a dasher account.
  bool IsMemberOfFlexOrg() const;

  // Returns `kTrue` if the account is managed (`hosted_domain` is non empty
  // different from kNoHostedDomainFound). Returns `kFalse` for gmail.com
  // accounts and other non-managed accounts like yahoo.com. Returns `kUnknown`
  // if `hosted_domain` is still unknown (empty).
  signin::Tribool IsManaged() const;

  // Returns `kTrue` if the account is managed and can apply account level
  // enterprise policies. Returns `kFalse` if the account is not managed or if
  // the account is managed but cannot apply account level enterprise policies.
  // Returns `kUnknown` the value is unknown.
  signin::Tribool CanApplyAccountLevelEnterprisePolicies() const;

#if !BUILDFLAG(IS_IOS)
  bool IsEduAccount() const;

  // Returns true if the account email can be used in display fields.
  // If `capabilities.can_have_email_address_displayed()` is unknown at the time
  // this function is called, the email address will be considered displayable.
  bool CanHaveEmailAddressDisplayed() const;
#endif

 private:
  friend class Builder;
  friend class AccountCapabilitiesTestMutator;

  CoreAccountInfo core_account_info_;

  // Mandatory fields for `IsValid()` to return true:
  std::string full_name_;
  std::string given_name_;
  std::string hosted_domain_;
  std::string picture_url_;

  std::string locale_;
  std::string last_downloaded_image_url_with_size_;
  signin::Tribool is_child_account_ = signin::Tribool::kUnknown;
  AccountCapabilities capabilities_;
  gfx::Image account_image_;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::optional<signin_metrics::AccessPoint> access_point_;
#endif
};

// Builder class for constructing AccountInfo objects.
//
// Setter methods do not allow setting unknown values. To keep an AccountInfo
// class member in an unknown state, do not call a corresponding setter.
class AccountInfo::Builder {
 public:
  // `gaia_id` and `email` must be non-empty.
  Builder(const GaiaId& gaia_id, std::string_view email);

  // Builders that allow augmenting an already existing object with extra
  // values. Mostly useful for tests.
  // Source objects must have non-empty `gaia_id` and `email`.
  explicit Builder(const CoreAccountInfo& core_account_info);
  explicit Builder(const AccountInfo& account_info);

  Builder(const Builder&) = delete;
  Builder& operator=(const Builder&) = delete;

  Builder(Builder&& other) noexcept;
  Builder& operator=(Builder&& other) noexcept;

  ~Builder();

  // `Builder` will be invalid after calling this.
  AccountInfo Build();

  // Setters for CoreAccountInfo members.
  Builder& SetEmail(std::string_view email);

  // Note: This method is a no-op if `kGaiaAccountIdEnforcement` is enabled,
  // as the account id is derived from the gaia id instead.
  // TODO(crbug.com/502237328): Remove the method.
  Builder& SetAccountId(const CoreAccountId& account_id);

  Builder& SetIsUnderAdvancedProtection(bool is_under_advanced_protection);

  // The following AccountInfo class members are never supposed to contain empty
  // known values. Thus, these setters do not allow setting empty values.
  //
  // To keep a value unknown, do not call a corresponding setter.
  Builder& SetFullName(std::string_view full_name);
  Builder& SetGivenName(std::string_view given_name);
  Builder& SetLocale(std::string_view locale);

  // The following AccountInfo class members can be reset back to the unknown
  // state by setting an empty value.
  Builder& SetLastDownloadedAvatarUrlWithSize(
      std::string_view avatar_url_with_size);
  Builder& SetAvatarImage(const gfx::Image& avatar_image);

  // The following AccountInfo class members have well-defined empty values.
  //
  // To set an empty value, call a setter with an empty value.
  //
  // To keep a value unknown, do not call a corresponding setter.
  Builder& SetHostedDomain(std::string_view hosted_domain);
  Builder& SetAvatarUrl(std::string_view avatar_url);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  Builder& SetLastAuthenticationAccessPoint(
      signin_metrics::AccessPoint access_point);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  Builder& SetIsChildAccount(signin::Tribool is_child_account);

  Builder& UpdateAccountCapabilitiesWith(const AccountCapabilities& other);
  Builder& SetAccountCapabilities(const AccountCapabilities& capabilities);

 private:
  FRIEND_TEST_ALL_PREFIXES(AccountInfoTest, CreateWithPossiblyEmptyGaiaId);
  FRIEND_TEST_ALL_PREFIXES(AccountInfoTest,
                           CreateWithPossiblyEmptyGaiaIdAndEmail);
  friend class AccountTrackerService;
  friend std::optional<AccountInfo> signin::DeserializeAccountInfo(
      const base::DictValue& dict);
  // Default constructor is only available to support ongoing migrations.
  // TODO(crbug.com/40268200): remove this after the migration is done.
  Builder();
  // Factory function that permits creating `AccountInfo` with an empty Gaia ID.
  // It exists only to support an ongoing migration and shouldn't be used for
  // other purposes.
  // Please note that despite the name, this method still requires a non-empty
  // gaia id if kGaiaAccountIdEnforcement is enabled.
  // TODO(crbug.com/502237328): Remove after kGaiaAccountIdEnforcement launch.
  static AccountInfo::Builder CreateWithPossiblyEmptyGaiaId(
      const GaiaId& gaia_id,
      std::string_view email);
  // Factory function that permits creating `AccountInfo` with an empty Gaia ID
  // or empty email.
  // It exists only to support an ongoing migration and shouldn't be used for
  // other purposes.
  // Please note that despite the name, this method still requires a non-empty
  // gaia id if kGaiaAccountIdEnforcement is enabled.
  // TODO(crbug.com/40283608): Remove after seeding incomplete accounts is
  // stopped.
  static AccountInfo::Builder CreateWithPossiblyEmptyGaiaIdAndEmail(
      const GaiaId& gaia_id,
      std::string_view email);

  AccountInfo account_info_;
};

bool operator==(const CoreAccountInfo& l, const CoreAccountInfo& r);
std::ostream& operator<<(std::ostream& os, const CoreAccountInfo& account);
std::ostream& operator<<(std::ostream& os, const AccountInfo& account);

// Comparing `AccountInfo`s is likely a mistake. You should compare either
// `CoreAccountId` or `CoreAccountInfo` instead:
//
//   AccountInfo l, r;
//   // if (l == r) {
//   if (l.GetAccountId() == r.GetAccountId()) {}
//
bool operator==(const AccountInfo& l, const AccountInfo& r) = delete;
bool operator!=(const AccountInfo& l, const AccountInfo& r) = delete;

#if BUILDFLAG(IS_ANDROID)
// Constructs a Java CoreAccountInfo from the provided C++ CoreAccountInfo.
base::android::ScopedJavaLocalRef<jobject> ConvertToJavaCoreAccountInfo(
    JNIEnv* env,
    const CoreAccountInfo& account_info);

// Constructs a Java AccountInfo from the provided C++ AccountInfo.
base::android::ScopedJavaLocalRef<jobject> ConvertToJavaAccountInfo(
    JNIEnv* env,
    const AccountInfo& account_info);

// Constructs a C++ CoreAccountInfo from the provided Java CoreAccountInfo.
CoreAccountInfo ConvertFromJavaCoreAccountInfo(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& j_core_account_info);

// Constructs a C++ AccountInfo from the provided Java AccountInfo.
AccountInfo ConvertFromJavaAccountInfo(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& j_account_info);

namespace jni_zero {
template <>
struct FromJniTrait<CoreAccountInfo, JCoreAccountInfo> {
  static CoreAccountInfo Convert(
      JNIEnv* env,
      JavaRef<JCoreAccountInfo> j_core_account_info) {
    return ConvertFromJavaCoreAccountInfo(env, j_core_account_info);
  }
};

template <>
struct ToJniTrait<JCoreAccountInfo, CoreAccountInfo> {
  static ScopedJavaLocalRef<JCoreAccountInfo> Convert(
      JNIEnv* env,
      const CoreAccountInfo& core_account_info) {
    return ConvertToJavaCoreAccountInfo(env, core_account_info);
  }
};

template <>
struct FromJniTrait<AccountInfo, JAccountInfo> {
  static AccountInfo Convert(JNIEnv* env,
                             JavaRef<JAccountInfo> j_account_info) {
    return ConvertFromJavaAccountInfo(env, j_account_info);
  }
};

template <>
struct ToJniTrait<JAccountInfo, AccountInfo> {
  static ScopedJavaLocalRef<JAccountInfo> Convert(
      JNIEnv* env,
      const AccountInfo& account_info) {
    return ConvertToJavaAccountInfo(env, account_info);
  }
};
}  // namespace jni_zero
#endif

#endif  // COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_ACCOUNT_INFO_H_
