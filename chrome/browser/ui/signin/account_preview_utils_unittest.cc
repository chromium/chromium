// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/account_preview_utils.h"

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>

#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync_device_info/device_info.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/base/l10n/l10n_util.h"

namespace signin {

namespace {

int GetExpectedPromoMessageId(syncer::DataType data_type, bool with_device) {
  switch (data_type) {
    case syncer::PASSWORDS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS;
    case syncer::BOOKMARKS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_BOOKMARKS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_BOOKMARKS;
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_SAVED_INFO_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_SAVED_INFO;
    case syncer::READING_LIST:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_READING_LIST_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_READING_LIST;
    default:
      NOTREACHED();
  }
}

int GetExpectedProfileMenuMessageId(syncer::DataType data_type,
                                    bool with_device) {
  switch (data_type) {
    case syncer::PASSWORDS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_PASSWORDS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_PASSWORDS;
    case syncer::BOOKMARKS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_BOOKMARKS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_BOOKMARKS;
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_SAVED_INFO_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_SAVED_INFO;
    case syncer::READING_LIST:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_READING_LIST_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_READING_LIST;
    default:
      NOTREACHED();
  }
}

int GetExpectedHistoryPromoMessageId(syncer::DataType data_type,
                                     bool with_device) {
  switch (data_type) {
    case syncer::PASSWORDS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_PASSWORDS;
    case syncer::BOOKMARKS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_BOOKMARKS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_BOOKMARKS;
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_SAVED_INFO_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_SAVED_INFO;
    case syncer::READING_LIST:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_READING_LIST_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_READING_LIST;
    default:
      NOTREACHED();
  }
}

int GetExpectedRecentTabsPromoMessageId(syncer::DataType data_type,
                                        bool with_device) {
  switch (data_type) {
    case syncer::PASSWORDS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_PASSWORDS;
    case syncer::BOOKMARKS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_BOOKMARKS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_BOOKMARKS;
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_SAVED_INFO_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_SAVED_INFO;
    case syncer::READING_LIST:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_READING_LIST_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_READING_LIST;
    default:
      NOTREACHED();
  }
}

int GetExpectedProfileSeparationMessageId(syncer::DataType data_type,
                                          bool with_device) {
  switch (data_type) {
    case syncer::PASSWORDS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS;
    case syncer::BOOKMARKS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_BOOKMARKS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_BOOKMARKS;
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_SAVED_INFO_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_SAVED_INFO;
    case syncer::READING_LIST:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_READING_LIST_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_READING_LIST;
    default:
      NOTREACHED();
  }
}

int GetExpectedSettingsPromoMessageId(syncer::DataType data_type,
                                      bool with_device) {
  switch (data_type) {
    case syncer::PASSWORDS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS;
    case syncer::BOOKMARKS:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_BOOKMARKS_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_BOOKMARKS;
    case syncer::AUTOFILL:
    case syncer::AUTOFILL_WALLET_METADATA:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_SAVED_INFO_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_SAVED_INFO;
    case syncer::READING_LIST:
      return with_device
                 ? IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_READING_LIST_WITH_DEVICE
                 : IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_READING_LIST;
    default:
      NOTREACHED();
  }
}

std::string ParamToTestName(
    const testing::TestParamInfo<std::tuple<syncer::DataType, bool>>& info) {
  auto [data_type, with_device] = info.param;
  std::string name =
      base::StrCat({syncer::DataTypeToDebugString(data_type), "_",
                    with_device ? "WithDevice" : "WithoutDevice"});
  std::ranges::replace(name, ' ', '_');
  return name;
}

}  // namespace

TEST(AccountPreviewUtilsTest, EmptyPreferenceReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), std::nullopt);
}

class AccountPreviewUtilsPromoParamTest
    : public testing::TestWithParam<
          std::tuple<syncer::DataType /*data_type*/, bool /*with_device*/>> {};

TEST_P(AccountPreviewUtilsPromoParamTest, Subtitle) {
  const auto& [data_type, with_device] = GetParam();
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back({data_type, SyncDataQuartile::kAboveQ3});
  if (with_device) {
    pref.other_device_info = PreferredDeviceInfo{
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
        .enabled_data_types = {data_type},
    };
    std::u16string device_str =
        l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
    EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref),
              l10n_util::GetStringFUTF8(
                  GetExpectedPromoMessageId(data_type, /*with_device=*/true),
                  device_str));
  } else {
    EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref),
              l10n_util::GetStringUTF8(
                  GetExpectedPromoMessageId(data_type, /*with_device=*/false)));
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountPreviewUtilsPromoParamTest,
    testing::Combine(testing::Values(syncer::PASSWORDS,
                                     syncer::BOOKMARKS,
                                     syncer::AUTOFILL,
                                     syncer::AUTOFILL_WALLET_METADATA,
                                     syncer::READING_LIST),
                     /*with_device=*/testing::Bool()),
    ParamToTestName);

TEST(AccountPreviewUtilsTest, PreferenceWithExtensionsAndDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::EXTENSIONS},
  };

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE, device_str);

  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), expected);
