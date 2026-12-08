// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/chrome_pages.h"

#include <stddef.h>

#include <memory>
#include <string_view>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "build/build_config.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/download/bubble/download_bubble_ui_controller.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/file_system_access/file_system_access_features.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/scoped_tabbed_browser_displayer.h"
#include "chrome/browser/ui/singleton_tabs.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/user_education/show_promo_in_page.h"
#include "chrome/browser/ui/waap/window_creation.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui.h"
#include "chrome/browser/ui/webui/settings/site_settings_helper.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/browser/user_education/tutorial_identifiers.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/commerce/core/commerce_constants.h"
#include "components/data_sharing/public/features.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/privacy_sandbox/privacy_sandbox_features.h"
#include "components/safe_browsing/core/common/safe_browsing_settings_metrics.h"
#include "components/safe_browsing/core/common/safebrowsing_referral_methods.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/tabs/public/tab_interface.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_urls.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/url_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/webui_url_constants.h"
#include "ash/webui/settings/public/constants/routes_util.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/settings_window_manager_chromeos.h"
#include "chromeos/ash/experiences/settings_ui/settings_app_manager.h"
#else
#include "chrome/browser/ui/signin/signin_view_controller.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/webapps/isolated_web_apps/scheme.h"
#endif  //! BUILDFLAG(IS_ANDROID)

using base::UserMetricsAction;

