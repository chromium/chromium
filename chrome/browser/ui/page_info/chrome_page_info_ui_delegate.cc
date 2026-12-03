// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/page_info/chrome_page_info_ui_delegate.h"

#include <optional>
#include <utility>

#include "base/notreached.h"
#include "build/build_config.h"
#include "chrome/browser/page_info/about_this_site_tab_helper.h"
#include "chrome/browser/page_info/merchant_trust_service_factory.h"
#include "chrome/browser/page_info/page_info_features.h"
#include "chrome/browser/permissions/permission_manager_factory.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/page_info/merchant_trust_side_panel.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/page_info/core/about_this_site_service.h"
#include "components/page_info/core/features.h"
#include "components/page_info/core/merchant_trust_service.h"
#include "components/permissions/permission_decision_auto_blocker.h"
#include "components/permissions/permission_manager.h"
#include "components/permissions/permissions_client.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/web_contents.h"
#include "net/base/url_util.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/events/event.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/extensions/window_controller_list.h"  // nogncheck
#include "chrome/browser/page_info/about_this_site_service_factory.h"
#include "chrome/browser/ui/page_info/about_this_site_side_panel.h"
#include "chrome/browser/ui/web_applications/web_app_ui_utils.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/functional/bind.h"
#include "base/mac/mac_util.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/apps/app_shim/app_shim_manager_mac.h"
#include "chrome/browser/media/webrtc/system_media_capture_permissions_mac.h"
#include "chrome/browser/web_applications/os_integration/mac/app_shim_registry.h"
#include "chrome/browser/web_applications/os_integration/mac/web_app_shortcut_mac.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/services/mac_notifications/public/mojom/mac_notifications.mojom.h"
#include "components/page_info/page_info_ui.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
namespace {

bool IsSidePanelAvailable(content::WebContents* web_contents) {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  return browser && browser->GetType() == BrowserWindowInterface::TYPE_NORMAL;
}

}  // namespace
#endif

ChromePageInfoUiDelegate::ChromePageInfoUiDelegate(
    content::WebContents* web_contents,
    const GURL& site_url)
    : web_contents_(web_contents), site_url_(site_url) {}

bool ChromePageInfoUiDelegate::ShouldShowAllow(ContentSettingsType type) {
  switch (type) {
    // Notifications, idle detection, and web app installation do not support
    // CONTENT_SETTING_ALLOW in incognito.
    case ContentSettingsType::NOTIFICATIONS:
    case ContentSettingsType::IDLE_DETECTION:
    case ContentSettingsType::WEB_APP_INSTALLATION:
      return !GetProfile()->IsOffTheRecord();
    // Media only supports CONTENT_SETTING_ALLOW for secure origins.
    case ContentSettingsType::MEDIASTREAM_MIC:
    case ContentSettingsType::MEDIASTREAM_CAMERA:
      return network::IsUrlPotentiallyTrustworthy(site_url_);
    // Chooser permissions do not support CONTENT_SETTING_ALLOW.
    case ContentSettingsType::SERIAL_GUARD:
    case ContentSettingsType::USB_GUARD:
    case ContentSettingsType::BLUETOOTH_GUARD:
    case ContentSettingsType::HID_GUARD:
    // Bluetooth scanning does not support CONTENT_SETTING_ALLOW.
    case ContentSettingsType::BLUETOOTH_SCANNING:
    // File system write does not support CONTENT_SETTING_ALLOW.
    case ContentSettingsType::FILE_SYSTEM_WRITE_GUARD:
      return false;
    default:
      return true;
  }
}

std::u16string ChromePageInfoUiDelegate::GetAutomaticallyBlockedReason(
    ContentSettingsType type) {
  switch (type) {
    // Notifications, idle detection, and web app installation do not support
    // CONTENT_SETTING_ALLOW in incognito.
    case ContentSettingsType::NOTIFICATIONS:
    case ContentSettingsType::IDLE_DETECTION:
    case ContentSettingsType::WEB_APP_INSTALLATION: {
      if (GetProfile()->IsOffTheRecord()) {
        return l10n_util::GetStringUTF16(
            GetProfile()->IsGuestSession()
                ? IDS_PAGE_INFO_STATE_TEXT_NOT_ALLOWED_IN_GUEST
                : IDS_PAGE_INFO_STATE_TEXT_NOT_ALLOWED_IN_INCOGNITO);
      }
      break;
    }
    // Media only supports CONTENT_SETTING_ALLOW for secure origins.
    // TODO(crbug.com/40189322): This string can probably be removed.
    case ContentSettingsType::MEDIASTREAM_MIC:
    case ContentSettingsType::MEDIASTREAM_CAMERA: {
      if (!network::IsUrlPotentiallyTrustworthy(site_url_)) {
        return l10n_util::GetStringUTF16(
            IDS_PAGE_INFO_STATE_TEXT_NOT_ALLOWED_INSECURE);
      }
      break;
    }
    default:
      break;
  }

  return std::u16string();
}

