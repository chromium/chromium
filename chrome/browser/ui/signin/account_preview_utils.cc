// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/account_preview_utils.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_preview_heuristic.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync_device_info/device_info.h"
#include "ui/base/l10n/l10n_util.h"

namespace signin {

namespace {

std::optional<int> GetDeviceStringId(
    sync_pb::SyncEnums_DeviceFormFactor form_factor) {
  switch (form_factor) {
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE:
      return IDS_ACCOUNT_PREVIEW_DEVICE_PHONE;
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET:
      return IDS_ACCOUNT_PREVIEW_DEVICE_TABLET;
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP:
      return IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER;
    default:
      return std::nullopt;
  }
}

// Returns the string ID for `other_device_info.form_factor` if
// `data_type` is in `other_device_info.enabled_data_types`, or
// `std::nullopt` otherwise.
std::optional<int> GetDeviceStringIdForDataType(
    const PreferredDeviceInfo& other_device_info,
    syncer::DataType data_type) {
  if (!other_device_info.enabled_data_types.Has(data_type)) {
    return std::nullopt;
  }
  return GetDeviceStringId(other_device_info.form_factor);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
bool IsSupportedDeviceForExtensions(
    const PreferredDeviceInfo& other_device_info) {
  // Only allow using extensions data type with generic devices (no specific
  // device) or with Desktop.
  return !GetDeviceStringId(other_device_info.form_factor).has_value() ||
         other_device_info.form_factor ==
             sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP;
}
#endif

std::optional<std::string> GetPromoSubtitleForDataType(
    syncer::DataType data_type,
    const PreferredDeviceInfo& other_device_info) {
  std::optional<int> device_string_id =
      GetDeviceStringIdForDataType(other_device_info, data_type);

  auto format_promo = [&](int id_with_device, int id_without_device) {
    return device_string_id.has_value()
               ? l10n_util::GetStringFUTF8(
                     id_with_device,
                     l10n_util::GetStringUTF16(*device_string_id))
               : l10n_util::GetStringUTF8(id_without_device);
  };

  switch (data_type) {
    case syncer::PASSWORDS:
      return format_promo(
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS);
    case syncer::BOOKMARKS:
      return format_promo(
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_BOOKMARKS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_BOOKMARKS);
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return format_promo(
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_SAVED_INFO_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_SAVED_INFO);
    case syncer::READING_LIST:
      return format_promo(
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_READING_LIST_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_READING_LIST);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      if (!IsSupportedDeviceForExtensions(other_device_info)) {
        return std::nullopt;
      }
      return format_promo(
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_EXTENSIONS);
#endif
    default:
      return std::nullopt;
  }
}

std::optional<std::string> GetProfileMenuSubtitleForDataType(
    syncer::DataType data_type,
    const PreferredDeviceInfo& other_device_info,
    const std::u16string& email) {
  std::optional<int> device_string_id =
      GetDeviceStringIdForDataType(other_device_info, data_type);

  auto format_profile_menu = [&](int id_with_device, int id_without_device) {
    return device_string_id.has_value()
               ? l10n_util::GetStringFUTF8(
                     id_with_device,
                     l10n_util::GetStringUTF16(*device_string_id), email)
               : l10n_util::GetStringFUTF8(id_without_device, email);
  };

  switch (data_type) {
    case syncer::PASSWORDS:
      return format_profile_menu(
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_PASSWORDS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_PASSWORDS);
    case syncer::BOOKMARKS:
      return format_profile_menu(
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_BOOKMARKS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_BOOKMARKS);
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return format_profile_menu(
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_SAVED_INFO_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_SAVED_INFO);
    case syncer::READING_LIST:
      return format_profile_menu(
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_READING_LIST_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_READING_LIST);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      if (!IsSupportedDeviceForExtensions(other_device_info)) {
        return std::nullopt;
      }
      return format_profile_menu(
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_EXTENSIONS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_EXTENSIONS);
#endif
    default:
      return std::nullopt;
  }
}

std::optional<std::string> GetSettingsPromoSubtitleForDataType(
    syncer::DataType data_type,
    const PreferredDeviceInfo& other_device_info) {
  std::optional<int> device_string_id =
      GetDeviceStringIdForDataType(other_device_info, data_type);

  auto format_promo = [&](int id_with_device, int id_without_device) {
    return device_string_id.has_value()
               ? l10n_util::GetStringFUTF8(
                     id_with_device,
                     l10n_util::GetStringUTF16(*device_string_id))
               : l10n_util::GetStringUTF8(id_without_device);
  };

  switch (data_type) {
    case syncer::PASSWORDS:
      return format_promo(
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS);
    case syncer::BOOKMARKS:
      return format_promo(
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_BOOKMARKS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_BOOKMARKS);
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return format_promo(
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_SAVED_INFO_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_SAVED_INFO);
    case syncer::READING_LIST:
      return format_promo(
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_READING_LIST_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_READING_LIST);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      if (!IsSupportedDeviceForExtensions(other_device_info)) {
        return std::nullopt;
      }
      return format_promo(
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_EXTENSIONS);
#endif
    default:
      return std::nullopt;
  }
}

std::optional<std::string> GetHistoryPromoSubtitleForDataType(
    syncer::DataType data_type,
    const PreferredDeviceInfo& other_device_info,
    const std::u16string& email) {
  std::optional<int> device_string_id =
      GetDeviceStringIdForDataType(other_device_info, syncer::HISTORY);

  auto format_history_promo = [&](int id_with_device, int id_without_device) {
    return device_string_id.has_value()
               ? l10n_util::GetStringFUTF8(
                     id_with_device,
                     l10n_util::GetStringUTF16(*device_string_id), email)
               : l10n_util::GetStringFUTF8(id_without_device, email);
  };

  switch (data_type) {
    case syncer::PASSWORDS:
      return format_history_promo(
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_PASSWORDS);
    case syncer::BOOKMARKS:
      return format_history_promo(
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_BOOKMARKS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_BOOKMARKS);
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return format_history_promo(
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_SAVED_INFO_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_SAVED_INFO);
    case syncer::READING_LIST:
      return format_history_promo(
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_READING_LIST_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_READING_LIST);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      if (!IsSupportedDeviceForExtensions(other_device_info)) {
        return std::nullopt;
      }
      return format_history_promo(
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_EXTENSIONS);
#endif
    default:
      return std::nullopt;
  }
}

std::optional<std::string> GetRecentTabsPromoSubtitleForDataType(
    syncer::DataType data_type,
    const PreferredDeviceInfo& other_device_info) {
  std::optional<int> device_string_id =
      GetDeviceStringIdForDataType(other_device_info, syncer::SESSIONS);

  auto format_recent_tabs_promo = [&](int id_with_device,
                                      int id_without_device) {
    return device_string_id.has_value()
               ? l10n_util::GetStringFUTF8(
                     id_with_device,
                     l10n_util::GetStringUTF16(*device_string_id))
               : l10n_util::GetStringUTF8(id_without_device);
  };

  switch (data_type) {
    case syncer::PASSWORDS:
      return format_recent_tabs_promo(
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_PASSWORDS);
    case syncer::BOOKMARKS:
      return format_recent_tabs_promo(
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_BOOKMARKS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_BOOKMARKS);
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return format_recent_tabs_promo(
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_SAVED_INFO_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_SAVED_INFO);
    case syncer::READING_LIST:
      return format_recent_tabs_promo(
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_READING_LIST_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_READING_LIST);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      if (!IsSupportedDeviceForExtensions(other_device_info)) {
        return std::nullopt;
      }
      return format_recent_tabs_promo(
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_EXTENSIONS);
#endif
    default:
      return std::nullopt;
  }
}

std::optional<std::string> GetProfileSeparationSubtitleForDataType(
    syncer::DataType data_type,
    const PreferredDeviceInfo& other_device_info,
    const std::u16string& existing_account_given_name,
    const std::u16string& new_account_email) {
  std::optional<int> device_string_id =
      GetDeviceStringIdForDataType(other_device_info, data_type);

  auto format_separation = [&](int id_with_device, int id_without_device) {
    return device_string_id.has_value()
               ? l10n_util::GetStringFUTF8(
                     id_with_device, existing_account_given_name,
                     new_account_email,
                     l10n_util::GetStringUTF16(*device_string_id))
               : l10n_util::GetStringFUTF8(id_without_device,
                                           existing_account_given_name,
                                           new_account_email);
  };

  switch (data_type) {
    case syncer::PASSWORDS:
      return format_separation(
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS);
    case syncer::BOOKMARKS:
      return format_separation(
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_BOOKMARKS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_BOOKMARKS);
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return format_separation(
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_SAVED_INFO_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_SAVED_INFO);
    case syncer::READING_LIST:
      return format_separation(
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_READING_LIST_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_READING_LIST);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      if (!IsSupportedDeviceForExtensions(other_device_info)) {
        return std::nullopt;
      }
      return format_separation(
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_EXTENSIONS_WITH_DEVICE,
          IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_EXTENSIONS);
#endif
    default:
      return std::nullopt;
  }
}

std::optional<std::u16string> FormatAccountSwitchingDataTypeCount(
    syncer::DataType data_type,
    size_t count) {
  if (count == 0) {
    return std::nullopt;
  }

  const int clamped_count = base::saturated_cast<int>(count);
  switch (data_type) {
    case syncer::PASSWORDS:
      return l10n_util::GetPluralStringFUTF16(
          IDS_ACCOUNT_SWITCHING_BUBBLE_PASSWORDS_COUNT, clamped_count);
    case syncer::BOOKMARKS:
      return l10n_util::GetPluralStringFUTF16(IDS_BOOKMARKS_COUNT,
                                              clamped_count);
    case syncer::AUTOFILL:
      return l10n_util::GetPluralStringFUTF16(
          IDS_ACCOUNT_SWITCHING_BUBBLE_AUTOFILL_COUNT, clamped_count);
    case syncer::AUTOFILL_WALLET_METADATA:
      return l10n_util::GetPluralStringFUTF16(
          IDS_DEL_AUTOFILL_COUNTER_PAYMENT_METHODS, clamped_count);
    case syncer::READING_LIST:
      return l10n_util::GetPluralStringFUTF16(
          IDS_ACCOUNT_SWITCHING_BUBBLE_READING_LIST_COUNT, clamped_count);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      return l10n_util::GetPluralStringFUTF16(IDS_EXTENSIONS_COUNT,
                                              clamped_count);
#endif
    default:
      return std::nullopt;
  }
}

}  // namespace

std::optional<std::string> GetAccountPreviewPromoSubtitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  for (const auto& preferred_data_type : preference.preferred_data_types) {
    if (auto subtitle = GetPromoSubtitleForDataType(
            preferred_data_type.data_type, preference.other_device_info)) {
      return subtitle;
    }
  }

