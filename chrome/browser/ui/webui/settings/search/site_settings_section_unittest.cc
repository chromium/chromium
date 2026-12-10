// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/site_settings_section.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/permissions/features.h"
#include "components/strings/grit/components_strings.h"
#include "components/subresource_filter/core/browser/subresource_filter_features.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "device/vr/buildflags/buildflags.h"
#include "media/base/media_switches.h"
#include "services/device/public/cpp/device_features.h"
#include "services/network/public/cpp/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "components/user_manager/user_manager.h"
#endif

#if BUILDFLAG(ENABLE_OPENXR)
#include "device/vr/public/cpp/features.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Key;
using ::testing::Not;

// The features that show an item only when they are enabled.
std::vector<base::test::FeatureRef> GatingFeatures() {
  return {
      features::kWebBluetoothNewPermissionsBackend,
      features::kServiceWorkerPaymentApps,
      blink::features::kCapturedSurfaceControl,
      permissions::features::kKeyboardLockPrompt,
      blink::features::kWebAppInstallation,
      network::features::kLocalNetworkAccessChecks,
      media::kAutoplayDisableSettings,
      subresource_filter::kSafeBrowsingSubresourceFilter,
      features::kFedCm,
      // Smart card readers and Web printing are for Isolated Web Apps.
      features::kIsolatedWebApps,
      blink::features::kSmartCard,
#if BUILDFLAG(ENABLE_OPENXR)
      device::features::kOpenXR,
#endif
  };
}

// The route of every item the section registers when all of
// `GatingFeatures()` are enabled and the experimental web platform features
// switch is set, with the default content settings. Each route must match the
// path of the item's route in chrome/browser/resources/settings/route.ts. Keep
// in sync with `SiteSettingsSection::RegisterSearchItems()`.
std::map<SettingId, std::string> AllRoutes() {
  return {
      {SettingId::kSiteSettings, "/content"},
      {SettingId::kSiteSettingsAllSites, "/content/all"},
      {SettingId::kSiteSettingsRemoveUnusedPermissions, "/content"},
      {SettingId::kSiteSettingsLocation, "/content/location"},
      {SettingId::kSiteSettingsLocationRequests, "/content/location"},
      {SettingId::kSiteSettingsCamera, "/content/camera"},
      {SettingId::kSiteSettingsMicrophone, "/content/microphone"},
      {SettingId::kSiteSettingsNotifications, "/content/notifications"},
      {SettingId::kSiteSettingsNotificationsRequests, "/content/notifications"},
      {SettingId::kSiteSettingsStorageAccess, "/content/storageAccess"},
      {SettingId::kSiteSettingsBackgroundSync, "/content/backgroundSync"},
      {SettingId::kSiteSettingsSensors, "/content/sensors"},
      {SettingId::kSiteSettingsAutomaticDownloads,
       "/content/automaticDownloads"},
      {SettingId::kSiteSettingsProtocolHandlers, "/handlers"},
      {SettingId::kSiteSettingsMidiDevices, "/content/midiDevices"},
      {SettingId::kSiteSettingsUsbDevices, "/content/usbDevices"},
      {SettingId::kSiteSettingsSerialPorts, "/content/serialPorts"},
      {SettingId::kSiteSettingsBluetoothDevices, "/content/bluetoothDevices"},
      {SettingId::kSiteSettingsFileSystemWrite, "/content/filesystem"},
      {SettingId::kSiteSettingsHidDevices, "/content/hidDevices"},
      {SettingId::kSiteSettingsClipboard, "/content/clipboard"},
      {SettingId::kSiteSettingsPaymentHandler, "/content/paymentHandler"},
      {SettingId::kSiteSettingsBluetoothScanning, "/content/bluetoothScanning"},
      {SettingId::kSiteSettingsAr, "/content/ar"},
      {SettingId::kSiteSettingsVr, "/content/vr"},
#if BUILDFLAG(ENABLE_OPENXR)
      {SettingId::kSiteSettingsHandTracking, "/content/handTracking"},
#endif
      {SettingId::kSiteSettingsIdleDetection, "/content/idleDetection"},
      {SettingId::kSiteSettingsWindowManagement, "/content/windowManagement"},
      {SettingId::kSiteSettingsLocalFonts, "/content/localFonts"},
      {SettingId::kSiteSettingsAutoPictureInPicture,
       "/content/autoPictureInPicture"},
      {SettingId::kSiteSettingsCapturedSurfaceControl,
       "/content/capturedSurfaceControl"},
      {SettingId::kSiteSettingsKeyboardLock, "/content/keyboardLock"},
#if BUILDFLAG(ENABLE_SMART_CARD)
      {SettingId::kSiteSettingsSmartCardReaders, "/content/smartCardReaders"},
#endif
#if BUILDFLAG(IS_CHROMEOS)
      {SettingId::kSiteSettingsWebPrinting, "/content/webPrinting"},
#endif
      {SettingId::kSiteSettingsWebAppInstallation,
       "/content/webAppInstallations"},
      {SettingId::kSiteSettingsLocalNetwork, "/content/localNetwork"},
      {SettingId::kSiteSettingsLoopbackNetwork, "/content/loopbackNetwork"},
      {SettingId::kSiteSettingsJavascript, "/content/javascript"},
      {SettingId::kSiteSettingsImages, "/content/images"},
      {SettingId::kSiteSettingsPopups, "/content/popups"},
      {SettingId::kSiteSettingsSound, "/content/sound"},
      {SettingId::kSiteSettingsSoundBlockAutoplay, "/content/sound"},
      {SettingId::kSiteSettingsAds, "/content/ads"},
      {SettingId::kSiteSettingsZoomLevels, "/content/zoomLevels"},
      {SettingId::kSiteSettingsPdfDocuments, "/content/pdfDocuments"},
      {SettingId::kSiteSettingsProtectedContent, "/content/protectedContent"},
      {SettingId::kSiteSettingsInsecureContent, "/content/insecureContent"},
      {SettingId::kSiteSettingsFederatedIdentityApi,
       "/content/federatedIdentityApi"},
      {SettingId::kSiteSettingsAutoVerify, "/content/autoVerify"},
      {SettingId::kSiteSettingsSiteData, "/content/siteData"},
      {SettingId::kSiteSettingsJavascriptOptimizer, "/content/v8"},
      {SettingId::kSiteSettingsAutomaticFullscreen,
       "/content/automaticFullScreen"},
  };
}