#else
  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest, PreferenceWithExtensionsAndNonDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::PASSWORDS},
  };

  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE, device_str);

  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest, PreferenceWithExtensionsWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected =
      l10n_util::GetStringUTF8(IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_EXTENSIONS);
  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), expected);
#else
  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest,
     PreferenceWithExtensionsWithoutDeviceFollowedBySupportedType) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected =
      l10n_util::GetStringUTF8(IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_EXTENSIONS);
#else
  std::string expected =
      l10n_util::GetStringUTF8(IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS);
#endif

  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest,
     PreferenceWithExtensionsAndDesktopDeviceFollowedBySupportedType) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::EXTENSIONS, syncer::PASSWORDS},
  };

  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE, device_str);
#else
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE, device_str);
#endif

  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest, UnsupportedDataTypeReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::HISTORY, SyncDataQuartile::kAboveQ3});

  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), std::nullopt);
}

TEST(AccountPreviewUtilsTest,
     UnsupportedDataTypeFollowedBySupportedDataTypePicksFirstSupported) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::HISTORY, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});

  std::string expected =
      l10n_util::GetStringUTF8(IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS);

  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest, ProfileMenuEmptyPreferenceReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com",
                                                 pref),
            std::nullopt);
}

class AccountPreviewUtilsProfileMenuParamTest
    : public testing::TestWithParam<
          std::tuple<syncer::DataType /*data_type*/, bool /*with_device*/>> {};

TEST_P(AccountPreviewUtilsProfileMenuParamTest, Subtitle) {
  const auto& [data_type, with_device] = GetParam();
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back({data_type, SyncDataQuartile::kAboveQ3});
  if (with_device) {
    pref.other_device_info = PreferredDeviceInfo{
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
        .enabled_data_types = {data_type},
    };
    std::u16string device_str =
        l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
    EXPECT_EQ(GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com",
                                                   pref),
              l10n_util::GetStringFUTF8(
                  GetExpectedProfileMenuMessageId(data_type,
                                                  /*with_device=*/true),
                  device_str, u"elisa.g.beckett@gmail.com"));
  } else {
    EXPECT_EQ(GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com",
                                                   pref),
              l10n_util::GetStringFUTF8(
                  GetExpectedProfileMenuMessageId(data_type,
                                                  /*with_device=*/false),
                  u"elisa.g.beckett@gmail.com"));
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountPreviewUtilsProfileMenuParamTest,
    testing::Combine(testing::Values(syncer::PASSWORDS,
                                     syncer::BOOKMARKS,
                                     syncer::AUTOFILL,
                                     syncer::AUTOFILL_WALLET_METADATA,
                                     syncer::READING_LIST),
                     /*with_device=*/testing::Bool()),
    ParamToTestName);

TEST(AccountPreviewUtilsTest,
     ProfileMenuPreferenceWithExtensionsAndDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::EXTENSIONS},
  };

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_EXTENSIONS_WITH_DEVICE,
      device_str, u"elisa.g.beckett@gmail.com");

  EXPECT_EQ(GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com",
                                                 pref),
            expected);
#else
  EXPECT_EQ(GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com",
                                                 pref),
            std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest,
     ProfileMenuPreferenceWithExtensionsWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_EXTENSIONS,
      u"elisa.g.beckett@gmail.com");
  EXPECT_EQ(GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com",
                                                 pref),
            expected);
#else
  EXPECT_EQ(GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com",
                                                 pref),
            std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest, SettingsPromoEmptyPreferenceReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), std::nullopt);
}

class AccountPreviewUtilsSettingsPromoParamTest
    : public testing::TestWithParam<
          std::tuple<syncer::DataType /*data_type*/, bool /*with_device*/>> {};

TEST_P(AccountPreviewUtilsSettingsPromoParamTest, Subtitle) {
  const auto& [data_type, with_device] = GetParam();
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back({data_type, SyncDataQuartile::kAboveQ3});
  if (with_device) {
    pref.other_device_info = PreferredDeviceInfo{
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
        .enabled_data_types = {data_type},
    };
    std::u16string device_str =
        l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
    EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref),
              l10n_util::GetStringFUTF8(GetExpectedSettingsPromoMessageId(
                                            data_type, /*with_device=*/true),
                                        device_str));
  } else {
    EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref),
              l10n_util::GetStringUTF8(GetExpectedSettingsPromoMessageId(
                  data_type, /*with_device=*/false)));
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountPreviewUtilsSettingsPromoParamTest,
    testing::Combine(testing::Values(syncer::PASSWORDS,
                                     syncer::BOOKMARKS,
                                     syncer::AUTOFILL,
                                     syncer::AUTOFILL_WALLET_METADATA,
                                     syncer::READING_LIST),
                     /*with_device=*/testing::Bool()),
    ParamToTestName);

TEST(AccountPreviewUtilsTest,
     SettingsPreferenceWithExtensionsAndDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::EXTENSIONS},
  };

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE,
      device_str);

  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), expected);
#else
  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest,
     SettingsPreferenceWithExtensionsAndNonDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::PASSWORDS},
  };

  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
      device_str);

  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest, SettingsPreferenceWithExtensionsWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringUTF8(
      IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_EXTENSIONS);
  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), expected);