  return std::nullopt;
}

std::optional<std::string> GetAccountPreviewProfileMenuSubtitle(
    std::string_view email,
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  std::u16string email_u16 = base::UTF8ToUTF16(email);

  for (const auto& preferred_data_type : preference.preferred_data_types) {
    if (auto subtitle = GetProfileMenuSubtitleForDataType(
            preferred_data_type.data_type, preference.other_device_info,
            email_u16)) {
      return subtitle;
    }
  }

  return std::nullopt;
}

std::optional<std::string> GetAccountPreviewSettingsPromoSubtitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  for (const auto& preferred_data_type : preference.preferred_data_types) {
    if (auto subtitle = GetSettingsPromoSubtitleForDataType(
            preferred_data_type.data_type, preference.other_device_info)) {
      return subtitle;
    }
  }

  return std::nullopt;
}

std::string GetAccountPreviewHistorySignedInPromoSubtitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  std::optional<int> device_string_id = GetDeviceStringIdForDataType(
      preference.other_device_info, syncer::HISTORY);
  return device_string_id.has_value()
             ? l10n_util::GetStringFUTF8(
                   IDS_ACCOUNT_PREVIEW_HISTORY_SIGNED_IN_HISTORY_SYNC_PROMO_SUBTITLE_WITH_DEVICE,
                   l10n_util::GetStringUTF16(*device_string_id))
             : l10n_util::GetStringUTF8(
                   IDS_ACCOUNT_PREVIEW_HISTORY_SIGNED_IN_HISTORY_SYNC_PROMO_SUBTITLE);
}

