// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/site_settings_section.h"

#include <string_view>

#include "base/check.h"
#include "base/containers/span.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/strings/grit/components_strings.h"
#include "third_party/blink/public/public_buildflags.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kPrivacyBreadcrumbs[] = {IDS_SETTINGS_PRIVACY};
constexpr int kSiteSettingsBreadcrumbs[] = {IDS_SETTINGS_PRIVACY,
                                            IDS_SETTINGS_SITE_SETTINGS};
constexpr int kLocationBreadcrumbs[] = {IDS_SETTINGS_PRIVACY,
                                        IDS_SETTINGS_SITE_SETTINGS,
                                        IDS_SITE_SETTINGS_TYPE_LOCATION};
constexpr int kNotificationsBreadcrumbs[] = {
    IDS_SETTINGS_PRIVACY, IDS_SETTINGS_SITE_SETTINGS,
    IDS_SITE_SETTINGS_TYPE_NOTIFICATIONS};
constexpr int kSoundBreadcrumbs[] = {IDS_SETTINGS_PRIVACY,
                                     IDS_SETTINGS_SITE_SETTINGS,
                                     IDS_SITE_SETTINGS_TYPE_SOUND};

}  // namespace

SiteSettingsSection::SiteSettingsSection(SettingsSearchRegistry* registry,
                                         Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

SiteSettingsSection::~SiteSettingsSection() = default;

void SiteSettingsSection::OnContentSettingChanged(
    const ContentSettingsPattern& primary_pattern,
    const ContentSettingsPattern& secondary_pattern,
    ContentSettingsTypeSet content_type_set) {
  // Also runs for per-site exceptions; only a changed default changes the
  // items. Policy and extension changes notify for all types.
  if (content_type_set.Contains(ContentSettingsType::GEOLOCATION) ||
      content_type_set.Contains(ContentSettingsType::NOTIFICATIONS)) {
    UpdatePermissionRequestsItems();
  }
}

void SiteSettingsSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the Privacy and security
  // pages outside ChromeOS.
  const bool is_guest = settings_utils::IsGuest(profile);
#if !BUILDFLAG(IS_CHROMEOS)
  if (is_guest) {
    return;
  }
#endif
  // Represents the Site settings subpage as well as the "Site settings" link
  // row on Privacy and security.
  Page(registry(), chrome::kPrivacySubPage, kPrivacyBreadcrumbs)
      .AddLink(SettingId::kSiteSettings, chrome::kContentSettingsSubPage,
               IDS_SETTINGS_SITE_SETTINGS, IDS_SETTINGS_TAG_SITE_SETTINGS);

  Page site_settings(registry(), chrome::kContentSettingsSubPage,
                     kSiteSettingsBreadcrumbs);
  site_settings.AddLink(SettingId::kSiteSettingsAllSites,
                        chrome::kAllSitesSettingsSubpage,
                        IDS_SETTINGS_SITE_SETTINGS_ALL_SITES_DESCRIPTION,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_ALL_SITES);
  site_settings.Add(
      SettingId::kSiteSettingsRemoveUnusedPermissions,
      IDS_SETTINGS_SAFETY_CHECK_UNUSED_SITE_PERMISSIONS_SETTING_LABEL);

  // Permission categories, in the order of site_settings_page.ts. Each mirrors
  // the `shouldShow` of its entry there.
  site_settings.AddLink(
      SettingId::kSiteSettingsLocation, chrome::kSiteSettingsLocationSubPage,
      IDS_SITE_SETTINGS_TYPE_LOCATION, IDS_SETTINGS_TAG_SITE_SETTINGS_LOCATION);
  site_settings.AddLink(
      SettingId::kSiteSettingsCamera, chrome::kSiteSettingsCameraSubPage,
      IDS_SITE_SETTINGS_TYPE_CAMERA, IDS_SETTINGS_TAG_SITE_SETTINGS_CAMERA);
  site_settings.AddLink(SettingId::kSiteSettingsMicrophone,
                        chrome::kSiteSettingsMicrophoneSubPage,
                        IDS_SITE_SETTINGS_TYPE_MIC,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_MIC);
  site_settings.AddLink(SettingId::kSiteSettingsNotifications,
                        chrome::kSiteSettingsNotificationsSubPage,
                        IDS_SITE_SETTINGS_TYPE_NOTIFICATIONS,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_NOTIFICATIONS);
  site_settings.AddLink(SettingId::kSiteSettingsStorageAccess,
                        chrome::kSiteSettingsStorageAccessSubPage,
                        IDS_SITE_SETTINGS_TYPE_STORAGE_ACCESS);
  site_settings.AddLink(SettingId::kSiteSettingsBackgroundSync,
                        chrome::kSiteSettingsBackgroundSyncSubPage,
                        IDS_SITE_SETTINGS_TYPE_BACKGROUND_SYNC);
  // Mirrors loadTimeData "siteSettingsSensors".
  site_settings.AddLink(SettingId::kSiteSettingsSensors,
                        chrome::kSiteSettingsSensorsSubPage,
                        settings_utils::GetSensorsSiteSettingTitleId());
  site_settings.AddLink(SettingId::kSiteSettingsAutomaticDownloads,
                        chrome::kSiteSettingsAutomaticDownloadsSubPage,
                        IDS_SITE_SETTINGS_TYPE_AUTOMATIC_DOWNLOADS,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_AUTOMATIC_DOWNLOADS);
  // Mirrors loadTimeData "isGuest": guests can't have protocol handlers.
  if (!is_guest) {
    site_settings.AddLink(SettingId::kSiteSettingsProtocolHandlers,
                          chrome::kHandlerSettingsSubPage,
                          IDS_SITE_SETTINGS_TYPE_HANDLERS,
                          IDS_SETTINGS_TAG_SITE_SETTINGS_HANDLERS);
  }
  site_settings.AddLink(SettingId::kSiteSettingsMidiDevices,
                        chrome::kSiteSettingsMidiDevicesSubPage,
                        IDS_SITE_SETTINGS_TYPE_MIDI_SYSEX);
  site_settings.AddLink(SettingId::kSiteSettingsUsbDevices,
                        chrome::kSiteSettingsUsbDevicesSubPage,
                        IDS_SITE_SETTINGS_TYPE_USB_DEVICES);
  site_settings.AddLink(SettingId::kSiteSettingsSerialPorts,
                        chrome::kSiteSettingsSerialPortsSubPage,
                        IDS_SITE_SETTINGS_TYPE_SERIAL_PORTS);
  // Mirrors loadTimeData "enableWebBluetoothNewPermissionsBackend".
  if (settings_utils::IsBluetoothDevicesContentSettingEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsBluetoothDevices,
                          chrome::kSiteSettingsBluetoothDevicesSubPage,
                          IDS_SITE_SETTINGS_TYPE_BLUETOOTH_DEVICES);
  }
  site_settings.AddLink(SettingId::kSiteSettingsFileSystemWrite,
                        chrome::kSiteSettingsFileSystemWriteSubPage,
                        IDS_SITE_SETTINGS_TYPE_FILE_SYSTEM_ACCESS_WRITE);
  site_settings.AddLink(SettingId::kSiteSettingsHidDevices,
                        chrome::kSiteSettingsHidDevicesSubPage,
                        IDS_SITE_SETTINGS_TYPE_HID_DEVICES);
  site_settings.AddLink(SettingId::kSiteSettingsClipboard,
                        chrome::kSiteSettingsClipboardSubPage,
                        IDS_SITE_SETTINGS_TYPE_CLIPBOARD,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_CLIPBOARD);
  // Mirrors loadTimeData "enablePaymentHandlerContentSetting".
  if (settings_utils::IsPaymentHandlerContentSettingEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsPaymentHandler,
                          chrome::kSiteSettingsPaymentHandlerSubPage,
                          IDS_SITE_SETTINGS_TYPE_PAYMENT_HANDLER);
  }
  // Mirrors loadTimeData "enableExperimentalWebPlatformFeatures".
  if (settings_utils::AreExperimentalWebPlatformFeaturesEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsBluetoothScanning,
                          chrome::kSiteSettingsBluetoothScanningSubPage,
                          IDS_SITE_SETTINGS_TYPE_BLUETOOTH_SCANNING);
  }
  site_settings.AddLink(SettingId::kSiteSettingsAr,
                        chrome::kSiteSettingsArSubPage,
                        IDS_SITE_SETTINGS_TYPE_AR);
  site_settings.AddLink(SettingId::kSiteSettingsVr,
                        chrome::kSiteSettingsVrSubPage,
                        IDS_SITE_SETTINGS_TYPE_VR);
  // Mirrors loadTimeData "enableHandTrackingContentSetting".
  if (settings_utils::IsHandTrackingContentSettingEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsHandTracking,
                          chrome::kSiteSettingsHandTrackingSubPage,
                          IDS_SITE_SETTINGS_TYPE_HAND_TRACKING);
  }
  site_settings.AddLink(SettingId::kSiteSettingsIdleDetection,
                        chrome::kSiteSettingsIdleDetectionSubPage,
                        IDS_SITE_SETTINGS_TYPE_IDLE_DETECTION);
  site_settings.AddLink(SettingId::kSiteSettingsWindowManagement,
                        chrome::kSiteSettingsWindowManagementSubPage,
                        IDS_SITE_SETTINGS_TYPE_WINDOW_MANAGEMENT);
  site_settings.AddLink(SettingId::kSiteSettingsLocalFonts,
                        chrome::kSiteSettingsLocalFontsSubPage,
                        IDS_SETTINGS_FONTS);
  site_settings.AddLink(SettingId::kSiteSettingsAutoPictureInPicture,
                        chrome::kAutoPictureInPictureSubPage,
                        IDS_SITE_SETTINGS_TYPE_AUTO_PICTURE_IN_PICTURE);
  // Mirrors loadTimeData "enableCapturedSurfaceControl".
  if (settings_utils::IsCapturedSurfaceControlContentSettingEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsCapturedSurfaceControl,
                          chrome::kSiteSettingsCapturedSurfaceControlSubPage,
                          IDS_SITE_SETTINGS_TYPE_CAPTURED_SURFACE_CONTROL);
  }
  // Mirrors loadTimeData "enableKeyboardLockPrompt".
  if (settings_utils::IsKeyboardLockContentSettingEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsKeyboardLock,
                          chrome::kSiteSettingsKeyboardLockSubPage,
                          IDS_SITE_SETTINGS_TYPE_KEYBOARD_LOCK);
  }