#else
  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest,
     SettingsPreferenceWithExtensionsWithoutDeviceFollowedBySupportedType) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringUTF8(
      IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_EXTENSIONS);
#else
  std::string expected = l10n_util::GetStringUTF8(
      IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS);
#endif

  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest,
     SettingsPreferenceWithExtensionsAndDesktopDeviceFollowedBySupportedType) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::EXTENSIONS, syncer::PASSWORDS},
  };

  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE,
      device_str);
#else
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
      device_str);
#endif

  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest, SettingsUnsupportedDataTypeReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::HISTORY, SyncDataQuartile::kAboveQ3});

  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), std::nullopt);
}

TEST(
    AccountPreviewUtilsTest,
    SettingsUnsupportedDataTypeFollowedBySupportedDataTypePicksFirstSupported) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::HISTORY, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});

  std::string expected = l10n_util::GetStringUTF8(
      IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS);

  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest, HistorySignedInPromoWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(
      GetAccountPreviewHistorySignedInPromoSubtitle(pref),
      l10n_util::GetStringUTF8(
          IDS_ACCOUNT_PREVIEW_HISTORY_SIGNED_IN_HISTORY_SYNC_PROMO_SUBTITLE));
}

TEST(AccountPreviewUtilsTest, HistorySignedInPromoWithPhoneDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::HISTORY},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
  EXPECT_EQ(
      GetAccountPreviewHistorySignedInPromoSubtitle(pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_HISTORY_SIGNED_IN_HISTORY_SYNC_PROMO_SUBTITLE_WITH_DEVICE,
          device_str));
}

TEST(AccountPreviewUtilsTest, HistorySignedInPromoWithTabletDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET,
      .enabled_data_types = {syncer::HISTORY},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_TABLET);
  EXPECT_EQ(
      GetAccountPreviewHistorySignedInPromoSubtitle(pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_HISTORY_SIGNED_IN_HISTORY_SYNC_PROMO_SUBTITLE_WITH_DEVICE,
          device_str));
}

TEST(AccountPreviewUtilsTest, HistorySignedInPromoWithDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::HISTORY},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  EXPECT_EQ(
      GetAccountPreviewHistorySignedInPromoSubtitle(pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_HISTORY_SIGNED_IN_HISTORY_SYNC_PROMO_SUBTITLE_WITH_DEVICE,
          device_str));
}

TEST(AccountPreviewUtilsTest, HistoryPromoEmptyPreferenceReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(
      GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com", pref),
      std::nullopt);
}

class AccountPreviewUtilsHistoryPromoParamTest
    : public testing::TestWithParam<
          std::tuple<syncer::DataType /*data_type*/, bool /*with_device*/>> {};

TEST_P(AccountPreviewUtilsHistoryPromoParamTest, Subtitle) {
  const auto& [data_type, with_device] = GetParam();
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back({data_type, SyncDataQuartile::kAboveQ3});
  if (with_device) {
    pref.other_device_info = PreferredDeviceInfo{
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
        .enabled_data_types = {syncer::HISTORY},
    };
    std::u16string device_str =
        l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
    EXPECT_EQ(GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com",
                                                    pref),
              l10n_util::GetStringFUTF8(
                  GetExpectedHistoryPromoMessageId(data_type,
                                                   /*with_device=*/true),
                  device_str, u"elisa.g.beckett@gmail.com"));
  } else {
    EXPECT_EQ(GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com",
                                                    pref),
              l10n_util::GetStringFUTF8(
                  GetExpectedHistoryPromoMessageId(data_type,
                                                   /*with_device=*/false),
                  u"elisa.g.beckett@gmail.com"));
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountPreviewUtilsHistoryPromoParamTest,
    testing::Combine(testing::Values(syncer::PASSWORDS,
                                     syncer::BOOKMARKS,
                                     syncer::AUTOFILL,
                                     syncer::AUTOFILL_WALLET_METADATA,
                                     syncer::READING_LIST),
                     /*with_device=*/testing::Bool()),
    ParamToTestName);

TEST(AccountPreviewUtilsTest,
     HistoryPromoPreferenceWithExtensionsAndDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::HISTORY},
  };

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE,
      device_str, u"elisa.g.beckett@gmail.com");

  EXPECT_EQ(
      GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com", pref),
      expected);
#else
  EXPECT_EQ(
      GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com", pref),
      std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest,
     HistoryPromoPreferenceWithExtensionsAndNonDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::HISTORY},
  };

  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
      device_str, u"elisa.g.beckett@gmail.com");

  EXPECT_EQ(
      GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com", pref),
      expected);
}

TEST(AccountPreviewUtilsTest,
     HistoryPromoPreferenceWithExtensionsWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_EXTENSIONS,
      u"elisa.g.beckett@gmail.com");
  EXPECT_EQ(
      GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com", pref),
      expected);
#else
  EXPECT_EQ(
      GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com", pref),
      std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest, RecentTabsSignedInPromoWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(GetAccountPreviewRecentTabsSignedInPromoSubtitle(
                "elisa.g.beckett@gmail.com", pref),
            l10n_util::GetStringFUTF8(
                IDS_ACCOUNT_PREVIEW_RECENT_TABS_SIGNED_IN_PROMO_SUBTITLE,
                u"elisa.g.beckett@gmail.com"));
}