std::optional<std::string> GetAccountPreviewHistoryPromoSubtitle(
    std::string_view email,
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  std::u16string email_u16 = base::UTF8ToUTF16(email);

  for (const auto& preferred_data_type : preference.preferred_data_types) {
    if (auto subtitle = GetHistoryPromoSubtitleForDataType(
            preferred_data_type.data_type, preference.other_device_info,
            email_u16)) {
      return subtitle;
    }
  }

  return std::nullopt;
}

std::string GetAccountPreviewRecentTabsSignedInPromoSubtitle(
    std::string_view email,
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  std::u16string email_u16 = base::UTF8ToUTF16(email);
  std::optional<int> device_string_id = GetDeviceStringIdForDataType(
      preference.other_device_info, syncer::SESSIONS);
  return device_string_id.has_value()
             ? l10n_util::GetStringFUTF8(
                   IDS_ACCOUNT_PREVIEW_RECENT_TABS_SIGNED_IN_PROMO_SUBTITLE_WITH_DEVICE,
                   l10n_util::GetStringUTF16(*device_string_id), email_u16)
             : l10n_util::GetStringFUTF8(
                   IDS_ACCOUNT_PREVIEW_RECENT_TABS_SIGNED_IN_PROMO_SUBTITLE,
                   email_u16);
}

