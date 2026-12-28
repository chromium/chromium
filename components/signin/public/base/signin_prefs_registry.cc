// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/base/signin_prefs_registry.h"

#include <algorithm>
#include <array>
#include <string_view>

#include "base/json/values_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/signin/public/base/signin_prefs_keys.h"

namespace {

using PrefDescriptor = SigninPrefsRegistry::PrefDescriptor;

template <size_t N>
consteval std::array<std::string_view, SigninPrefsRegistry::kMaxParentDepth>
ToParentStorage(const std::array<std::string_view, N>& parents) {
  static_assert(N <= SigninPrefsRegistry::kMaxParentDepth,
                "Raise SigninPrefsRegistry::kMaxParentDepth");
  std::array<std::string_view, SigninPrefsRegistry::kMaxParentDepth> storage =
      {};
  for (size_t i = 0; i < N; ++i) {
    storage[i] = parents[i];
  }
  return storage;
}

// Registry of all active per-account preferences managed by `SigninPrefs`.
// LINT.IfChange(SigninPrefsKeys)
constexpr PrefDescriptor kRegisteredSigninPrefs[] = {
    {.key = signin::internal::kChromeLastSigninTime,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kChromeLastSignoutTime,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kChromeSigninInterceptionUserChoice,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kChromeSigninInterceptionLastBubbleDeclineTime,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kChromeSigninInterceptionRepromptCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kChromeSigninInterceptionDismissCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoPrefs,
     .type = base::Value::Type::DICT},
    {.key = signin::internal::kCrossDevicePromoHistoryDictKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDevicePromoRootParents),
     .type = base::Value::Type::DICT},
    {.key = signin::internal::kCrossDevicePromoShownCountKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDeviceHistoryPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoDismissedCountKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDeviceHistoryPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoLastDismissedTimeKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDeviceHistoryPromoParents),
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kCrossDevicePromoBookmarkSaveDictKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDevicePromoRootParents),
     .type = base::Value::Type::DICT},
    {.key = signin::internal::kCrossDevicePromoShownCountKey,
     .parent_keys_storage = ToParentStorage(
         signin::internal::kCrossDeviceBookmarkSavePromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoDismissedCountKey,
     .parent_keys_storage = ToParentStorage(
         signin::internal::kCrossDeviceBookmarkSavePromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoLastDismissedTimeKey,
     .parent_keys_storage = ToParentStorage(
         signin::internal::kCrossDeviceBookmarkSavePromoParents),
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kCrossDevicePromoPasswordSaveDictKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDevicePromoRootParents),
     .type = base::Value::Type::DICT},
    {.key = signin::internal::kCrossDevicePromoShownCountKey,
     .parent_keys_storage = ToParentStorage(
         signin::internal::kCrossDevicePasswordSavePromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoDismissedCountKey,
     .parent_keys_storage = ToParentStorage(
         signin::internal::kCrossDevicePasswordSavePromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoLastDismissedTimeKey,
     .parent_keys_storage = ToParentStorage(
         signin::internal::kCrossDevicePasswordSavePromoParents),
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kCrossDevicePromoAddressSaveDictKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDevicePromoRootParents),
     .type = base::Value::Type::DICT},
    {.key = signin::internal::kCrossDevicePromoShownCountKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDeviceAddressSavePromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoDismissedCountKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDeviceAddressSavePromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoLastDismissedTimeKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDeviceAddressSavePromoParents),
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kCrossDevicePromoPaymentSaveDictKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDevicePromoRootParents),
     .type = base::Value::Type::DICT},
    {.key = signin::internal::kCrossDevicePromoShownCountKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDevicePaymentSavePromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoDismissedCountKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDevicePaymentSavePromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kCrossDevicePromoLastDismissedTimeKey,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kCrossDevicePaymentSavePromoParents),
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kPasswordSignInPromoShownCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAddressSignInPromoShownCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kBookmarkSignInPromoShownCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAutofillSignInPromoDismissCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kBookmarkManagerSignInPromoShownCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kBookmarkManagerSignInPromoDismissCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kSearchAIModeSignInPromoShownCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kSearchAIModeSignInPromoDismissCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kSearchAIModeSignInPromoLastImpressionTime,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kExtensionsExplicitBrowserSigninEnabled,
     .type = base::Value::Type::BOOLEAN},
    {.key = signin::internal::kBookmarksExplicitBrowserSigninEnabled,
     .type = base::Value::Type::BOOLEAN},
#if BUILDFLAG(IS_ANDROID)
    {.key = signin::internal::kDeviceSignalsPermanentConsentReceived,
     .type = base::Value::Type::BOOLEAN},