namespace chrome {
namespace {

const char kHashMark[] = "#";

void FocusWebContents(BrowserWindowInterface* browser) {
  auto* const contents = browser->GetTabStripModel()->GetActiveWebContents();
  if (contents) {
    contents->Focus();
  }
}

// Shows |url| in a tab in |browser|. If a tab is already open to |url|,
// ignoring the URL path, then that tab becomes selected. Overwrites the new tab
// page if it is open.
void ShowSingletonTabIgnorePathOverwriteNTP(BrowserWindowInterface* browser,
                                            const GURL& url) {
  ShowSingletonTabOverwritingNTP(browser, url,
                                 NavigateParams::IGNORE_AND_NAVIGATE);
}

void OpenBookmarkManagerForNode(BrowserWindowInterface* browser,
                                int64_t node_id) {
  GURL url = GURL(kChromeUIBookmarksURL)
                 .Resolve(base::StringPrintf(
                     "/?id=%s", base::NumberToString(node_id).c_str()));
  ShowSingletonTabIgnorePathOverwriteNTP(browser, url);
}

#if BUILDFLAG(IS_CHROMEOS) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
void LaunchReleaseNotesImpl(Profile* profile, apps::LaunchSource source) {
  base::RecordAction(UserMetricsAction("ReleaseNotes.ShowReleaseNotes"));
  ash::SystemAppLaunchParams params;
  params.url =
      source == apps::LaunchSource::kFromReleaseNotesNotification
          ? GURL("chrome://help-app/updates?launchSource=version-update")
          : GURL("chrome://help-app/updates");
  params.launch_source = source;
  LaunchSystemWebAppAsync(profile, ash::SystemWebAppType::HELP, params);
}
#endif

// Shows either the help app or the appropriate help page for |source|. If
// |browser| is NULL and the help page is used (vs the app), the help page is
// shown in the last active browser. If there is no such browser, a new browser
// is created.
void ShowHelpImpl(BrowserWindowInterface* browser,
                  Profile* profile,
                  HelpSource source) {
  base::RecordAction(UserMetricsAction("ShowHelpTab"));
#if BUILDFLAG(IS_CHROMEOS) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
  auto app_launch_source = apps::LaunchSource::kUnknown;
  switch (source) {
    case HelpSource::kKeyboard:
      app_launch_source = apps::LaunchSource::kFromKeyboard;
      break;
    case HelpSource::kMenu:
      app_launch_source = apps::LaunchSource::kFromMenu;
      break;
    case HelpSource::kWebUI:
    case HelpSource::kWebUIChromeOS:
      app_launch_source = apps::LaunchSource::kFromOtherApp;
      break;
    default:
      NOTREACHED() << "Unhandled help source "
                   << static_cast<std::underlying_type<HelpSource>::type>(
                          source);
  }

  ash::SystemAppLaunchParams params;
  params.launch_source = app_launch_source;
  LaunchSystemWebAppAsync(profile, ash::SystemWebAppType::HELP, params);
#else
  GURL url;
  switch (source) {
    case HelpSource::kKeyboard:
      url = GURL(kChromeHelpViaKeyboardURL);
      break;
    case HelpSource::kMenu:
      url = GURL(kChromeHelpViaMenuURL);
      break;
    case HelpSource::kWebHID:
      url = GURL(kChooserHidOverviewUrl);
      break;
#if BUILDFLAG(IS_CHROMEOS)
    case HelpSource::kWebUI:
      url = GURL(kChromeHelpViaWebUIURL);
      break;
    case HelpSource::kWebUIChromeOS:
      url = GURL(kChromeOsHelpViaWebUIURL);
      break;
#else
    case HelpSource::kWebUI:
      url = GURL(kChromeHelpViaWebUIURL);
      break;
#endif  // BUILDFLAG(IS_CHROMEOS)
    case HelpSource::kWebUSD:
      url = GURL(kChooserUsbOverviewURL);
      break;
    default:
      NOTREACHED() << "Unhandled help source "
                   << static_cast<std::underlying_type<HelpSource>::type>(
                          source);
  }
  if (browser) {
    ShowSingletonTab(browser, url);
  } else {
    ShowSingletonTab(profile, url);
  }
#endif  // BUILDFLAG(IS_CHROMEOS) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
}

std::string GenerateContentSettingsExceptionsSubPage(ContentSettingsType type) {
  // In MD Settings, the exceptions no longer have a separate subpage.
  // This list overrides the group names defined in site_settings_helper for the
  // purposes of URL generation for MD Settings only. We need this because some
  // of the old group names are no longer appropriate.
  //
  // TODO(crbug.com/40523530): Update the group names defined in
  // site_settings_helper once Options is removed from Chrome. Then this list
  // will no longer be needed.

  static constexpr auto kSettingsPathOverrides =
      base::MakeFixedFlatMap<ContentSettingsType, std::string_view>({
          {ContentSettingsType::AUTOMATIC_DOWNLOADS, "automaticDownloads"},
          {ContentSettingsType::BACKGROUND_SYNC, "backgroundSync"},
          {ContentSettingsType::MEDIASTREAM_MIC, "microphone"},
          {ContentSettingsType::MEDIASTREAM_CAMERA, "camera"},
          {ContentSettingsType::MIDI_SYSEX, "midiDevices"},
          {ContentSettingsType::ADS, "ads"},
          {ContentSettingsType::HID_CHOOSER_DATA, "hidDevices"},
          {ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER, "protectedContent"},
#if BUILDFLAG(ENABLE_SMART_CARD)
          {ContentSettingsType::SMART_CARD_GUARD, "smartCardReaders"},
#endif
          {ContentSettingsType::STORAGE_ACCESS, "storageAccess"},
          {ContentSettingsType::USB_CHOOSER_DATA, "usbDevices"},
          {ContentSettingsType::WEB_PRINTING, "webPrinting"},
          {ContentSettingsType::AUTO_PICTURE_IN_PICTURE,
           "autoPictureInPicture"},
          {ContentSettingsType::INLINE_CUE_MENU, "ai/inlineCueMenu"},
      });

  const std::string_view* override =
      base::FindOrNull(kSettingsPathOverrides, type);
  if (override) {
    if (override->find('/') != std::string_view::npos) {
      return std::string(*override);
    }
    return base::StrCat({kContentSettingsSubPage, "/", *override});
  }
  return base::StrCat({kContentSettingsSubPage, "/",
                       site_settings::ContentSettingsTypeToGroupName(type)});
}

bool SiteGURLIsValid(const GURL& url) {
  url::Origin site_origin = url::Origin::Create(url);
  // TODO(crbug.com/40399136): Site Details should work with file:// urls
  // when this bug is fixed, so add it to the allowlist when that happens.
  return !site_origin.opaque() && (url.SchemeIsHTTPOrHTTPS() ||
                                   url.SchemeIs(extensions::kExtensionScheme)
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
                                   || url.SchemeIs(webapps::kIsolatedAppScheme)
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)
                                  );
}

void ShowSiteSettingsImpl(BrowserWindowInterface* browser,
                          Profile* profile,
                          const GURL& url) {
  // If a valid non-file origin, open a settings page specific to the current
  // origin of the page. Otherwise, open Content Settings.
  constexpr char kParamRequest[] = "site";
  GURL link_destination = GetSettingsUrl(chrome::kContentSettingsSubPage);
  if (SiteGURLIsValid(url)) {
    std::string url_string = url.SchemeIs(webapps::kIsolatedAppScheme)
                                 ? url.spec()
                                 : url::Origin::Create(url).Serialize();
    link_destination = net::AppendQueryParameter(
        GetSettingsUrl(chrome::kSiteDetailsSubpage), kParamRequest, url_string);
  }
  NavigateParams params(profile, link_destination, ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.browser = browser;
  Navigate(&params);
}

void ShowSiteSettingsFileSystemImpl(BrowserWindowInterface* browser,
                                    Profile* profile,
                                    const GURL& url) {
  constexpr char kParamRequest[] = "site";
  GURL link_destination = GetSettingsUrl(chrome::kFileSystemSettingsSubpage);

  // If origin is valid, open a file system site settings page specific to the
  // current origin of the page. Otherwise, open the File System Site Settings
  // page.
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions) &&
      SiteGURLIsValid(url)) {
    // TODO(crbug.com/40946480): Update `origin_string` to remove the encoded
    // trailing slash, once it's no longer required to correctly navigate to
    // file system site settings page for the given origin.
    const std::string origin_string =
        base::StrCat({url::Origin::Create(url).Serialize(), "/"});
    link_destination = net::AppendQueryParameter(link_destination,
                                                 kParamRequest, origin_string);
  }
  NavigateParams params(profile, link_destination, ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.browser = browser;
  Navigate(&params);
}

// Returns an existing tabbed browser or creates one. Returns nullptr if none
// exists and browser window creation is disallowed.
BrowserWindowInterface* GetOrCreateBrowserForProfile(Profile* profile) {
  BrowserWindowInterface* browser =
      ProfileBrowserCollection::GetForProfile(profile)->FindTabbedBrowser();
  if (browser) {
    return browser;
  }
  return waap::CreateBrowserWindowAndRecordCreationSource(
      BrowserWindowCreateParams(profile, true),
      waap::NewWindowCreationSource::kNewEmptyWindow);
}

}  // namespace