// A feature and the items that are only registered while it is enabled.
struct GateCase {
  raw_ptr<const base::Feature> feature;
  std::vector<SettingId> gated_ids;
};

std::vector<GateCase> GateCases() {
  return {
      {&features::kWebBluetoothNewPermissionsBackend,
       {SettingId::kSiteSettingsBluetoothDevices}},
      {&features::kServiceWorkerPaymentApps,
       {SettingId::kSiteSettingsPaymentHandler}},
      {&blink::features::kCapturedSurfaceControl,
       {SettingId::kSiteSettingsCapturedSurfaceControl}},
      {&permissions::features::kKeyboardLockPrompt,
       {SettingId::kSiteSettingsKeyboardLock}},
      {&blink::features::kWebAppInstallation,
       {SettingId::kSiteSettingsWebAppInstallation}},
      {&network::features::kLocalNetworkAccessChecks,
       {SettingId::kSiteSettingsLocalNetwork,
        SettingId::kSiteSettingsLoopbackNetwork}},
      {&media::kAutoplayDisableSettings,
       {SettingId::kSiteSettingsSoundBlockAutoplay}},
      {&subresource_filter::kSafeBrowsingSubresourceFilter,
       {SettingId::kSiteSettingsAds}},
      {&features::kFedCm, {SettingId::kSiteSettingsFederatedIdentityApi}},
#if BUILDFLAG(IS_CHROMEOS)
      {&features::kIsolatedWebApps,
       {SettingId::kSiteSettingsSmartCardReaders,
        SettingId::kSiteSettingsWebPrinting}},
#endif
#if BUILDFLAG(ENABLE_SMART_CARD)
      {&blink::features::kSmartCard,
       {SettingId::kSiteSettingsSmartCardReaders}},
#endif
#if BUILDFLAG(ENABLE_OPENXR)
      {&device::features::kOpenXR, {SettingId::kSiteSettingsHandTracking}},
#endif
  };
}