TEST(AccountPreviewUtilsTest, RecentTabsSignedInPromoWithPhoneDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::SESSIONS},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
  EXPECT_EQ(
      GetAccountPreviewRecentTabsSignedInPromoSubtitle(
          "elisa.g.beckett@gmail.com", pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_SIGNED_IN_PROMO_SUBTITLE_WITH_DEVICE,
          device_str, u"elisa.g.beckett@gmail.com"));
}

TEST(AccountPreviewUtilsTest, RecentTabsSignedInPromoWithTabletDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET,
      .enabled_data_types = {syncer::SESSIONS},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_TABLET);
  EXPECT_EQ(
      GetAccountPreviewRecentTabsSignedInPromoSubtitle(
          "elisa.g.beckett@gmail.com", pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_SIGNED_IN_PROMO_SUBTITLE_WITH_DEVICE,
          device_str, u"elisa.g.beckett@gmail.com"));
}

TEST(AccountPreviewUtilsTest, RecentTabsSignedInPromoWithDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::SESSIONS},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  EXPECT_EQ(
      GetAccountPreviewRecentTabsSignedInPromoSubtitle(
          "elisa.g.beckett@gmail.com", pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_RECENT_TABS_SIGNED_IN_PROMO_SUBTITLE_WITH_DEVICE,
          device_str, u"elisa.g.beckett@gmail.com"));
}

TEST(AccountPreviewUtilsTest, RecentTabsPromoEmptyPreferenceReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref), std::nullopt);
}

class AccountPreviewUtilsRecentTabsPromoParamTest
    : public testing::TestWithParam<
          std::tuple<syncer::DataType /*data_type*/, bool /*with_device*/>> {};

TEST_P(AccountPreviewUtilsRecentTabsPromoParamTest, Subtitle) {
  const auto& [data_type, with_device] = GetParam();
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back({data_type, SyncDataQuartile::kAboveQ3});
  if (with_device) {
    pref.other_device_info = PreferredDeviceInfo{
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
        .enabled_data_types = {syncer::SESSIONS},
    };
    std::u16string device_str =
        l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
    EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref),
              l10n_util::GetStringFUTF8(
                  GetExpectedRecentTabsPromoMessageId(data_type,
                                                      /*with_device=*/true),
                  device_str));
  } else {
    EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref),
              l10n_util::GetStringUTF8(GetExpectedRecentTabsPromoMessageId(
                  data_type, /*with_device=*/false)));
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountPreviewUtilsRecentTabsPromoParamTest,
    testing::Combine(testing::Values(syncer::PASSWORDS,
                                     syncer::BOOKMARKS,
                                     syncer::AUTOFILL,
                                     syncer::AUTOFILL_WALLET_METADATA,
                                     syncer::READING_LIST),
                     /*with_device=*/testing::Bool()),
    ParamToTestName);

TEST(AccountPreviewUtilsTest,
     RecentTabsPromoPreferenceWithExtensionsAndDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::SESSIONS},
  };

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_EXTENSIONS_WITH_DEVICE,
      device_str);

  EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref), expected);
#else
  EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref), std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest,
     RecentTabsPromoPreferenceWithExtensionsAndNonDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::SESSIONS},
  };

  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
      device_str);

  EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref), expected);
}

TEST(AccountPreviewUtilsTest,
     RecentTabsPromoPreferenceWithExtensionsWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringUTF8(
      IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_EXTENSIONS);
  EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref), expected);
#else
  EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref), std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest, ProfileSeparationEmptyPreferenceReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            std::nullopt);
}

class AccountPreviewUtilsProfileSeparationParamTest
    : public testing::TestWithParam<
          std::tuple<syncer::DataType /*data_type*/, bool /*with_device*/>> {};

TEST_P(AccountPreviewUtilsProfileSeparationParamTest, Subtitle) {
  const auto& [data_type, with_device] = GetParam();
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back({data_type, SyncDataQuartile::kAboveQ3});
  if (with_device) {
    pref.other_device_info = PreferredDeviceInfo{
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
        .enabled_data_types = {data_type},
    };
    std::u16string device_str =
        l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
    EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                  "Elisa", "bob.beckett@gmail.com", pref),
              l10n_util::GetStringFUTF8(
                  GetExpectedProfileSeparationMessageId(data_type,
                                                        /*with_device=*/true),
                  u"Elisa", u"bob.beckett@gmail.com", device_str));
  } else {
    EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                  "Elisa", "bob.beckett@gmail.com", pref),
              l10n_util::GetStringFUTF8(
                  GetExpectedProfileSeparationMessageId(data_type,
                                                        /*with_device=*/false),
                  u"Elisa", u"bob.beckett@gmail.com"));
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountPreviewUtilsProfileSeparationParamTest,
    testing::Combine(testing::Values(syncer::PASSWORDS,
                                     syncer::BOOKMARKS,
                                     syncer::AUTOFILL,
                                     syncer::AUTOFILL_WALLET_METADATA,
                                     syncer::READING_LIST),
                     /*with_device=*/testing::Bool()),
    ParamToTestName);