std::optional<std::string> GetAccountPreviewRecentTabsPromoSubtitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  for (const auto& preferred_data_type : preference.preferred_data_types) {
    if (auto subtitle = GetRecentTabsPromoSubtitleForDataType(
            preferred_data_type.data_type, preference.other_device_info)) {
      return subtitle;
    }
  }

  return std::nullopt;
}

std::optional<std::string> GetAccountPreviewProfileSeparationSubtitle(
    std::string_view existing_account_given_name,
    std::string_view new_account_email,
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  std::u16string existing_user = base::UTF8ToUTF16(existing_account_given_name);
  std::u16string new_user_email_u16 = base::UTF8ToUTF16(new_account_email);

  for (const auto& preferred_data_type : preference.preferred_data_types) {
    if (auto subtitle = GetProfileSeparationSubtitleForDataType(
            preferred_data_type.data_type, preference.other_device_info,
            existing_user, new_user_email_u16)) {
      return subtitle;
    }
  }

  return std::nullopt;
}

std::u16string GetAccountPreviewBookmarkManagerPromoTitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  std::optional<int> device_string_id = GetDeviceStringIdForDataType(
      preference.other_device_info, syncer::BOOKMARKS);
  return device_string_id.has_value()
             ? l10n_util::GetStringFUTF16(
                   IDS_BOOKMARK_MANAGER_SIGNIN_PROMO_TITLE_WITH_DEVICE,
                   l10n_util::GetStringUTF16(*device_string_id))
             : l10n_util::GetStringUTF16(
                   IDS_BOOKMARK_MANAGER_SIGNIN_PROMO_TITLE);
}

std::u16string GetAccountPreviewPasswordManagerPromoTitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  std::optional<int> device_string_id = GetDeviceStringIdForDataType(
      preference.other_device_info, syncer::PASSWORDS);
  return device_string_id.has_value()
             ? l10n_util::GetStringFUTF16(
                   IDS_PASSWORD_MANAGER_UI_SIGNIN_PROMO_CARD_TITLE_WITH_DEVICE,
                   l10n_util::GetStringUTF16(*device_string_id))
             : l10n_util::GetStringUTF16(
                   IDS_PASSWORD_MANAGER_UI_SIGNIN_PROMO_CARD_TITLE);
}

std::u16string GetAccountPreviewAccountSwitchingBubbleTitle(
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  const bool is_new_profile_arm =
      switches::IsAccountPreviewSwitchingAccountNewProfileArm();
  int message_id = 0;
  switch (preference.other_device_info.form_factor) {
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE:
      message_id = is_new_profile_arm
                       ? IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_PHONE
                       : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_PHONE;
      break;
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET:
      message_id = is_new_profile_arm
                       ? IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_TABLET
                       : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_TABLET;
      break;
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP:
      message_id = is_new_profile_arm
                       ? IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_COMPUTER
                       : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_COMPUTER;
      break;
    default:
      message_id =
          is_new_profile_arm
              ? IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_OTHER_DEVICE
              : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_OTHER_DEVICE;
      break;
  }
  return l10n_util::GetStringUTF16(message_id);
}