#if BUILDFLAG(ENABLE_SMART_CARD)
  // Mirrors loadTimeData "enableSmartCardReadersContentSetting".
  if (settings_utils::IsSmartCardReadersContentSettingEnabled(profile)) {
    site_settings.AddLink(SettingId::kSiteSettingsSmartCardReaders,
                          chrome::kSiteSettingsSmartCardReadersSubPage,
                          IDS_SITE_SETTINGS_SMART_CARD_READERS);
  }
#endif
#if BUILDFLAG(IS_CHROMEOS)
  // Mirrors loadTimeData "enableWebPrintingContentSetting".
  if (settings_utils::IsWebPrintingContentSettingEnabled(profile)) {
    site_settings.AddLink(SettingId::kSiteSettingsWebPrinting,
                          chrome::kSiteSettingsWebPrintingSubPage,
                          IDS_SITE_SETTINGS_TYPE_WEB_PRINTING);
  }
#endif
  // Mirrors loadTimeData "enableWebAppInstallation".
  if (settings_utils::IsWebAppInstallationContentSettingEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsWebAppInstallation,
                          chrome::kSiteSettingsWebAppInstallationSubPage,
                          IDS_SITE_SETTINGS_TYPE_WEB_APP_INSTALLATION);
  }
  // Mirrors loadTimeData "enableLocalNetworkAccessSetting".
  if (settings_utils::IsLocalNetworkAccessSettingEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsLocalNetwork,
                          chrome::kSiteSettingsLocalNetworkSubPage,
                          IDS_SITE_SETTINGS_TYPE_LOCAL_NETWORK);
    site_settings.AddLink(SettingId::kSiteSettingsLoopbackNetwork,
                          chrome::kSiteSettingsLoopbackNetworkSubPage,
                          IDS_SITE_SETTINGS_TYPE_LOOPBACK_NETWORK);
  }

  // Content categories, in the order of site_settings_page.ts.
  site_settings.AddLink(SettingId::kSiteSettingsJavascript,
                        chrome::kSiteSettingsJavascriptSubPage,
                        IDS_SITE_SETTINGS_TYPE_JAVASCRIPT,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_JAVASCRIPT);
  site_settings.AddLink(
      SettingId::kSiteSettingsImages, chrome::kSiteSettingsImagesSubPage,
      IDS_SITE_SETTINGS_TYPE_IMAGES, IDS_SETTINGS_TAG_SITE_SETTINGS_IMAGES);
  site_settings.AddLink(SettingId::kSiteSettingsPopups,
                        chrome::kSiteSettingsPopupsSubPage,
                        IDS_SITE_SETTINGS_TYPE_POPUPS_REDIRECTS,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_POPUPS_REDIRECTS);
  site_settings.AddLink(
      SettingId::kSiteSettingsSound, chrome::kSiteSettingsSoundSubPage,
      IDS_SITE_SETTINGS_TYPE_SOUND, IDS_SETTINGS_TAG_SITE_SETTINGS_SOUND);
  // Mirrors loadTimeData "enableBlockAutoplayContentSetting".
  if (settings_utils::IsBlockAutoplayContentSettingEnabled()) {
    Page(registry(), chrome::kSiteSettingsSoundSubPage, kSoundBreadcrumbs)
        .Add(SettingId::kSiteSettingsSoundBlockAutoplay,
             IDS_SETTINGS_SITE_SETTINGS_BLOCK_AUTOPLAY);
  }
  // Mirrors loadTimeData "enableSafeBrowsingSubresourceFilter".
  if (settings_utils::IsAdsContentSettingEnabled()) {
    site_settings.AddLink(
        SettingId::kSiteSettingsAds, chrome::kSiteSettingsAdsSubPage,
        IDS_SITE_SETTINGS_TYPE_ADS, IDS_SETTINGS_TAG_SITE_SETTINGS_ADS);
  }
  site_settings.AddLink(SettingId::kSiteSettingsZoomLevels,
                        chrome::kSiteSettingsZoomLevelsSubPage,
                        IDS_SITE_SETTINGS_TYPE_ZOOM_LEVELS,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_ZOOM_LEVELS);
  site_settings.AddLink(SettingId::kSiteSettingsPdfDocuments,
                        chrome::kSiteSettingsPdfDocumentsSubPage,
                        IDS_SITE_SETTINGS_TYPE_PDF_DOCUMENTS,
                        IDS_SETTINGS_TAG_SITE_SETTINGS_PDF_DOCUMENTS);
  site_settings.AddLink(SettingId::kSiteSettingsProtectedContent,
                        chrome::kSiteSettingsProtectedContentSubPage,
                        IDS_SITE_SETTINGS_TYPE_PROTECTED_MEDIA_ID);
  site_settings.AddLink(SettingId::kSiteSettingsInsecureContent,
                        chrome::kSiteSettingsInsecureContentSubPage,
                        IDS_SITE_SETTINGS_TYPE_INSECURE_CONTENT);
  // Mirrors loadTimeData "enableFederatedIdentityApiContentSetting".
  if (settings_utils::IsFederatedIdentityApiContentSettingEnabled()) {
    site_settings.AddLink(SettingId::kSiteSettingsFederatedIdentityApi,
                          chrome::kSiteSettingsFederatedIdentityApiSubPage,
                          IDS_SITE_SETTINGS_TYPE_FEDERATED_IDENTITY_API);
  }
  site_settings.AddLink(SettingId::kSiteSettingsAutoVerify,
                        chrome::kSiteSettingsAutoVerifySubPage,
                        IDS_SITE_SETTINGS_TYPE_ANTI_ABUSE);
  site_settings.AddLink(SettingId::kSiteSettingsSiteData,
                        chrome::kOnDeviceSiteDataSubpage,
                        IDS_SETTINGS_SITE_DATA_PAGE_TITLE);
  // The "Manage JavaScript optimization & security" row on the Security page
  // opens the same subpage.
  site_settings.AddLink(SettingId::kSiteSettingsJavascriptOptimizer,
                        chrome::kSiteSettingsJavascriptOptimizerSubPage,
                        IDS_SITE_SETTINGS_TYPE_JAVASCRIPT_OPTIMIZER,
                        IDS_SETTINGS_TAG_JAVASCRIPT_OPTIMIZATION);
  site_settings.AddLink(SettingId::kSiteSettingsAutomaticFullscreen,
                        chrome::kSiteSettingsAutomaticFullscreenSubPage,
                        IDS_SITE_SETTINGS_TYPE_AUTOMATIC_FULLSCREEN);

  content_settings_observation_.Observe(
      HostContentSettingsMapFactory::GetForProfile(profile));
  UpdatePermissionRequestsItems();
}