#if !BUILDFLAG(IS_ANDROID)
std::optional<page_info::proto::SiteInfo>
ChromePageInfoUiDelegate::GetAboutThisSiteInfo() {
  if (!IsSidePanelAvailable(web_contents_)) {
    // TODO(crbug.com/40904874): SidePanel is not available. Evaluate if we can
    //                          show ATP in a different way.
    return std::nullopt;
  }
  if (auto* service =
          AboutThisSiteServiceFactory::GetForProfile(GetProfile())) {
    return service->GetAboutThisSiteInfo(
        site_url_, web_contents_->GetPrimaryMainFrame()->GetPageUkmSourceId(),
        AboutThisSiteTabHelper::From(
            tabs::TabInterface::MaybeGetFromContents(web_contents_)));
  }

  return std::nullopt;
}

void ChromePageInfoUiDelegate::OpenMoreAboutThisPageUrl(
    const GURL& url,
    const ui::Event& event) {
  CHECK(page_info::IsAboutThisSiteFeatureEnabled(), base::NotFatalUntil::M162);
  ShowAboutThisSiteSidePanel(web_contents_, url);
}
#endif

bool ChromePageInfoUiDelegate::ShouldShowAsk(ContentSettingsType type) {
  return permissions::PermissionUtil::IsGuardContentSetting(type);
}

#if !BUILDFLAG(IS_ANDROID)
bool ChromePageInfoUiDelegate::ShouldShowSiteSettings(int* link_text_id,
                                                      int* tooltip_text_id) {
  if (GetProfile()->IsGuestSession()) {
    return false;
  }

  if (web_app::GetLabelIdsForAppManagementLinkInPageInfo(
          web_contents_, link_text_id, tooltip_text_id)) {
    return true;
  }

  *link_text_id = IDS_PAGE_INFO_SITE_SETTINGS_LINK;
  *tooltip_text_id = IDS_PAGE_INFO_SITE_SETTINGS_TOOLTIP;

  return true;
}

// TODO(crbug.com/40776829): Reconcile with LastTabStandingTracker.
bool ChromePageInfoUiDelegate::IsMultipleTabsOpen() {
  int count = 0;
  auto site_origin = site_url_.DeprecatedGetOriginAsURL();
  for (extensions::WindowController* window :
       *extensions::WindowControllerList::GetInstance()) {
    for (int i = 0; i < window->GetTabCount(); ++i) {
      content::WebContents* const web_contents = window->GetWebContentsAt(i);
      if (web_contents->GetLastCommittedURL().DeprecatedGetOriginAsURL() ==
          site_origin) {
        count++;
      }
    }
  }
  return count > 1;
}

void ChromePageInfoUiDelegate::OpenSiteSettingsFileSystem() {
  chrome::ShowSiteSettingsFileSystem(GetProfile(), site_url_);
}

void ChromePageInfoUiDelegate::ShowPrivacySandboxSettings() {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents_);
  chrome::ShowPrivacySandboxSettings(browser);
}

std::u16string ChromePageInfoUiDelegate::GetPermissionDetail(
    ContentSettingsType type) {
  switch (type) {
    // TODO(crbug.com/40777580): Reconcile with SiteDetailsPermissionElement.
    case ContentSettingsType::ADS:
      return l10n_util::GetStringUTF16(IDS_PAGE_INFO_PERMISSION_ADS_SUBTITLE);
    default:
      return {};
  }
}