std::u16string GetAccountPreviewAccountSwitchingBubbleBody(
    const AccountPreviewDataService::AccountPreviewPreference& preference) {
  const bool is_new_profile_arm =
      switches::IsAccountPreviewSwitchingAccountNewProfileArm();
  int message_id = 0;
  switch (preference.other_device_info.form_factor) {
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE:
      message_id = is_new_profile_arm
                       ? IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_PHONE
                       : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_PHONE;
      break;
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET:
      message_id = is_new_profile_arm
                       ? IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_TABLET
                       : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_TABLET;
      break;
    case sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP:
      message_id = is_new_profile_arm
                       ? IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_COMPUTER
                       : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_COMPUTER;
      break;
    default:
      message_id =
          is_new_profile_arm
              ? IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_OTHER_DEVICE
              : IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_OTHER_DEVICE;
      break;
  }
  return l10n_util::GetStringUTF16(message_id);
}

std::optional<std::u16string> GetAccountPreviewAccountSwitchingCountsSummary(
    const AccountPreviewDataService::AccountPreviewPreference& preference,
    const absl::flat_hash_map<syncer::DataType, size_t>& counts) {
  constexpr size_t kMaxDisplayedCountItems = 2;
  std::vector<std::u16string> items;
  items.reserve(kMaxDisplayedCountItems);
  syncer::DataTypeSet seen_types;

  auto try_add_type = [&](syncer::DataType data_type) {
    if (items.size() >= kMaxDisplayedCountItems || seen_types.Has(data_type)) {
      return;
    }
    auto it = counts.find(data_type);
    if (it == counts.end() || it->second == 0) {
      return;
    }
    if (std::optional<std::u16string> formatted =
            FormatAccountSwitchingDataTypeCount(data_type, it->second);
        formatted.has_value()) {
      seen_types.Put(data_type);
      items.push_back(std::move(*formatted));
    }
  };

  for (const auto& preferred_data_type : preference.preferred_data_types) {
    try_add_type(preferred_data_type.data_type);
    if (items.size() >= kMaxDisplayedCountItems) {
      break;
    }
  }

  // Fill any remaining slots reusing the heuristic's exact default data type
  // priority order.
  if (items.size() < kMaxDisplayedCountItems) {
    for (syncer::DataType data_type : GetPreferredDataTypePriorityOrder()) {
      try_add_type(data_type);
      if (items.size() >= kMaxDisplayedCountItems) {
        break;
      }
    }
  }

  if (items.empty()) {
    return std::nullopt;
  }
  if (items.size() == 1) {
    return std::move(items[0]);
  }
  return l10n_util::GetStringFUTF16(IDS_ACCOUNT_SWITCHING_BUBBLE_COUNTS_SUMMARY,
                                    items[0], items[1]);
}

std::u16string GetAccountSwitchingProfileMenuButtonLabel(
    std::string_view email) {
  return l10n_util::GetStringFUTF16(
      IDS_PROFILE_MENU_SWITCH_ACCOUNT_BUTTON_LABEL, base::UTF8ToUTF16(email));
}

std::u16string GetAccountSwitchingSwitchBackConfirmationDialogBody(
    std::string_view current_account_email,
    std::optional<syncer::DeviceInfo::FormFactor> remote_device_form_factor) {
  int message_id =
      IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_OTHER_DEVICES;
  if (remote_device_form_factor.has_value()) {
    switch (*remote_device_form_factor) {
      case syncer::DeviceInfo::FormFactor::kPhone:
        message_id =
            IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_PHONE;
        break;
      case syncer::DeviceInfo::FormFactor::kTablet:
        message_id =
            IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_TABLET;
        break;
      case syncer::DeviceInfo::FormFactor::kDesktop:
        message_id =
            IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_COMPUTER;
        break;
      case syncer::DeviceInfo::FormFactor::kUnknown:
      case syncer::DeviceInfo::FormFactor::kAutomotive:
      case syncer::DeviceInfo::FormFactor::kWearable:
      case syncer::DeviceInfo::FormFactor::kTv:
        message_id =
            IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_OTHER_DEVICE;
        break;
    }
  }
  return l10n_util::GetStringFUTF16(message_id,
                                    base::UTF8ToUTF16(current_account_email));
}

}  // namespace signin