#endif  // BUILDFLAG(IS_ANDROID)
    {.key = signin::internal::kBookmarkBatchUploadPromoDismissCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kBookmarkBatchUploadPromoLastDismissTime,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kPolicyDisclaimerLastRegistrationFailureTime,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kAvatarButtonPromoCountDictionary,
     .type = base::Value::Type::DICT},
    {.key = signin::internal::kAvatarButtonHistorySyncPromoShownCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAvatarButtonHistorySyncPromoUsedCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAvatarButtonBatchUploadPromoShownCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAvatarButtonBatchUploadPromoUsedCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAvatarButtonBatchUploadBookmarkPromoShownCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAvatarButtonBatchUploadBookmarkPromoUsedCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::
         kAvatarButtonBatchUploadWindows10DepreciationPromoShownCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::
         kAvatarButtonBatchUploadWindows10DepreciationPromoUsedCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAvatarButtonSigninPromoShownCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAvatarButtonSigninPromoUsedCount,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAvatarButtonSigninPromoLastShownTime,
     .parent_keys_storage =
         ToParentStorage(signin::internal::kAvatarButtonPromoParents),
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kAccountMetricsId,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAccountMetricsIdIsCapped,
     .type = base::Value::Type::BOOLEAN},
    {.key = signin::internal::kAccountSwitchingTag,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAccountSwitchingTime,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kAccountSwitchingSourceAccountHash,
     .type = base::Value::Type::STRING},
    {.key = signin::internal::kGoogleWebActiveDaysBitmask,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kGoogleWebLastActiveDay,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kBatchUploadLastUploadRemainingLocalDataCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kHistoryPageHistorySyncPromoShownCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kHistoryPageHistorySyncPromoShownAfterDismissal,
     .type = base::Value::Type::BOOLEAN},
    {.key =
         signin::internal::kHistoryPageHistorySyncPromoLastDismissedTimestamp,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
};
// LINT.ThenChange(//components/signin/public/base/signin_prefs_keys.h:SigninPrefsKeys)

// Registry of all active multi-account preferences stored in
// `signin.multiple_accounts_metadata_list`.
// LINT.IfChange(MultipleAccountsSigninPrefsKeys)
constexpr PrefDescriptor kRegisteredMultipleAccountsSigninPrefs[] = {
    {.key = signin::internal::kAccountSwitchingPromoShownCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAccountSwitchingPromoIgnoreCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAccountSwitchingPromoExplicitDismissalCount,
     .type = base::Value::Type::INTEGER},
    {.key = signin::internal::kAccountSwitchingPromoSuppressedBySwitch,
     .type = base::Value::Type::BOOLEAN},
    {.key = signin::internal::kAccountSwitchingSwitchBackWindowStartTime,
     .type = base::Value::Type::STRING,
     .is_timestamp = true},
    {.key = signin::internal::kAccountSwitchingSwitchBackCount,
     .type = base::Value::Type::INTEGER},
};
// LINT.ThenChange(//components/signin/public/base/signin_prefs_keys.h:MultipleAccountsSigninPrefsKeys)

// Note: keys are compared before parents everywhere below, as building the
// parent spans is comparatively expensive and these checks run at compile time
// within Clang's `-fconstexpr-steps` limit.
constexpr const PrefDescriptor* FindPrefDescriptor(
    base::span<const PrefDescriptor> prefs,
    base::span<const std::string_view> parents,
    std::string_view key) {
  for (const auto& pref : prefs) {
    if (pref.key == key && std::ranges::equal(pref.parent_keys(), parents)) {
      return &pref;
    }
  }
  return nullptr;
}

constexpr bool HasNonEmptyUniqueKeys(base::span<const PrefDescriptor> prefs) {
  for (size_t i = 0; i < prefs.size(); ++i) {
    if (prefs[i].key.empty()) {
      return false;
    }
    for (size_t j = i + 1; j < prefs.size(); ++j) {
      if (prefs[i].key == prefs[j].key &&
          std::ranges::equal(prefs[i].parent_keys(), prefs[j].parent_keys())) {
        return false;
      }
    }
  }
  return true;
}

constexpr bool TimestampsAreStrings(base::span<const PrefDescriptor> prefs) {
  for (const auto& pref : prefs) {
    if (pref.is_timestamp && pref.type != base::Value::Type::STRING) {
      return false;
    }
  }
  return true;
}

constexpr bool ParentsAreRegisteredDicts(
    base::span<const PrefDescriptor> prefs) {
  for (const auto& pref : prefs) {
    base::span<const std::string_view> parents = pref.parent_keys();
    for (size_t depth = 0; depth < parents.size(); ++depth) {
      const PrefDescriptor* parent_def =
          FindPrefDescriptor(prefs, parents.first(depth), parents[depth]);
      if (!parent_def || parent_def->type != base::Value::Type::DICT) {
        return false;
      }
    }
  }
  return true;
}