TEST(AccountPreviewUtilsTest, ProfileSeparationWithExtensionsAndDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::EXTENSIONS},
  };

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_EXTENSIONS_WITH_DEVICE,
      u"Elisa", u"bob.beckett@gmail.com", device_str);

  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            expected);
#else
  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest,
     ProfileSeparationWithExtensionsAndNonDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::PASSWORDS},
  };

  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS_WITH_DEVICE,
      u"Elisa", u"bob.beckett@gmail.com", device_str);

  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            expected);
}

TEST(AccountPreviewUtilsTest, ProfileSeparationWithExtensionsWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_EXTENSIONS, u"Elisa",
      u"bob.beckett@gmail.com");
  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            expected);
#else
  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            std::nullopt);
#endif
}

TEST(AccountPreviewUtilsTest,
     ProfileSeparationWithExtensionsWithoutDeviceFollowedBySupportedType) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_EXTENSIONS, u"Elisa",
      u"bob.beckett@gmail.com");
#else
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS, u"Elisa",
      u"bob.beckett@gmail.com");
#endif

  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            expected);
}

TEST(
    AccountPreviewUtilsTest,
    ProfileSeparationPreferenceWithExtensionsAndDesktopDeviceFollowedBySupportedType) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::EXTENSIONS, syncer::PASSWORDS},
  };

  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_EXTENSIONS_WITH_DEVICE,
      u"Elisa", u"bob.beckett@gmail.com", device_str);
#else
  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS_WITH_DEVICE,
      u"Elisa", u"bob.beckett@gmail.com", device_str);
#endif

  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            expected);
}

TEST(AccountPreviewUtilsTest,
     ProfileSeparationUnsupportedDataTypeReturnsNullopt) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::HISTORY, SyncDataQuartile::kAboveQ3});

  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            std::nullopt);
}

TEST(
    AccountPreviewUtilsTest,
    ProfileSeparationUnsupportedDataTypeFollowedBySupportedDataTypePicksFirstSupported) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::HISTORY, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});

  std::string expected = l10n_util::GetStringFUTF8(
      IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS, u"Elisa",
      u"bob.beckett@gmail.com");

  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            expected);
}

TEST(AccountPreviewUtilsTest, PasswordManagerPromoTitleWithoutDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  EXPECT_EQ(GetAccountPreviewPasswordManagerPromoTitle(pref),
            l10n_util::GetStringUTF16(
                IDS_PASSWORD_MANAGER_UI_SIGNIN_PROMO_CARD_TITLE));
}

TEST(AccountPreviewUtilsTest, PasswordManagerPromoTitleWithPhoneDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::PASSWORDS},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE);
  EXPECT_EQ(GetAccountPreviewPasswordManagerPromoTitle(pref),
            l10n_util::GetStringFUTF16(
                IDS_PASSWORD_MANAGER_UI_SIGNIN_PROMO_CARD_TITLE_WITH_DEVICE,
                device_str));
}

TEST(AccountPreviewUtilsTest, PasswordManagerPromoTitleWithTabletDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET,
      .enabled_data_types = {syncer::PASSWORDS},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_TABLET);
  EXPECT_EQ(GetAccountPreviewPasswordManagerPromoTitle(pref),
            l10n_util::GetStringFUTF16(
                IDS_PASSWORD_MANAGER_UI_SIGNIN_PROMO_CARD_TITLE_WITH_DEVICE,
                device_str));
}

TEST(AccountPreviewUtilsTest, PasswordManagerPromoTitleWithDesktopDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::PASSWORDS},
  };
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  EXPECT_EQ(GetAccountPreviewPasswordManagerPromoTitle(pref),
            l10n_util::GetStringFUTF16(
                IDS_PASSWORD_MANAGER_UI_SIGNIN_PROMO_CARD_TITLE_WITH_DEVICE,
                device_str));
}