void ShowBookmarkManager(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("ShowBookmarkManager"));
  ShowSingletonTabIgnorePathOverwriteNTP(browser, GURL(kChromeUIBookmarksURL));
}

void ShowBookmarkManagerForNode(BrowserWindowInterface* browser,
                                int64_t node_id) {
  base::RecordAction(UserMetricsAction("ShowBookmarkManager"));
  OpenBookmarkManagerForNode(browser, node_id);
}

void ShowHistory(BrowserWindowInterface* browser,
                 const std::string& host_name) {
  // History UI should not be shown in Incognito mode, instead history
  // disclaimer bubble should show up. This also updates the behavior of history
  // keyboard shortcts in Incognito.
  if (browser->GetProfile()->IsOffTheRecord()) {
    BrowserWindow::FromBrowser(browser)->ShowIncognitoHistoryDisclaimerDialog();
    return;
  }

  base::RecordAction(UserMetricsAction("ShowHistory"));
  GURL url = GURL(kChromeUIHistoryURL);
  if (!host_name.empty()) {
    GURL::Replacements replacements;
    std::string query("q=");
    query += base::EscapeQueryParamValue(base::StrCat({"host:", host_name}),
                                         /*use_plus=*/false);
    replacements.SetQueryStr(query);
    url = url.ReplaceComponents(replacements);
  }
  ShowSingletonTabIgnorePathOverwriteNTP(browser, url);
}

void ShowHistory(BrowserWindowInterface* browser) {
  ShowHistory(browser, std::string());
}

void ShowHistorySubPage(BrowserWindowInterface* browser,
                        std::string_view sub_page) {
  ShowSingletonTabIgnorePathOverwriteNTP(browser, GetHistoryUrl(sub_page));
}

void ShowDownloads(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("ShowDownloads"));
#if !BUILDFLAG(IS_CHROMEOS)
  // Hide the download bubble if it is showing, to avoid redundancy with the
  // chrome://downloads page we are about to open.
  auto* browser_window = BrowserWindow::FromBrowser(browser);
  if (browser_window && browser_window->GetDownloadBubbleUIController() &&
      browser_window->GetDownloadBubbleUIController()
          ->GetDownloadDisplayController()) {
    browser_window->GetDownloadBubbleUIController()
        ->GetDownloadDisplayController()
        ->HideBubble();
  }