class SiteSettingsSectionTest : public testing::Test {
 protected:
  void RegisterItems() {
    section_.reset();
    registry_.emplace();
    section_ = std::make_unique<SiteSettingsSection>(&*registry_, &profile_);
  }

  // Returns the route of every registered item, by id.
  std::map<SettingId, std::string> GetRoutes() const {
    std::map<SettingId, std::string> routes;
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      routes.emplace(item->id(), item->route_path());
    }
    return routes;
  }

  const SettingsSearchItem& GetItem(SettingId id) const {
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      if (item->id() == id) {
        return *item;
      }
    }
    NOTREACHED();
  }

  TestingProfile& profile() { return profile_; }

#if BUILDFLAG(IS_CHROMEOS)
  ash::FakeChromeUserManager* user_manager() {
    return static_cast<ash::FakeChromeUserManager*>(
        user_manager::UserManager::Get());
  }
#endif

 private:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  std::optional<SettingsSearchRegistry> registry_{std::in_place};
  std::unique_ptr<SiteSettingsSection> section_;
};

TEST_F(SiteSettingsSectionTest, RegistersItemsWithTheirRoutes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(GatingFeatures(), {});
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableExperimentalWebPlatformFeatures);
  RegisterItems();

  EXPECT_EQ(AllRoutes(), GetRoutes());
}

// Bluetooth scanning is only shown with experimental web platform features.
TEST_F(SiteSettingsSectionTest, HidesBluetoothScanningWithoutSwitch) {
  ASSERT_FALSE(base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kEnableExperimentalWebPlatformFeatures));
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(GatingFeatures(), {});
  RegisterItems();

  std::map<SettingId, std::string> expected = AllRoutes();
  expected.erase(SettingId::kSiteSettingsBluetoothScanning);
  EXPECT_EQ(expected, GetRoutes());
}

class SiteSettingsSectionGateTest
    : public SiteSettingsSectionTest,
      public testing::WithParamInterface<GateCase> {};

// Disabling one feature hides the items behind it and no others.
TEST_P(SiteSettingsSectionGateTest, HidesItemsWithoutTheirFeature) {
  std::vector<base::test::FeatureRef> enabled;
  for (const base::test::FeatureRef& feature : GatingFeatures()) {
    if (&*feature != GetParam().feature) {
      enabled.push_back(feature);
    }
  }
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(enabled, {*GetParam().feature});
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableExperimentalWebPlatformFeatures);
  RegisterItems();

  std::map<SettingId, std::string> expected = AllRoutes();
  for (SettingId id : GetParam().gated_ids) {
    expected.erase(id);
  }
  EXPECT_EQ(expected, GetRoutes());
}

INSTANTIATE_TEST_SUITE_P(All,
                         SiteSettingsSectionGateTest,
                         testing::ValuesIn(GateCases()));

TEST_F(SiteSettingsSectionTest, PageItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& page = GetItem(SettingId::kSiteSettings);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS),
            page.GetTitle());
  EXPECT_THAT(page.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_PRIVACY)));
  EXPECT_THAT(page.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SITE_SETTINGS)));
}

// The All sites item is titled with the row that opens the subpage, not with
// the subpage's own title.
TEST_F(SiteSettingsSectionTest, AllSitesItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& all_sites =
      GetItem(SettingId::kSiteSettingsAllSites);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_SITE_SETTINGS_ALL_SITES_DESCRIPTION),
            all_sites.GetTitle());
  EXPECT_THAT(
      all_sites.breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_PRIVACY),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS)));
  EXPECT_THAT(
      all_sites.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SITE_SETTINGS_ALL_SITES)));
}