TEST(AccountPreviewUtilsTest,
     FallsBackToGenericDeviceWhenDataTypeNotInOtherDeviceEnabledTypes) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::BOOKMARKS, SyncDataQuartile::kAboveQ3});
  // Phone has BOOKMARKS enabled, but PASSWORDS, HISTORY, and SESSIONS disabled.
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .enabled_data_types = {syncer::BOOKMARKS},
  };

  // Data-type promos keep the preferred type (PASSWORDS) and generalize the
  // device rather than using "from your phone" or skipping to BOOKMARKS.
  EXPECT_EQ(
      GetAccountPreviewPromoSubtitle(pref),
      l10n_util::GetStringUTF8(IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS));
  EXPECT_EQ(
      GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com", pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_PASSWORDS,
          u"elisa.g.beckett@gmail.com"));
  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref),
            l10n_util::GetStringUTF8(
                IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_PASSWORDS));
  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            l10n_util::GetStringFUTF8(
                IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_PASSWORDS,
                u"Elisa", u"bob.beckett@gmail.com"));

  // History promos require HISTORY in other_device_info.enabled_data_types.
  EXPECT_EQ(
      GetAccountPreviewHistorySignedInPromoSubtitle(pref),
      l10n_util::GetStringUTF8(
          IDS_ACCOUNT_PREVIEW_HISTORY_SIGNED_IN_HISTORY_SYNC_PROMO_SUBTITLE));
  EXPECT_EQ(
      GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com", pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_HISTORY_PROMO_SUBTITLE_PASSWORDS,
          u"elisa.g.beckett@gmail.com"));

  // Recent Tabs promos require SESSIONS in
  // other_device_info.enabled_data_types.
  EXPECT_EQ(GetAccountPreviewRecentTabsSignedInPromoSubtitle(
                "elisa.g.beckett@gmail.com", pref),
            l10n_util::GetStringFUTF8(
                IDS_ACCOUNT_PREVIEW_RECENT_TABS_SIGNED_IN_PROMO_SUBTITLE,
                u"elisa.g.beckett@gmail.com"));
  EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref),
            l10n_util::GetStringUTF8(
                IDS_ACCOUNT_PREVIEW_RECENT_TABS_PROMO_SUBTITLE_PASSWORDS));

  // Password Manager promo requires PASSWORDS, whereas Bookmark Manager promo
  // requires BOOKMARKS (which is enabled on the phone).
  EXPECT_EQ(GetAccountPreviewPasswordManagerPromoTitle(pref),
            l10n_util::GetStringUTF16(
                IDS_PASSWORD_MANAGER_UI_SIGNIN_PROMO_CARD_TITLE));
  EXPECT_EQ(GetAccountPreviewBookmarkManagerPromoTitle(pref),
            l10n_util::GetStringFUTF16(
                IDS_BOOKMARK_MANAGER_SIGNIN_PROMO_TITLE_WITH_DEVICE,
                l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_PHONE)));
}

TEST(AccountPreviewUtilsTest,
     ExtensionsOnDesktopWithoutExtensionsInEnabledTypesUsesGenericDevice) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.preferred_data_types.push_back(
      {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
      .enabled_data_types = {syncer::PASSWORDS},
  };

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  EXPECT_EQ(
      GetAccountPreviewPromoSubtitle(pref),
      l10n_util::GetStringUTF8(IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_EXTENSIONS));
  EXPECT_EQ(
      GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com", pref),
      l10n_util::GetStringFUTF8(
          IDS_ACCOUNT_PREVIEW_PROFILE_MENU_SUBTITLE_EXTENSIONS,
          u"elisa.g.beckett@gmail.com"));
  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref),
            l10n_util::GetStringUTF8(
                IDS_ACCOUNT_PREVIEW_SETTINGS_PROMO_SUBTITLE_EXTENSIONS));
  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            l10n_util::GetStringFUTF8(
                IDS_ACCOUNT_PREVIEW_PROFILE_SEPARATION_SUBTITLE_EXTENSIONS,
                u"Elisa", u"bob.beckett@gmail.com"));

#else
  std::u16string device_str =
      l10n_util::GetStringUTF16(IDS_ACCOUNT_PREVIEW_DEVICE_COMPUTER);
  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref),
            l10n_util::GetStringFUTF8(
                IDS_ACCOUNT_PREVIEW_PROMO_SUBTITLE_PASSWORDS_WITH_DEVICE,
                device_str));
#endif
}

TEST(AccountPreviewUtilsTest,
     ExtensionsOnNonDesktopDeviceWithoutExtensionsInEnabledTypesIsSkipped) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  pref.preferred_data_types.push_back(
      {syncer::EXTENSIONS, SyncDataQuartile::kAboveQ3});
  pref.other_device_info = PreferredDeviceInfo{
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
  };
  // Phone does not have EXTENSIONS in enabled data types; EXTENSIONS should
  // still be skipped (returning std::nullopt) rather than falling back to the
  // generic-device EXTENSIONS string.
  EXPECT_EQ(GetAccountPreviewPromoSubtitle(pref), std::nullopt);
  EXPECT_EQ(
      GetAccountPreviewProfileMenuSubtitle("elisa.g.beckett@gmail.com", pref),
      std::nullopt);
  EXPECT_EQ(GetAccountPreviewSettingsPromoSubtitle(pref), std::nullopt);
  EXPECT_EQ(
      GetAccountPreviewHistoryPromoSubtitle("elisa.g.beckett@gmail.com", pref),
      std::nullopt);
  EXPECT_EQ(GetAccountPreviewRecentTabsPromoSubtitle(pref), std::nullopt);
  EXPECT_EQ(GetAccountPreviewProfileSeparationSubtitle(
                "Elisa", "bob.beckett@gmail.com", pref),
            std::nullopt);
}

TEST(AccountPreviewUtilsTest, AccountSwitchingBubbleTitle) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        switches::kEnableAccountPreviewSwitchingAccount);

    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleTitle(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_OTHER_DEVICE));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleTitle(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_PHONE));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleTitle(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_TABLET));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleTitle(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_TITLE_COMPUTER));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "new_profile"}});

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_UNSPECIFIED;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleTitle(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_OTHER_DEVICE));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleTitle(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_PHONE));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleTitle(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_TABLET));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleTitle(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_TITLE_COMPUTER));
  }
}