#endif
  ShowSingletonTabOverwritingNTP(browser, GURL(kChromeUIDownloadsURL));
}

void ShowExtensions(BrowserWindowInterface* browser,
                    const std::string& extension_to_highlight) {
  base::RecordAction(UserMetricsAction("ShowExtensions"));
  GURL url = extensions::util::GetExtensionsPageUrl(extension_to_highlight);
  ShowSingletonTabIgnorePathOverwriteNTP(browser, url);
}

void ShowHelp(BrowserWindowInterface* browser, HelpSource source) {
  ShowHelpImpl(browser, browser->GetProfile(), source);
}

void ShowHelpForProfile(Profile* profile, HelpSource source) {
  ShowHelpImpl(nullptr, profile, source);
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
void ShowChromeTips(BrowserWindowInterface* browser) {
  static const char kChromeTipsURL[] = "https://www.google.com/chrome/tips/";
  ShowSingletonTab(browser, GURL(kChromeTipsURL));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
void ShowChromeWhatsNew(BrowserWindowInterface* browser) {
  ShowSingletonTab(browser, GURL(kChromeUIWhatsNewURL));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

void LaunchReleaseNotes(Profile* profile, apps::LaunchSource source) {
#if BUILDFLAG(IS_CHROMEOS) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
  LaunchReleaseNotesImpl(profile, source);
#endif
}

void ShowChromeEnterpriseReleaseNotes(BrowserWindowInterface* browser) {
  std::string url = base::StrCat(
      {"https://chromeenterprise.google/resources/release-notes/",
       "?utm_source=release-notes-chrome-enterprise",
       "&utm_medium=release-notes",
       "&utm_campaign=release-notes-chrome-enterprise",
       "&utm_term=release-notes-m", version_info::GetMajorVersionNumber()});
  ShowSingletonTab(browser, GURL(url));
}

void ShowBetaForum(BrowserWindowInterface* browser) {
  ShowSingletonTab(browser, GURL(kChromeBetaForumURL));
}

void ShowSlow(BrowserWindowInterface* browser) {
#if BUILDFLAG(IS_CHROMEOS)
  ShowSingletonTab(browser, GURL(ash::kChromeUISlowURL));
#endif
}

GURL GetSettingsUrl(std::string_view sub_page) {
  return GURL(base::StrCat({kChromeUISettingsURL, sub_page}));
}

GURL GetHistoryUrl(std::string_view sub_page) {
  return GURL(kChromeUIHistoryURL).Resolve(kChromeUIHistorySyncedTabs);
}

bool IsTrustedPopupWindowWithScheme(const BrowserWindowInterface* browser,
                                    const std::string& scheme) {
  if (browser->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL ||
      !WindowFeatureController::From(browser)->IsTrustedSource()) {
    return false;
  }
  if (scheme.empty()) {  // Any trusted popup window
    return true;
  }
  content::WebContents* web_contents =
      browser->GetTabStripModel()->GetWebContentsAt(0);
  if (!web_contents) {
    return false;
  }
  GURL url(web_contents->GetURL());
  return url.SchemeIs(scheme);
}

void ShowSettings(BrowserWindowInterface* browser) {
  ShowSettingsSubPage(browser, std::string());
}

void ShowSettingsSubPage(BrowserWindowInterface* browser,
                         std::string_view sub_page) {
#if BUILDFLAG(IS_CHROMEOS)
  ShowSettingsSubPageForProfile(browser->GetProfile(), sub_page);
#else
  ShowSettingsSubPageInTabbedBrowser(browser, sub_page);
#endif
}

void ShowSettingsSubPageForProfile(Profile* profile,
                                   std::string_view sub_page) {
#if BUILDFLAG(IS_CHROMEOS)
  // OS settings sub-pages are handled else where and should never be
  // encountered here.
  DCHECK(!chromeos::settings::IsOSSettingsSubPage(sub_page)) << sub_page;
#endif
  BrowserWindowInterface* browser = GetOrCreateBrowserForProfile(profile);
  if (browser) {
    ShowSettingsSubPageInTabbedBrowser(browser, sub_page);
  }
}

void ShowSettingsSubPageInTabbedBrowser(BrowserWindowInterface* browser,
                                        std::string_view sub_page) {
  base::RecordAction(UserMetricsAction("ShowOptions"));

  // Since the user may be triggering navigation from another UI element such as
  // a menu, ensure the web contents (and therefore the settings page that is
  // about to be shown) is focused. (See crbug.com/41438063 for motivation.)
  FocusWebContents(browser);
  ShowSingletonTabIgnorePathOverwriteNTP(browser, GetSettingsUrl(sub_page));
}

void ShowPageWithPromoForProfile(Profile* profile,
                                 ShowPromoInPage::Params promo_params) {
  BrowserWindowInterface* browser = GetOrCreateBrowserForProfile(profile);
  if (browser) {
    ShowPromoInPage::Start(browser, std::move(promo_params));
  }
}

void ShowContentSettingsExceptions(BrowserWindowInterface* browser,
                                   ContentSettingsType content_settings_type) {
  ShowSettingsSubPage(
      browser, GenerateContentSettingsExceptionsSubPage(content_settings_type));
}

void ShowContentSettingsExceptionsForProfile(
    Profile* profile,
    ContentSettingsType content_settings_type) {
  ShowSettingsSubPageForProfile(
      profile, GenerateContentSettingsExceptionsSubPage(content_settings_type));
}

void ShowSiteSettings(BrowserWindowInterface* browser, const GURL& url) {
  ShowSiteSettingsImpl(browser, browser->GetProfile(), url);
}

void ShowSiteSettings(Profile* profile, const GURL& url) {
  CHECK(profile, base::NotFatalUntil::M162);
  ShowSiteSettingsImpl(nullptr, profile, url);
}

void ShowSiteSettingsFileSystem(BrowserWindowInterface* browser,
                                const GURL& url) {
  ShowSiteSettingsFileSystemImpl(browser, browser->GetProfile(), url);
}

void ShowSiteSettingsFileSystem(Profile* profile, const GURL& url) {
  CHECK(profile, base::NotFatalUntil::M162);
  ShowSiteSettingsFileSystemImpl(nullptr, profile, url);
}

void ShowContentSettings(BrowserWindowInterface* browser,
                         ContentSettingsType content_settings_type) {
  ShowSettingsSubPage(
      browser, base::StrCat({kContentSettingsSubPage, kHashMark,
                             site_settings::ContentSettingsTypeToGroupName(
                                 content_settings_type)}));
}

void ShowClearBrowsingDataDialog(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("ClearBrowsingData_ShowDlg"));
  ShowSettingsSubPage(browser, kClearBrowserDataSubPage);
}

void ShowPasswordManager(BrowserWindowInterface* bwi) {
  base::RecordAction(UserMetricsAction("Options_ShowPasswordManager"));
  // This code is necessary to fix a bug (crbug.com/40269361) during Password
  // Manager Shortcut tutorial flow.
  auto* service =
      UserEducationServiceFactory::GetForBrowserContext(bwi->GetProfile());
  if (service) {
    auto* tutorial_service = service->tutorial_service();
    if (tutorial_service &&
        tutorial_service->IsRunningTutorial(kPasswordManagerTutorialId)) {
      ShowSingletonTab(bwi, GURL(kChromeUIPasswordManagerSettingsURL));
      return;
    }
  }
  ShowSingletonTabIgnorePathOverwriteNTP(bwi,
                                         GURL(kChromeUIPasswordManagerURL));
}

void ShowPasswordManagerSettings(BrowserWindowInterface* bwi) {
  base::RecordAction(UserMetricsAction("Options_ShowPasswordManagerSettings"));
  ShowSingletonTabIgnorePathOverwriteNTP(
      bwi, GURL(kChromeUIPasswordManagerSettingsURL));
}

void ShowPasswordDetailsPage(BrowserWindowInterface* browser,
                             const std::string& password_domain_name) {
  base::RecordAction(
      UserMetricsAction("Options_ShowPasswordDetailsInPasswordManager"));
  std::string url = base::StrCat(
      {GetGooglePasswordManagerSubPageURLStr(), "/", password_domain_name});
  ShowSingletonTabIgnorePathOverwriteNTP(browser, GURL(url));
}

void ShowPasswordCheck(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("Options_ShowPasswordCheck"));
  ShowSingletonTabIgnorePathOverwriteNTP(
      browser, GURL(kChromeUIPasswordManagerCheckupURL));
}

void ShowSafeBrowsingEnhancedProtection(BrowserWindowInterface* browser) {
  safe_browsing::LogShowEnhancedProtectionAction();
  ShowSettingsSubPage(browser, kSafeBrowsingEnhancedProtectionSubPage);
}

void ShowSafeBrowsingEnhancedProtectionWithIph(
    BrowserWindowInterface* browser,
    safe_browsing::SafeBrowsingSettingReferralMethod referral_method) {
#if BUILDFLAG(FULL_SAFE_BROWSING)
  ShowPromoInPage::Params params;
  params.target_url =
      chrome::GetSettingsUrl(chrome::kSafeBrowsingEnhancedProtectionSubPage);
  params.bubble_anchor_id = kEnhancedProtectionSettingElementId;
  params.bubble_arrow = user_education::HelpBubbleArrow::kBottomLeft;
  params.bubble_text = l10n_util::GetStringUTF16(
      IDS_SETTINGS_SAFEBROWSING_ENHANCED_IPH_BUBBLE_TEXT);
  params.close_button_alt_text_id =
      IDS_SETTINGS_SAFEBROWSING_ENHANCED_IPH_BUBBLE_CLOSE_BUTTON_ARIA_LABEL_TEXT;
  base::UmaHistogramEnumeration("SafeBrowsing.EsbPromotionFlow.IphShown",
                                referral_method);
  safe_browsing::LogShowEnhancedProtectionAction();
  ShowPromoInPage::Start(browser, std::move(params));
#endif
}

void ShowImportDialog(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("Import_ShowDlg"));
  ShowSettingsSubPage(browser, kImportDataSubPage);
}