TEST_F(SiteSettingsSectionTest, CategoryItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& location =
      GetItem(SettingId::kSiteSettingsLocation);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_LOCATION),
            location.GetTitle());
  EXPECT_THAT(
      location.breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_PRIVACY),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS)));
  EXPECT_THAT(
      location.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SITE_SETTINGS_LOCATION)));
}

TEST_F(SiteSettingsSectionTest, JavascriptOptimizerItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& item =
      GetItem(SettingId::kSiteSettingsJavascriptOptimizer);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_JAVASCRIPT_OPTIMIZER),
      item.GetTitle());
  EXPECT_THAT(
      item.breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_PRIVACY),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS)));
  EXPECT_THAT(
      item.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_JAVASCRIPT_OPTIMIZATION)));
}

// A control inside a category subpage has the category in its breadcrumbs.
TEST_F(SiteSettingsSectionTest, SoundBlockAutoplayItemMetadata) {
  base::test::ScopedFeatureList feature_list(media::kAutoplayDisableSettings);
  RegisterItems();

  const SettingsSearchItem& item =
      GetItem(SettingId::kSiteSettingsSoundBlockAutoplay);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS_BLOCK_AUTOPLAY),
      item.GetTitle());
  EXPECT_THAT(
      item.breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_PRIVACY),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS),
                  l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_SOUND)));
}

// The Location subpage shows "How to show requests" while sites can ask for
// location, and hides it once the default changes.
TEST_F(SiteSettingsSectionTest, LocationRequestsFollowsDefaultSetting) {
  RegisterItems();
  HostContentSettingsMap* map =
      HostContentSettingsMapFactory::GetForProfile(&profile());
  ASSERT_EQ(CONTENT_SETTING_ASK,
            map->GetDefaultContentSetting(ContentSettingsType::GEOLOCATION));
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsLocationRequests)));

  map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                CONTENT_SETTING_BLOCK);
  EXPECT_THAT(GetRoutes(),
              Not(Contains(Key(SettingId::kSiteSettingsLocationRequests))));
  // The Notifications item is independent.
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsNotificationsRequests)));

  map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                CONTENT_SETTING_ASK);
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsLocationRequests)));
}

TEST_F(SiteSettingsSectionTest, NotificationsRequestsFollowsDefaultSetting) {
  RegisterItems();
  HostContentSettingsMap* map =
      HostContentSettingsMapFactory::GetForProfile(&profile());
  ASSERT_EQ(CONTENT_SETTING_ASK,
            map->GetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS));
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsNotificationsRequests)));

  map->SetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS,
                                CONTENT_SETTING_BLOCK);
  EXPECT_THAT(
      GetRoutes(),
      Not(Contains(Key(SettingId::kSiteSettingsNotificationsRequests))));
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsLocationRequests)));

  map->SetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS,
                                CONTENT_SETTING_ASK);
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsNotificationsRequests)));
}

// A default that is already not "ask" when the page opens hides the item.
TEST_F(SiteSettingsSectionTest, LocationRequestsHiddenWhenDefaultIsBlock) {
  HostContentSettingsMapFactory::GetForProfile(&profile())
      ->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                 CONTENT_SETTING_BLOCK);
  RegisterItems();

  EXPECT_THAT(GetRoutes(),
              Not(Contains(Key(SettingId::kSiteSettingsLocationRequests))));
}

// A default set by policy is announced for all content types at once.
TEST_F(SiteSettingsSectionTest, LocationRequestsFollowsManagedDefault) {
  RegisterItems();
  ASSERT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsLocationRequests)));

  profile().GetTestingPrefService()->SetManagedPref(
      prefs::kManagedDefaultGeolocationSetting,
      base::Value(CONTENT_SETTING_BLOCK));
  EXPECT_THAT(GetRoutes(),
              Not(Contains(Key(SettingId::kSiteSettingsLocationRequests))));
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsNotificationsRequests)));
}