TEST(AccountPreviewUtilsTest, AccountSwitchingBubbleBody) {
  AccountPreviewDataService::AccountPreviewPreference pref;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        switches::kEnableAccountPreviewSwitchingAccount);

    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleBody(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_OTHER_DEVICE));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleBody(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_PHONE));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleBody(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_TABLET));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleBody(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_IN_PROFILE_BUBBLE_BODY_COMPUTER));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "new_profile"}});

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_UNSPECIFIED;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleBody(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_OTHER_DEVICE));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleBody(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_PHONE));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleBody(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_TABLET));

    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP;
    EXPECT_EQ(GetAccountPreviewAccountSwitchingBubbleBody(pref),
              l10n_util::GetStringUTF16(
                  IDS_ACCOUNT_SWITCHING_NEW_PROFILE_BUBBLE_BODY_COMPUTER));
  }
}

TEST(AccountPreviewUtilsTest, AccountSwitchingCountsSummary) {
  AccountPreviewDataService::AccountPreviewPreference empty_pref;

  // Empty counts or all-zero counts return std::nullopt.
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(empty_pref, {}),
            std::nullopt);
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::PASSWORDS, 0}, {syncer::BOOKMARKS, 0}}),
            std::nullopt);

  // Single supported data types (singular and plural) via fallback priority
  // order when `preferred_data_types` is empty.
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::PASSWORDS, 1}}),
            l10n_util::GetPluralStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_PASSWORDS_COUNT, 1));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::PASSWORDS, 36}}),
            l10n_util::GetPluralStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_PASSWORDS_COUNT, 36));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::BOOKMARKS, 1}}),
            l10n_util::GetPluralStringFUTF16(IDS_BOOKMARKS_COUNT, 1));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::BOOKMARKS, 124}}),
            l10n_util::GetPluralStringFUTF16(IDS_BOOKMARKS_COUNT, 124));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::AUTOFILL, 1}}),
            l10n_util::GetPluralStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_AUTOFILL_COUNT, 1));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::AUTOFILL, 15}}),
            l10n_util::GetPluralStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_AUTOFILL_COUNT, 15));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::AUTOFILL_WALLET_METADATA, 1}}),
            l10n_util::GetPluralStringFUTF16(
                IDS_DEL_AUTOFILL_COUNTER_PAYMENT_METHODS, 1));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::AUTOFILL_WALLET_METADATA, 4}}),
            l10n_util::GetPluralStringFUTF16(
                IDS_DEL_AUTOFILL_COUNTER_PAYMENT_METHODS, 4));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::READING_LIST, 1}}),
            l10n_util::GetPluralStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_READING_LIST_COUNT, 1));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::READING_LIST, 8}}),
            l10n_util::GetPluralStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_READING_LIST_COUNT, 8));
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::EXTENSIONS, 1}}),
            l10n_util::GetPluralStringFUTF16(IDS_EXTENSIONS_COUNT, 1));
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::EXTENSIONS, 5}}),
            l10n_util::GetPluralStringFUTF16(IDS_EXTENSIONS_COUNT, 5));
#endif

  // Unsupported data types are ignored.
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::PREFERENCES, 10}, {syncer::SESSIONS, 3}}),
            std::nullopt);

  // Fallback priority order picks at most 2 items in heuristic default order
  // (PASSWORDS > BOOKMARKS > AUTOFILL > AUTOFILL_WALLET_METADATA >
  // READING_LIST > EXTENSIONS).
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                empty_pref, {{syncer::PASSWORDS, 36},
                             {syncer::BOOKMARKS, 124},
                             {syncer::AUTOFILL, 15},
                             {syncer::READING_LIST, 8}}),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_COUNTS_SUMMARY,
                l10n_util::GetPluralStringFUTF16(
                    IDS_ACCOUNT_SWITCHING_BUBBLE_PASSWORDS_COUNT, 36),
                l10n_util::GetPluralStringFUTF16(IDS_BOOKMARKS_COUNT, 124)));

  // When `preferred_data_types` is populated, follows its exact priority order
  // and picks at most 2 non-zero supported types.
  AccountPreviewDataService::AccountPreviewPreference prioritized_pref;
  prioritized_pref.preferred_data_types = {
      {.data_type = syncer::READING_LIST,
       .quartile = SyncDataQuartile::kAboveQ3},
      {.data_type = syncer::AUTOFILL,
       .quartile = SyncDataQuartile::kMedianToQ3},
      {.data_type = syncer::PASSWORDS, .quartile = SyncDataQuartile::kBelowQ1},
  };
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                prioritized_pref, {{syncer::PASSWORDS, 36},
                                   {syncer::BOOKMARKS, 124},
                                   {syncer::AUTOFILL, 15},
                                   {syncer::READING_LIST, 8}}),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_COUNTS_SUMMARY,
                l10n_util::GetPluralStringFUTF16(
                    IDS_ACCOUNT_SWITCHING_BUBBLE_READING_LIST_COUNT, 8),
                l10n_util::GetPluralStringFUTF16(
                    IDS_ACCOUNT_SWITCHING_BUBBLE_AUTOFILL_COUNT, 15)));

  // Zero-count, unsupported, and duplicate entries in `preferred_data_types`
  // are skipped while continuing to the next eligible preferred data type.
  AccountPreviewDataService::AccountPreviewPreference skip_pref;
  skip_pref.preferred_data_types = {
      {.data_type = syncer::PREFERENCES,
       .quartile = SyncDataQuartile::kAboveQ3},
      {.data_type = syncer::PASSWORDS, .quartile = SyncDataQuartile::kAboveQ3},
      {.data_type = syncer::BOOKMARKS,
       .quartile = SyncDataQuartile::kMedianToQ3},
      {.data_type = syncer::BOOKMARKS,
       .quartile = SyncDataQuartile::kMedianToQ3},
      {.data_type = syncer::AUTOFILL_WALLET_METADATA,
       .quartile = SyncDataQuartile::kQ1ToMedian},
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      {.data_type = syncer::EXTENSIONS, .quartile = SyncDataQuartile::kBelowQ1},
#endif
  };
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                skip_pref, {{syncer::PREFERENCES, 99},
                            {syncer::PASSWORDS, 0},
                            {syncer::BOOKMARKS, 12},
                            {syncer::AUTOFILL_WALLET_METADATA, 2},
                            {syncer::EXTENSIONS, 5}}),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_COUNTS_SUMMARY,
                l10n_util::GetPluralStringFUTF16(IDS_BOOKMARKS_COUNT, 12),
                l10n_util::GetPluralStringFUTF16(
                    IDS_DEL_AUTOFILL_COUNTER_PAYMENT_METHODS, 2)));

  // If `preferred_data_types` provides only 1 non-zero type, the second slot
  // falls back to the default priority order without duplicating the first.
  AccountPreviewDataService::AccountPreviewPreference partial_pref;
  partial_pref.preferred_data_types = {
      {.data_type = syncer::READING_LIST,
       .quartile = SyncDataQuartile::kAboveQ3},
  };
  EXPECT_EQ(GetAccountPreviewAccountSwitchingCountsSummary(
                partial_pref, {{syncer::READING_LIST, 8},
                               {syncer::BOOKMARKS, 124},
                               {syncer::PASSWORDS, 36}}),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_BUBBLE_COUNTS_SUMMARY,
                l10n_util::GetPluralStringFUTF16(
                    IDS_ACCOUNT_SWITCHING_BUBBLE_READING_LIST_COUNT, 8),
                l10n_util::GetPluralStringFUTF16(
                    IDS_ACCOUNT_SWITCHING_BUBBLE_PASSWORDS_COUNT, 36)));
}