void ShowAboutChrome(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("AboutChrome"));
  ShowSingletonTabIgnorePathOverwriteNTP(browser, GURL(kChromeUIHelpURL));
}

void ShowSearchEngineSettings(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("EditSearchEngines"));
  ShowSettingsSubPage(
      browser, base::FeatureList::IsEnabled(switches::kSearchSettingsUpdate)
                   ? kSearchSubPage
                   : kSearchEnginesSubPage);
}

void ShowWebStore(BrowserWindowInterface* browser,
                  std::string_view utm_source_value) {
  GURL webstore_url = extension_urls::GetNewWebstoreLaunchURL();
  ShowSingletonTabIgnorePathOverwriteNTP(
      browser, extension_urls::AppendUtmSource(webstore_url, utm_source_value));
}

void ShowPrivacySandboxSettings(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("Options_ShowPrivacySandbox"));
  ShowSettingsSubPage(browser, kAdPrivacySubPage);
}

void ShowPrivacySandboxAdMeasurementSettings(BrowserWindowInterface* browser) {
  base::RecordAction(UserMetricsAction("Options_ShowPrivacySandbox"));
  ShowSettingsSubPage(browser, kPrivacySandboxMeasurementSubpage);
}

void ShowAddresses(BrowserWindowInterface* bwi) {
  base::RecordAction(UserMetricsAction("Options_ShowAddresses"));
  ShowSettingsSubPage(bwi, kAddressesSubPage);
}