TEST_F(SiteSettingsSectionTest, NotificationsRequestsHiddenWhenDefaultIsBlock) {
  HostContentSettingsMapFactory::GetForProfile(&profile())
      ->SetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS,
                                 CONTENT_SETTING_BLOCK);
  RegisterItems();

  EXPECT_THAT(
      GetRoutes(),
      Not(Contains(Key(SettingId::kSiteSettingsNotificationsRequests))));
}

TEST_F(SiteSettingsSectionTest, NotificationsRequestsFollowsManagedDefault) {
  RegisterItems();
  ASSERT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsNotificationsRequests)));

  profile().GetTestingPrefService()->SetManagedPref(
      prefs::kManagedDefaultNotificationsSetting,
      base::Value(CONTENT_SETTING_BLOCK));
  EXPECT_THAT(
      GetRoutes(),
      Not(Contains(Key(SettingId::kSiteSettingsNotificationsRequests))));
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsLocationRequests)));
}

// Blocking one site leaves the default at "ask", so the subpage still shows
// the radio group.
TEST_F(SiteSettingsSectionTest, LocationRequestsIgnoresSiteExceptions) {
  RegisterItems();

  HostContentSettingsMapFactory::GetForProfile(&profile())
      ->SetContentSettingDefaultScope(
          GURL("https://example.com"), GURL("https://example.com"),
          ContentSettingsType::GEOLOCATION, CONTENT_SETTING_BLOCK);
  EXPECT_THAT(GetRoutes(),
              Contains(Key(SettingId::kSiteSettingsLocationRequests)));
}

// Settings in an off-the-record profile, such as a ChromeOS guest's, changes
// the default of the original profile.
TEST_F(SiteSettingsSectionTest, LocationRequestsFollowsOriginalProfileDefault) {
  Profile* otr_profile =
      profile().GetPrimaryOTRProfile(/*create_if_needed=*/true);
  SettingsSearchRegistry registry;
  SiteSettingsSection section(&registry, otr_profile);
  const auto has_location_requests_item = [&registry] {
    return std::ranges::any_of(
        registry.GetItems(), [](const SettingsSearchItem* item) {
          return item->id() == SettingId::kSiteSettingsLocationRequests;
        });
  };
  ASSERT_TRUE(has_location_requests_item());

  HostContentSettingsMapFactory::GetForProfile(&profile())
      ->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                 CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(has_location_requests_item());
}

// Each item has its category in its breadcrumbs, which tells the two apart.
TEST_F(SiteSettingsSectionTest, NotificationsRequestsItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& item =
      GetItem(SettingId::kSiteSettingsNotificationsRequests);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS_PERMISSION_TITLE),
      item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_PRIVACY),
                          l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS),
                          l10n_util::GetStringUTF16(
                              IDS_SITE_SETTINGS_TYPE_NOTIFICATIONS)));
}

TEST_F(SiteSettingsSectionTest, LocationRequestsItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& item =
      GetItem(SettingId::kSiteSettingsLocationRequests);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS_PERMISSION_TITLE),
      item.GetTitle());
  EXPECT_THAT(
      item.breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_PRIVACY),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_SITE_SETTINGS),
                  l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_LOCATION)));
}

// Categories without a tag string have no synonyms.
TEST_F(SiteSettingsSectionTest, CategoryWithoutTagHasNoSynonyms) {
  RegisterItems();

  EXPECT_THAT(GetItem(SettingId::kSiteSettingsStorageAccess).GetSynonyms(),
              IsEmpty());
}