TEST(AccountPreviewUtilsTest, AccountSwitchingProfileMenuButtonLabel) {
  EXPECT_EQ(
      GetAccountSwitchingProfileMenuButtonLabel("elisa.g.beckett@gmail.com"),
      l10n_util::GetStringFUTF16(IDS_PROFILE_MENU_SWITCH_ACCOUNT_BUTTON_LABEL,
                                 u"elisa.g.beckett@gmail.com"));
  EXPECT_EQ(
      GetAccountSwitchingProfileMenuButtonLabel(
          "élisa.superlong.email@gmail.com"),
      l10n_util::GetStringFUTF16(IDS_PROFILE_MENU_SWITCH_ACCOUNT_BUTTON_LABEL,
                                 u"élisa.superlong.email@gmail.com"));
  EXPECT_EQ(GetAccountSwitchingProfileMenuButtonLabel(""),
            l10n_util::GetStringFUTF16(
                IDS_PROFILE_MENU_SWITCH_ACCOUNT_BUTTON_LABEL, u""));
}

TEST(AccountPreviewUtilsTest,
     AccountSwitchingSwitchBackConfirmationDialogBody) {
  constexpr char kEmail[] = "camille.c.walsh2@gmail.com";
  constexpr char16_t kEmail16[] = u"camille.c.walsh2@gmail.com";

  EXPECT_EQ(
      GetAccountSwitchingSwitchBackConfirmationDialogBody(kEmail, std::nullopt),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_OTHER_DEVICES,
          kEmail16));
  EXPECT_EQ(
      GetAccountSwitchingSwitchBackConfirmationDialogBody(
          kEmail, syncer::DeviceInfo::FormFactor::kPhone),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_PHONE,
          kEmail16));
  EXPECT_EQ(
      GetAccountSwitchingSwitchBackConfirmationDialogBody(
          kEmail, syncer::DeviceInfo::FormFactor::kTablet),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_TABLET,
          kEmail16));
  EXPECT_EQ(
      GetAccountSwitchingSwitchBackConfirmationDialogBody(
          kEmail, syncer::DeviceInfo::FormFactor::kDesktop),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_COMPUTER,
          kEmail16));

  const std::u16string expected_other_device = l10n_util::GetStringFUTF16(
      IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_OTHER_DEVICE,
      kEmail16);
  for (syncer::DeviceInfo::FormFactor form_factor : {
           syncer::DeviceInfo::FormFactor::kUnknown,
           syncer::DeviceInfo::FormFactor::kAutomotive,
           syncer::DeviceInfo::FormFactor::kWearable,
           syncer::DeviceInfo::FormFactor::kTv,
       }) {
    EXPECT_EQ(GetAccountSwitchingSwitchBackConfirmationDialogBody(kEmail,
                                                                  form_factor),
              expected_other_device)
        << static_cast<int>(form_factor);
  }
}

}  // namespace signin