void ShowContactInfo(BrowserWindowInterface* bwi) {
  base::RecordAction(UserMetricsAction("Options_ShowContactInfo"));
  ShowSettingsSubPage(bwi, kContactInfoSubPage);
}

void ShowPaymentMethods(BrowserWindowInterface* bwi) {
  base::RecordAction(UserMetricsAction("Options_ShowPaymentMethods"));
  ShowSettingsSubPage(bwi, kPaymentsSubPage);
}

void ShowIdentityDocs(BrowserWindowInterface* bwi) {
  base::RecordAction(UserMetricsAction("Options_ShowIdentityDocs"));
  ShowSettingsSubPage(bwi, kIdentityDocsSubPage);
}

void ShowTravel(BrowserWindowInterface* bwi) {
  base::RecordAction(UserMetricsAction("Options_ShowTravel"));
  ShowSettingsSubPage(bwi, kTravelSubPage);
}

void ShowOffersAndLoyaltyCards(BrowserWindowInterface* bwi) {
  base::RecordAction(UserMetricsAction("Options_ShowOffersAndLoyaltyCards"));
  ShowSettingsSubPage(bwi, kOffersAndLoyaltyCardsSubPage);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void ShowEditProfile(BrowserWindowInterface* browser) {
  // Editing the profile is not supported for non-regular profiles.
  if (!browser->GetProfile()->IsRegularProfile()) {
    return;
  }
  if (switches::IsManageProfileDialogEnabled()) {
    SigninViewController::From(browser)->ShowModalProfileCustomizationDialog(
        ProfileCustomizationStyle::kEditProfile);
    return;
  }
  ShowSettingsSubPage(browser, kManageProfileSubPage);
}

void ShowEditProfileForProfile(Profile* profile) {
  if (switches::IsManageProfileDialogEnabled()) {
    base::WeakPtr<BrowserWindowInterface> browser;
    {
      // `ScopedTabbedBrowserDisplayer` ensures minimized windows are restored.
      ScopedTabbedBrowserDisplayer displayer(profile);
      if (!displayer.browser_window_interface()) {
        return;
      }
      browser = displayer.browser_window_interface()->GetWeakPtr();
      if (browser->GetTabStripModel()->empty()) {
        // A new browser has no tab yet, but the dialog needs an active tab.
        ShowSingletonTab(browser.get(), GURL(kChromeUINewTabURL));
      }
    }
    // The browser is restored and shown when `displayer` is destroyed, before
    // the dialog is shown.
    if (browser) {
      ShowEditProfile(browser.get());
    }
    return;
  }
  ShowSettingsSubPageForProfile(profile, kManageProfileSubPage);
}

void ShowEditProfileForWebContents(content::WebContents& web_contents) {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(&web_contents);
  BrowserWindowInterface* browser =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  if (!browser) {
    return;
  }
  ShowEditProfile(browser);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

void ShowEnterpriseManagementPageInTabbedBrowser(
    BrowserWindowInterface* browser) {
  // Management shows in a tab because it has a "back" arrow that takes the
  // user to the Chrome browser about page, which is part of browser settings.
  ShowSingletonTabIgnorePathOverwriteNTP(browser, GURL(kChromeUIManagementURL));
}

void ShowSharedTabGroupActivity(Profile* profile) {
  auto* browser = GetOrCreateBrowserForProfile(profile);
  if (browser) {
    ShowSingletonTab(browser,
                     GURL(data_sharing::features::kActivityLogsURL.Get()));
  }
}

#if !BUILDFLAG(IS_ANDROID)
void ShowWebAppSettingsImpl(BrowserWindowInterface* browser,
                            Profile* profile,
                            const std::string& app_id,
                            web_app::AppSettingsPageEntryPoint entry_point) {
  base::UmaHistogramEnumeration(
      web_app::kAppSettingsPageEntryPointsHistogramName, entry_point);
#if BUILDFLAG(IS_CHROMEOS)
  chrome::SettingsWindowManager::GetInstance()->ShowOSSettings(
      profile, ash::SettingsAppManager::CreateAppManagementPagePath(app_id));
#else
  const GURL link_destination(chrome::kChromeUIWebAppSettingsURL + app_id);
  NavigateParams params(profile, link_destination, ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.browser = browser;
  Navigate(&params);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

void ShowWebAppSettings(BrowserWindowInterface* browser,
                        const std::string& app_id,
                        web_app::AppSettingsPageEntryPoint entry_point) {
  ShowWebAppSettingsImpl(browser, browser->GetProfile(), app_id, entry_point);
}

void ShowWebAppSettings(Profile* profile,
                        const std::string& app_id,
                        web_app::AppSettingsPageEntryPoint entry_point) {
  ShowWebAppSettingsImpl(/*browser=*/nullptr, profile, app_id, entry_point);
}

void ShowSkillsYourSkills(BrowserWindowInterface* browser) {
  ShowSingletonTabIgnorePathOverwriteNTP(
      browser, GURL(kChromeUISkillsURL).Resolve(kChromeUISkillsYourSkillsPath));
}

void ShowSkillsBrowse(BrowserWindowInterface* browser) {
  ShowSingletonTabIgnorePathOverwriteNTP(
      browser, GURL(kChromeUISkillsURL).Resolve(kChromeUISkillsBrowsePath));
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace chrome