bool ChromePageInfoUiDelegate::GetSettingsLinkForPermission(
    ContentSettingsType type,
    int* text_id,
    int* link_id) {
  switch (type) {
    case ContentSettingsType::NOTIFICATIONS:
#if BUILDFLAG(IS_MAC)
      if (web_app::UseNotificationAttributionForWebAppShims() &&
          web_app::WebAppTabHelper::GetAppIdForNotificationAttribution(
              web_contents_)
              .has_value()) {
        *text_id = IDS_PAGE_INFO_NOTIFICATIONS_SYSTEM_SETTINGS_DESCRIPTION;
        *link_id = IDS_PAGE_INFO_SYSTEM_SETTINGS_LINK;
        return true;
      }
#endif
      return false;
    case ContentSettingsType::MEDIASTREAM_CAMERA:
      if (system_permission_settings::IsDenied(type)) {
        *text_id = IDS_PAGE_INFO_CAMERA_SYSTEM_SETTINGS_DESCRIPTION;
        *link_id = IDS_PAGE_INFO_SETTINGS_OF_A_SYSTEM_LINK;
        return true;
      }
      return false;
    case ContentSettingsType::MEDIASTREAM_MIC:
      if (system_permission_settings::IsDenied(type)) {
        *text_id = IDS_PAGE_INFO_MICROPHONE_SYSTEM_SETTINGS_DESCRIPTION;
        *link_id = IDS_PAGE_INFO_SETTINGS_OF_A_SYSTEM_LINK;
        return true;
      }
      return false;
#if BUILDFLAG(IS_CHROMEOS)
    case ContentSettingsType::GEOLOCATION:
      if (system_permission_settings::IsDenied(type)) {
        *text_id = IDS_PAGE_INFO_LOCATION_SYSTEM_SETTINGS_DESCRIPTION;
        *link_id = IDS_PAGE_INFO_SETTINGS_OF_A_SYSTEM_LINK;
        return true;
      }
      return false;
#endif
    case ContentSettingsType::CLIPBOARD_READ_WRITE:
      if (system_permission_settings::IsDenied(type)) {
        *text_id = IDS_PAGE_INFO_CLIPBOARD_SYSTEM_SETTINGS_DESCRIPTION;
        *link_id = IDS_PAGE_INFO_SETTINGS_OF_A_SYSTEM_LINK;
        return true;
      }
      return false;
    default:
      return false;
  }
}

bool ChromePageInfoUiDelegate::ShouldShowSettingsLinkForPermission(
    const PageInfo::PermissionInfo& permission) {
  if (!permission.setting) {
    return false;
  }
  switch (permission.type) {
    case ContentSettingsType::NOTIFICATIONS:
#if BUILDFLAG(IS_MAC)
      if (web_app::UseNotificationAttributionForWebAppShims()) {
        // If this notification permission is associated with a locally
        // installed web app, the corresponding app shim needs to have system
        // level notification permission for notifications to work. If system
        // permissions are missing, guide the user to system settings to fix
        // this.
        std::optional<webapps::AppId> app_id =
            web_app::WebAppTabHelper::GetAppIdForNotificationAttribution(
                web_contents_);
        if (!app_id.has_value()) {
          return false;
        }

        // If the system permission is already granted, linking to system
        // settings doesn't add anything. If it is not yet determined, only show
        // the link when Chrome's notification permission is actually allowed.
        auto system_permission_status =
            AppShimRegistry::Get()->GetNotificationPermissionStatusForApp(
                *app_id);
        if (system_permission_status ==
            AppShimRegistry::NotificationPermissionStatus::kGranted) {
          return false;
        }
        if (system_permission_status ==
                AppShimRegistry::NotificationPermissionStatus::kNotDetermined &&
            !PageInfoUI::IsToggleOn(permission)) {
          return false;
        }
        return true;
      }
#endif
      return false;
    case ContentSettingsType::MEDIASTREAM_CAMERA:
    case ContentSettingsType::MEDIASTREAM_MIC:
#if BUILDFLAG(IS_CHROMEOS)
    case ContentSettingsType::GEOLOCATION:
#endif
    case ContentSettingsType::CLIPBOARD_READ_WRITE:
      return system_permission_settings::IsDenied(permission.type);
    default:
      return false;
  }
}