void SiteSettingsSection::UpdatePermissionRequestsItems() {
  location_requests_shown_ = UpdatePermissionRequestsItem(
      ContentSettingsType::GEOLOCATION,
      SettingId::kSiteSettingsLocationRequests,
      chrome::kSiteSettingsLocationSubPage, kLocationBreadcrumbs,
      location_requests_shown_);
  notifications_requests_shown_ = UpdatePermissionRequestsItem(
      ContentSettingsType::NOTIFICATIONS,
      SettingId::kSiteSettingsNotificationsRequests,
      chrome::kSiteSettingsNotificationsSubPage, kNotificationsBreadcrumbs,
      notifications_requests_shown_);
}

bool SiteSettingsSection::UpdatePermissionRequestsItem(
    ContentSettingsType type,
    SettingId id,
    std::string_view sub_page,
    base::span<const int> breadcrumb_ids,
    bool shown) {
  // The same default the subpage reads to decide whether to show the radio
  // group, wherever it comes from (the user, policy or an extension).
  const bool should_show =
      content_settings_observation_.GetSource()->GetDefaultContentSetting(
          type) == CONTENT_SETTING_ASK;
  if (should_show == shown) {
    return shown;
  }
  if (should_show) {
    Page(registry(), sub_page, breadcrumb_ids)
        .Add(id, IDS_SETTINGS_SITE_SETTINGS_PERMISSION_TITLE);
  } else {
    registry()->RemoveItem(id);
  }
  return should_show;
}

}  // namespace settings_search