TEST_F(SiteSettingsSectionTest, SynonymsMatchTagStrings) {
  base::test::ScopedFeatureList feature_list(
      subresource_filter::kSafeBrowsingSubresourceFilter);
  RegisterItems();

  const std::pair<SettingId, int> kTagStrings[] = {
      {SettingId::kSiteSettings, IDS_SETTINGS_TAG_SITE_SETTINGS},
      {SettingId::kSiteSettingsAllSites,
       IDS_SETTINGS_TAG_SITE_SETTINGS_ALL_SITES},
      {SettingId::kSiteSettingsCamera, IDS_SETTINGS_TAG_SITE_SETTINGS_CAMERA},
      {SettingId::kSiteSettingsMicrophone, IDS_SETTINGS_TAG_SITE_SETTINGS_MIC},
      {SettingId::kSiteSettingsNotifications,
       IDS_SETTINGS_TAG_SITE_SETTINGS_NOTIFICATIONS},
      {SettingId::kSiteSettingsAutomaticDownloads,
       IDS_SETTINGS_TAG_SITE_SETTINGS_AUTOMATIC_DOWNLOADS},
      {SettingId::kSiteSettingsProtocolHandlers,
       IDS_SETTINGS_TAG_SITE_SETTINGS_HANDLERS},
      {SettingId::kSiteSettingsClipboard,
       IDS_SETTINGS_TAG_SITE_SETTINGS_CLIPBOARD},
      {SettingId::kSiteSettingsJavascript,
       IDS_SETTINGS_TAG_SITE_SETTINGS_JAVASCRIPT},
      {SettingId::kSiteSettingsImages, IDS_SETTINGS_TAG_SITE_SETTINGS_IMAGES},
      {SettingId::kSiteSettingsPopups,
       IDS_SETTINGS_TAG_SITE_SETTINGS_POPUPS_REDIRECTS},
      {SettingId::kSiteSettingsSound, IDS_SETTINGS_TAG_SITE_SETTINGS_SOUND},
      {SettingId::kSiteSettingsAds, IDS_SETTINGS_TAG_SITE_SETTINGS_ADS},
      {SettingId::kSiteSettingsZoomLevels,
       IDS_SETTINGS_TAG_SITE_SETTINGS_ZOOM_LEVELS},
      {SettingId::kSiteSettingsPdfDocuments,
       IDS_SETTINGS_TAG_SITE_SETTINGS_PDF_DOCUMENTS},
  };
  for (const auto& [id, tag_string_id] : kTagStrings) {
    SCOPED_TRACE(testing::Message() << "id: " << id);
    EXPECT_THAT(GetItem(id).GetSynonyms(),
                ElementsAreArray(GetSynonyms(tag_string_id)));
  }
}

TEST_F(SiteSettingsSectionTest, SensorsTitleWithExtraSensorClasses) {
  base::test::ScopedFeatureList feature_list(
      features::kGenericSensorExtraClasses);
  RegisterItems();

  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SITE_SETTINGS_TYPE_MOTION_AND_LIGHT_SENSORS),
            GetItem(SettingId::kSiteSettingsSensors).GetTitle());
}

TEST_F(SiteSettingsSectionTest, SensorsTitleWithoutExtraSensorClasses) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGenericSensorExtraClasses);
  RegisterItems();

  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_MOTION_SENSORS),
            GetItem(SettingId::kSiteSettingsSensors).GetTitle());
}

#if BUILDFLAG(IS_CHROMEOS)
// ChromeOS guests get the Site settings page, without Protocol handlers.
TEST_F(SiteSettingsSectionTest, GuestHidesProtocolHandlers) {
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
  RegisterItems();

  const std::map<SettingId, std::string> routes = GetRoutes();
  EXPECT_THAT(routes,
              Not(Contains(Key(SettingId::kSiteSettingsProtocolHandlers))));
  EXPECT_THAT(routes, Contains(Key(SettingId::kSiteSettings)));
  EXPECT_THAT(routes, Contains(Key(SettingId::kSiteSettingsLocation)));
}
#else
// Desktop guests don't get the Privacy and security pages at all.
TEST_F(SiteSettingsSectionTest, GuestRegistersNothing) {
  profile().SetGuestSession(true);
  RegisterItems();

  EXPECT_THAT(GetRoutes(), IsEmpty());
}
#endif

}  // namespace

}  // namespace settings_search