void ChromePageInfoUiDelegate::SettingsLinkClicked(
    ContentSettingsType type,
    base::OnceClosure on_system_permission_updated) {
#if BUILDFLAG(IS_MAC)
  if (type == ContentSettingsType::NOTIFICATIONS &&
      MaybeShowSystemPermissionDialogForNotifications(
          std::move(on_system_permission_updated))) {
    return;
  }
#endif
  system_permission_settings::OpenSystemSettings(web_contents_, type);
}

#if BUILDFLAG(IS_MAC)
bool ChromePageInfoUiDelegate::MaybeShowSystemPermissionDialogForNotifications(
    base::OnceClosure on_complete) {
  std::optional<webapps::AppId> app_id =
      web_app::WebAppTabHelper::GetAppIdForNotificationAttribution(
          web_contents_);
  if (!app_id.has_value()) {
    return false;
  }
  if (AppShimRegistry::Get()->GetNotificationPermissionStatusForApp(*app_id) !=
      AppShimRegistry::NotificationPermissionStatus::kNotDetermined) {
    return false;
  }
  if (apps::AppShimManager* app_shim_manager = apps::AppShimManager::Get()) {
    app_shim_manager->ShowNotificationPermissionRequest(
        *app_id,
        base::BindOnce(
            [](base::OnceClosure on_complete,
               mac_notifications::mojom::RequestPermissionResult result) {
              base::UmaHistogramEnumeration(
                  "Notifications.Permissions.AppShim.OSPermissionRequestResult."
                  "FromPageInfo",
                  result);
              if (on_complete) {
                std::move(on_complete).Run();
              }
            },
            std::move(on_complete)));
    return true;
  }
  return false;
}
#endif

bool ChromePageInfoUiDelegate::IsBlockAutoPlayEnabled() {
  return GetProfile()->GetPrefs()->GetBoolean(prefs::kBlockAutoplayEnabled);
}
#endif

content::PermissionResult ChromePageInfoUiDelegate::GetPermissionResult(
    blink::PermissionType permission) {
  return GetProfile()
      ->GetPermissionController()
      ->GetPermissionResultForOriginWithoutContext(
          content::PermissionDescriptorUtil::
              CreatePermissionDescriptorForPermissionType(permission),
          url::Origin::Create(site_url_));
}

std::optional<content::PermissionResult>
ChromePageInfoUiDelegate::GetEmbargoResult(ContentSettingsType type) {
  return permissions::PermissionsClient::Get()
      ->GetPermissionDecisionAutoBlocker(GetProfile())
      ->GetEmbargoResult(site_url_, type);
}

#if !BUILDFLAG(IS_ANDROID)
void ChromePageInfoUiDelegate::OpenMerchantTrustSidePanel(const GURL& url) {
  CHECK(page_info::IsMerchantTrustFeatureEnabled(), base::NotFatalUntil::M162);
  ShowMerchantTrustSidePanel(web_contents_, url);
}
#endif

void ChromePageInfoUiDelegate::GetMerchantTrustInfo(
    page_info::MerchantDataCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  if (!IsSidePanelAvailable(web_contents_)) {
    // SidePanel is only supported in normal browser windows.
    std::move(callback).Run(web_contents_->GetVisibleURL(), std::nullopt);
    return;
  }
#endif
  if (auto* service =
          MerchantTrustServiceFactory::GetForProfile(GetProfile())) {
    service->GetMerchantTrustInfo(web_contents_->GetVisibleURL(),
                                  std::move(callback));
    return;
  }
  std::move(callback).Run(web_contents_->GetVisibleURL(), std::nullopt);
}

void ChromePageInfoUiDelegate::RecordMerchantTrustButtonShown() {
  if (auto* service =
          MerchantTrustServiceFactory::GetForProfile(GetProfile())) {
    service->RecordMerchantTrustInteraction(
        web_contents_->GetVisibleURL(),
        page_info::MerchantTrustInteraction::kPageInfoRowShown);
  }
}

void ChromePageInfoUiDelegate::RecordMerchantTrustSidePanelOpened() {
  if (auto* service =
          MerchantTrustServiceFactory::GetForProfile(GetProfile())) {
    service->RecordMerchantTrustInteraction(
        web_contents_->GetVisibleURL(),
        page_info::MerchantTrustInteraction::kSidePanelOpened);
  }
}

Profile* ChromePageInfoUiDelegate::GetProfile() const {
  return Profile::FromBrowserContext(web_contents_->GetBrowserContext());
}