constexpr bool DeprecatedPrefsAreUnregistered(
    base::span<const PrefDescriptor> prefs,
    base::span<const std::string_view> deprecated_keys) {
  for (std::string_view deprecated : deprecated_keys) {
    for (const auto& pref : prefs) {
      if (pref.key == deprecated) {
        return false;
      }
    }
  }
  return true;
}

// Ensures that no registered key contains a dot prefix matching a registered
// dictionary key at the same level (e.g. a key "foo.bar" alongside a dict
// "foo"). This prevents ambiguous path resolutions for the Sign-in prefs tab of
// chrome://signin-internals.
constexpr bool NoDottedKeyShadowsDict(base::span<const PrefDescriptor> prefs) {
  for (const auto& dict : prefs) {
    if (dict.type != base::Value::Type::DICT) {
      continue;
    }
    for (const auto& other : prefs) {
      if (&dict == &other || other.key.size() <= dict.key.size() ||
          !other.key.starts_with(dict.key) ||
          other.key[dict.key.size()] != '.') {
        continue;
      }
      if (std::ranges::equal(dict.parent_keys(), other.parent_keys())) {
        return false;
      }
    }
  }
  return true;
}

constexpr bool TypesAreSet(base::span<const PrefDescriptor> prefs) {
  for (const auto& pref : prefs) {
    if (pref.type != base::Value::Type::BOOLEAN &&
        pref.type != base::Value::Type::INTEGER &&
        pref.type != base::Value::Type::STRING &&
        pref.type != base::Value::Type::DICT) {
      return false;
    }
  }
  return true;
}

constexpr bool ParentKeysStorageHasNoGaps(
    base::span<const PrefDescriptor> prefs) {
  for (const auto& pref : prefs) {
    bool seen_empty = false;
    for (std::string_view parent : pref.parent_keys_storage) {
      if (parent.empty()) {
        seen_empty = true;
      } else if (seen_empty) {
        return false;
      }
    }
  }
  return true;
}

#define VALIDATE_SIGNIN_PREFS_REGISTRY(registry)            \
  static_assert(HasNonEmptyUniqueKeys(registry));           \
  static_assert(TypesAreSet(registry));                     \
  static_assert(ParentKeysStorageHasNoGaps(registry));      \
  static_assert(TimestampsAreStrings(registry));            \
  static_assert(ParentsAreRegisteredDicts(registry));       \
  static_assert(DeprecatedPrefsAreUnregistered(             \
      registry, signin::internal::kDeprecatedSigninPrefs)); \
  static_assert(NoDottedKeyShadowsDict(registry))

VALIDATE_SIGNIN_PREFS_REGISTRY(kRegisteredSigninPrefs);
VALIDATE_SIGNIN_PREFS_REGISTRY(kRegisteredMultipleAccountsSigninPrefs);

#undef VALIDATE_SIGNIN_PREFS_REGISTRY

bool IsValidValueForRegistry(base::span<const PrefDescriptor> prefs,
                             base::span<const std::string_view> parents,
                             std::string_view key,
                             const base::Value& value) {
  // Intermediate container dictionaries cannot be set as leaf values.
  if (value.is_dict()) {
    return false;
  }
  const PrefDescriptor* pref_def = FindPrefDescriptor(prefs, parents, key);
  if (!pref_def || pref_def->type != value.type()) {
    return false;
  }
  if (pref_def->is_timestamp && !base::ValueToTime(&value).has_value()) {
    return false;
  }
  return true;
}

}  // namespace

// static
base::span<const PrefDescriptor> SigninPrefsRegistry::GetAll(PassKey) {
  return kRegisteredSigninPrefs;
}

// static
const PrefDescriptor* SigninPrefsRegistry::Find(
    PassKey,
    base::span<const std::string_view> parents,
    std::string_view key) {
  return FindPrefDescriptor(kRegisteredSigninPrefs, parents, key);
}

// static
bool SigninPrefsRegistry::IsValidValue(
    PassKey,
    base::span<const std::string_view> parents,
    std::string_view key,
    const base::Value& value) {
  return IsValidValueForRegistry(kRegisteredSigninPrefs, parents, key, value);
}

// static
base::span<const PrefDescriptor> SigninPrefsRegistry::GetAllMultipleAccounts(
    PassKey) {
  return kRegisteredMultipleAccountsSigninPrefs;
}

// static
const PrefDescriptor* SigninPrefsRegistry::FindMultipleAccounts(
    PassKey,
    base::span<const std::string_view> parents,
    std::string_view key) {
  return FindPrefDescriptor(kRegisteredMultipleAccountsSigninPrefs, parents,
                            key);
}

// static
bool SigninPrefsRegistry::IsValidMultipleAccountsValue(
    PassKey,
    base::span<const std::string_view> parents,
    std::string_view key,
    const base::Value& value) {
  return IsValidValueForRegistry(kRegisteredMultipleAccountsSigninPrefs,
                                 parents, key, value);
}
