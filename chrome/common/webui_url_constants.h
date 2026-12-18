// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Contains constants for WebUI UI/Host/SubPage constants. Anything else go in
// chrome/common/url_constants.h.

#ifndef CHROME_COMMON_WEBUI_URL_CONSTANTS_H_
#define CHROME_COMMON_WEBUI_URL_CONSTANTS_H_

#include <stddef.h>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/strings/cstring_view.h"
#include "build/android_buildflags.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/common/buildflags.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "content/public/common/url_constants.h"
#include "media/media_buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "url/gurl.h"

namespace chrome {

// chrome: components (without schemes) and URLs (including schemes).
// e.g. kChromeUIFooHost = "foo" and kChromeUIFooURL = "chrome://foo/"
// Not all components have corresponding URLs and vice versa. Only add as
// needed.
// Please keep in alphabetical order, with OS/feature specific sections below.
inline constexpr char kChromeUIAboutHost[] = "about";
inline constexpr char kChromeUIAboutURL[] = "chrome://about/";
inline constexpr char kChromeUIAccessCodeCastHost[] = "access-code-cast";
inline constexpr char kChromeUIAccessCodeCastURL[] =
    "chrome://access-code-cast/";
inline constexpr char kChromeUIAccessibilityHost[] = "accessibility";
inline constexpr char kChromeUIAccountSettingsURL[] =
    "chrome://settings/account";
inline constexpr char kChromeUIActorInternalsHost[] = "actor-internals";
inline constexpr char kChromeUIActorOverlayHost[] = "actor-overlay";
inline constexpr char kChromeUIActorOverlayURL[] = "chrome://actor-overlay";
inline constexpr char kChromeUIAddressesPath[] = "/addresses";
inline constexpr char kChromeUIAppIconHost[] = "app-icon";
inline constexpr char kChromeUIAppIconURL[] = "chrome://app-icon/";
inline constexpr char kChromeUIAppLauncherPageHost[] = "apps";
inline constexpr char kChromeUIAppsURL[] = "chrome://apps/";
inline constexpr char kChromeUIAppsWithDeprecationDialogURL[] =
    "chrome://apps?showDeletionDialog=";
inline constexpr char kChromeUIAppsWithForceInstalledDeprecationDialogURL[] =
    "chrome://apps?showForceInstallDialog=";
inline constexpr char kChromeUIAutofillAiPath[] = "/enhancedAutofill";
inline constexpr char kChromeUIAutofillPath[] = "/autofill";
inline constexpr char kChromeUIAutofillInternalsHost[] = "autofill-internals";
#if BUILDFLAG(ENABLE_DICE_SUPPORT) || BUILDFLAG(IS_CHROMEOS)
inline constexpr char kChromeUIBatchUploadHost[] = "batch-upload";
inline constexpr char kChromeUIBatchUploadURL[] = "chrome://batch-upload/";
#endif
inline constexpr char kChromeUIBluetoothInternalsHost[] = "bluetooth-internals";
inline constexpr char kChromeUIBookmarksHost[] = "bookmarks";
inline constexpr char kChromeUIBookmarksURL[] = "chrome://bookmarks/";
inline constexpr char kChromeUICertificateViewerHost[] = "view-cert";
inline constexpr char kChromeUICertificateViewerURL[] = "chrome://view-cert/";
inline constexpr char kChromeUIChromeSigninHost[] = "chrome-signin";
inline constexpr char kChromeUIChromeSigninURL[] = "chrome://chrome-signin/";
inline constexpr char kChromeUIChromeURLsHost[] = "chrome-urls";
inline constexpr char kChromeUIChromeURLsURL[] = "chrome://chrome-urls/";
inline constexpr char16_t kChromeUIChromeURLsURL16[] = u"chrome://chrome-urls/";
inline constexpr char kChromeUIColorPipelineInternalsHost[] =
    "color-pipeline-internals";
inline constexpr char kChromeUIComponentsHost[] = "components";
inline constexpr char kChromeUIConflictsHost[] = "conflicts";
inline constexpr char kChromeUIConnectorsInternalsHost[] =
    "connectors-internals";
inline constexpr char kChromeUIConstrainedHTMLTestHost[] = "constrained-test";
inline constexpr char kChromeUIConstrainedHTMLTestURL[] =
    "chrome://constrained-test/";
inline constexpr char kChromeUIContactInfoPath[] = "/contactInfo";
inline constexpr char kChromeUIContextHubHost[] = "context-hub";
inline constexpr char kChromeUIContextHubURL[] = "chrome://context-hub/";
#if !BUILDFLAG(IS_ANDROID)
inline constexpr char kChromeUIContextualCueingInternalsHost[] =
    "contextual-cueing-internals";
#endif
inline constexpr char kChromeUIContextualTasksHost[] = "contextual-tasks";
inline constexpr char kChromeUIContextualTasksURL[] =
    "chrome://contextual-tasks/";
inline constexpr char kChromeUIContextualTasksToolbarURL[] =
    "chrome://contextual-tasks/toolbar.html";
inline constexpr char kChromeUIContextualTasksGhostLoaderURL[] =
    "chrome://contextual-tasks/ghost_loader.html";
inline constexpr char kChromeUIContentSettingsHost[] = "content-settings";
inline constexpr char kChromeUIContentSettingsURL[] =
    "chrome://settings/content";
inline constexpr char16_t kChromeUICookieSettingsURL[] =
    u"chrome://settings/cookies";
#if !BUILDFLAG(IS_ANDROID)
inline constexpr char kChromeUICraftHost[] = "craft";
#endif
inline constexpr char kChromeUICrashesHost[] = "crashes";
inline constexpr char kChromeUICrashesUrl[] = "chrome://crashes";
inline constexpr char kChromeUICreditsHost[] = "credits";
inline constexpr char kChromeUICreditsURL[] = "chrome://credits/";
inline constexpr char16_t kChromeUICreditsURL16[] = u"chrome://credits/";
inline constexpr char kChromeUICriticalActionsInternalsHost[] =
    "critical-actions-internals";
inline constexpr char kChromeUICriticalActionsInternalsURL[] =
    "chrome://critical-actions-internals/";
inline constexpr char kChromeUICrossDeviceSigninQrBubbleHost[] =
    "cross-device-signin-qr-bubble";
inline constexpr char kChromeUICrossDeviceSigninQrBubbleURL[] =
    "chrome://cross-device-signin-qr-bubble/";
inline constexpr char kChromeUICustomizeChromeSidePanelHost[] =
    "customize-chrome-side-panel.top-chrome";
inline constexpr char kChromeUICustomizeChromeSidePanelURL[] =
    "chrome://customize-chrome-side-panel.top-chrome";
inline constexpr char kChromeUIDataSharingInternalsHost[] =
    "data-sharing-internals";
inline constexpr char kChromeUIDefaultHost[] = "version";
inline constexpr char kChromeUIDelayedHangUIHost[] = "delayeduithreadhang";
inline constexpr char kChromeUIDeviceLogHost[] = "device-log";
// TODO(crbug.com/570417844): Finalize the settings URL path with UX/PM
// before launch.
inline constexpr char kChromeUIDeviceTabVisibilitySettingsURL[] =
    "chrome://settings/deviceTabVisibility";
inline constexpr char kChromeUIDevToolsBlankPath[] = "blank";
inline constexpr char kChromeUIDevToolsBundledPath[] = "bundled";
inline constexpr char kChromeUIDevToolsCustomPath[] = "custom";
inline constexpr char kChromeUIDevToolsHost[] = "devtools";
inline constexpr char kChromeUIDevToolsRemoteHost[] = "devtools-remote";
inline constexpr char kChromeUIDevToolsRemotePath[] = "remote";
inline constexpr char kChromeUIDevToolsURL[] =
    "devtools://devtools/bundled/inspector.html";
inline constexpr char kChromeUIDiceWebSigninInterceptChromeSigninSubPage[] =
    "chrome-signin";
inline constexpr char kChromeUIDiceWebSigninInterceptChromeSigninURL[] =
    "chrome://signin-dice-web-intercept/chrome-signin";
inline constexpr char kChromeUIDiceWebSigninInterceptHost[] =
    "signin-dice-web-intercept";
inline constexpr char kChromeUIDiceWebSigninInterceptURL[] =
    "chrome://signin-dice-web-intercept/";
inline constexpr char kChromeUIDownloadInternalsHost[] = "download-internals";
inline constexpr char kChromeUIDownloadsHost[] = "downloads";
inline constexpr char kChromeUIDownloadsURL[] = "chrome://downloads/";
inline constexpr char kChromeUIDrivePickerHostHost[] = "drive-picker-host";
inline constexpr char kChromeUIDrivePickerHostURL[] =
    "chrome://drive-picker-host/";
inline constexpr char kChromeUIDrivePickerHostUntrustedURL[] =
    "chrome-untrusted://drive-picker-host/";
inline constexpr char kChromeUIEDUCoexistenceLoginURLV2[] =
    "chrome://chrome-signin/edu-coexistence";
inline constexpr char kChromeUIExtensionIconHost[] = "extension-icon";
inline constexpr char kChromeUIExtensionIconURL[] = "chrome://extension-icon/";
inline constexpr char kChromeUIExtensionsHost[] = "extensions";
inline constexpr char kChromeUIExtensionsInternalsHost[] =
    "extensions-internals";
inline constexpr char kChromeUIExtensionsURL[] = "chrome://extensions/";
inline constexpr char kChromeUIExtensionsZeroStatePromoHost[] =
    "extensions-zero-state";
inline constexpr char kChromeUIExtensionsZeroStatePromoURL[] =
    "chrome://extensions-zero-state";
inline constexpr char kChromeUIFamilyLinkUserInternalsHost[] =
    "family-link-user-internals";
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
inline constexpr char kChromeUIFeatureShowcaseHost[] = "feature-showcase";
inline constexpr char kChromeUIFeatureShowcaseURL[] =
    "chrome://feature-showcase/";
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
inline constexpr char kChromeUIFavicon2Host[] = "favicon2";
inline constexpr char kChromeUIFaviconHost[] = "favicon";
inline constexpr char kChromeUIFaviconURL[] = "chrome://favicon/";
inline constexpr char kChromeUIFeedbackHost[] = "feedback";
inline constexpr char kChromeUIFeedbackURL[] = "chrome://feedback/";
inline constexpr char kChromeUIFeedbackReportUnsafeSiteURL[] =
    "chrome://feedback/report-unsafe-site";
inline constexpr char kChromeUIFileiconURL[] = "chrome://fileicon/";
inline constexpr char kChromeUIFlagsHost[] = "flags";
inline constexpr char kChromeUIFlagsURL[] = "chrome://flags/";
inline constexpr char16_t kChromeUIFlagsURL16[] = u"chrome://flags/";
inline constexpr char kChromeUIGCMInternalsHost[] = "gcm-internals";
inline constexpr char kChromeUIGlicHost[] = "glic";
inline constexpr char kChromeUIGlicURL[] = "chrome://glic/";
inline constexpr char kChromeUIGlicOverlayURL[] = "chrome://glic/overlay";
inline constexpr char kChromeUIGlicUntrustedHost[] = "glic";
inline constexpr char kChromeUIGlicUntrustedURL[] = "chrome-untrusted://glic/";
inline constexpr char kChromeUIGlicSelectionOverlayURL[] =
    "chrome-untrusted://glic/selection-overlay/";
inline constexpr char kChromeUIGlicExperimentalOptInHost[] =
    "glic-experimental-opt-in";
inline constexpr char kChromeUIGlicExperimentalOptInURL[] =
    "chrome://glic-experimental-opt-in";
inline constexpr char kChromeUIGlicTabPickerHost[] = "glic-tab-picker";
inline constexpr char kChromeUIGlicTabPickerURL[] = "chrome://glic-tab-picker/";
inline constexpr char kChromeUIHangUIHost[] = "uithreadhang";
inline constexpr char kChromeUIHelpHost[] = "help";
inline constexpr char kChromeUIHelpURL[] = "chrome://help/";
inline constexpr char kChromeUIHistoryHost[] = "history";
inline constexpr char kChromeUIHistorySyncedTabs[] = "/syncedTabs";
inline constexpr char kChromeUIHistoryURL[] = "chrome://history/";
inline constexpr char16_t kChromeUIHistoryURL16[] = u"chrome://history/";
inline constexpr char kChromeUIInfobarInternalsHost[] = "infobar-internals";
inline constexpr char kChromeUIImageHost[] = "image";
inline constexpr char kChromeUIImageURL[] = "chrome://image/";
inline constexpr char kChromeUIInspectHost[] = "inspect";
inline constexpr char kChromeUIInspectURL[] = "chrome://inspect/";
inline constexpr char kChromeUIInternalDebugPagesDisabledHost[] =
    "debug-webuis-disabled";
inline constexpr char kChromeUIInternalDebugPagesDisabledURL[] =
    "chrome://debug-webuis-disabled/";
inline constexpr char kChromeUIInternalsHost[] = "internals";
inline constexpr char kChromeUIInterstitialHost[] = "interstitials";
inline constexpr char kChromeUIInterstitialURL[] = "chrome://interstitials/";
inline constexpr char kChromeUIIwaDevHost[] = "iwa-dev";
inline constexpr char kChromeUILensOverlayHost[] = "lens-overlay";
inline constexpr char kChromeUILensOverlayUntrustedURL[] =
    "chrome-untrusted://lens-overlay/";
inline constexpr char kChromeUILocalStateHost[] = "local-state";
inline constexpr char kChromeUILocalStateURL[] = "chrome://local-state";
inline constexpr char kChromeUILocationInternalsHost[] = "location-internals";
inline constexpr char kChromeUIManagementHost[] = "management";
inline constexpr char kChromeUIManagementURL[] = "chrome://management";
inline constexpr char16_t kChromeUIManagementURL16[] = u"chrome://management";
inline constexpr char kChromeUIMediaEngagementHost[] = "media-engagement";
inline constexpr char kChromeUIMediaRouterInternalsHost[] =
    "media-router-internals";
inline constexpr char kChromeUIMetricsInternalsHost[] = "metrics-internals";
inline constexpr char kChromeUINetExportHost[] = "net-export";
inline constexpr char kChromeUINetInternalsHost[] = "net-internals";
inline constexpr char kChromeUINetInternalsURL[] = "chrome://net-internals/";
inline constexpr char kChromeUINewTabHost[] = "newtab";
inline constexpr char kChromeUINewTabFooterHost[] = "newtab-footer";
inline constexpr char kChromeUINewTabPageHost[] = "new-tab-page";
inline constexpr char kChromeUINewTabPageThirdPartyHost[] =
    "new-tab-page-third-party";
inline constexpr char kChromeUINewTabPageThirdPartyURL[] =
    "chrome://new-tab-page-third-party/";
inline constexpr char kChromeUINewTabPageURL[] = "chrome://new-tab-page/";
const GURL& ChromeUINewTabPageURLAsGURL();
inline constexpr char kChromeUINewTabURL[] = "chrome://newtab/";
const GURL& ChromeUINewTabURLAsGURL();
inline constexpr char kChromeUINewTabFooterURL[] = "chrome://newtab-footer/";
inline constexpr char kChromeUIUntrustedNtpMicrosoftAuthHost[] =
    "ntp-microsoft-auth";
inline constexpr char kChromeUIUntrustedNtpMicrosoftAuthURL[] =
    "chrome-untrusted://ntp-microsoft-auth/";
inline constexpr char kChromeUINTPTilesInternalsHost[] = "ntp-tiles-internals";
inline constexpr char kChromeUIOmniboxEverywhereHost[] = "omnibox-everywhere";
inline constexpr char kChromeUIOmniboxEverywhereURL[] =
    "chrome://omnibox-everywhere/";
inline constexpr char kChromeUIOmniboxInternalsAimEligibilityPage[] =
    "omnibox-internals/aim-eligibility";
inline constexpr char kChromeUIOmniboxInternalsHost[] = "omnibox-internals";
inline constexpr char kChromeUIOmniboxInternalsURL[] =
    "chrome://omnibox-internals/";
inline constexpr char kChromeUIOmniboxPopupHost[] = "omnibox-popup.top-chrome";
inline constexpr char kChromeUIOmniboxPopupURL[] =
    "chrome://omnibox-popup.top-chrome/";
inline constexpr char kChromeUIOmniboxPopupAimURL[] =
    "chrome://omnibox-popup.top-chrome/omnibox_popup_aim.html";
inline constexpr char kChromeUIOrganizerPanelHost[] =
    "organizer-panel.top-chrome";
inline constexpr char kChromeUIOrganizerPanelURL[] =
    "chrome://organizer-panel.top-chrome/";
inline constexpr char kChromeUIOnDeviceTranslationInternalsHost[] =
    "on-device-translation-internals";
inline constexpr char kChromeUIPageActionInternalsHost[] =
    "page-action-internals";
inline constexpr char kChromeUIPageActionInternalsURL[] =
    "chrome://page-action-internals/";
inline constexpr char kChromeUIPasswordManagerCheckupURL[] =
    "chrome://password-manager/checkup?start=true";
inline constexpr char kChromeUIPasswordManagerInternalsHost[] =
    "password-manager-internals";
inline constexpr char kChromeUIPasswordManagerSettingsURL[] =
    "chrome://password-manager/settings";
inline constexpr char kChromeUIPasswordManagerURL[] =
    "chrome://password-manager";
inline constexpr char kChromeUiPasswordChangeUrl[] =
    "chrome://password-manager/settings/password-change";
inline constexpr char kChromeUIPolicyHost[] = "policy";
inline constexpr char kChromeUIPolicyLogsURL[] = "chrome://policy/logs";
inline constexpr char kChromeUIPolicyTestURL[] = "chrome://policy/test";
inline constexpr char kChromeUIPolicyURL[] = "chrome://policy/";
inline constexpr char kChromeUIPredictorsHost[] = "predictors";
inline constexpr char kChromeUIPrefsInternalsHost[] = "prefs-internals";
inline constexpr char kChromeUIPrintURL[] = "chrome://print/";
inline constexpr char16_t kChromeUIPrivacySandboxFledgeURL[] =
    u"chrome://settings/adPrivacy/sites";
inline constexpr char16_t kChromeUIPrivacySandboxManageTopicsLearnMoreURL[] =
    u"https://support.google.com/chrome?p=ad_privacy";
inline constexpr char16_t kChromeUIPrivacySandboxTopicsURL[] =
    u"chrome://settings/adPrivacy/interests";
inline constexpr char kChromeUIProfileInternalsHost[] = "profile-internals";
inline constexpr char kChromeUIQuitHost[] = "quit";
inline constexpr char kChromeUIQuitURL[] = "chrome://quit/";
inline constexpr char kChromeUIResetPasswordHost[] = "reset-password";
inline constexpr char kChromeUIResetPasswordURL[] = "chrome://reset-password/";
inline constexpr char kChromeUIRestartHost[] = "restart";
inline constexpr char kChromeUIRestartURL[] = "chrome://restart/";
inline constexpr char kChromeUISavedTabGroupsUnsupportedHost[] =
    "saved-tab-groups-unsupported";
inline constexpr char kChromeUISegmentationInternalsHost[] =
    "segmentation-internals";
inline constexpr char kChromeUISettingsHost[] = "settings";
inline constexpr char16_t kChromeUISettingsHost16[] = u"settings";
inline constexpr char kChromeUISettingsURL[] = "chrome://settings/";
inline constexpr char16_t kChromeUISettingsURL16[] = u"chrome://settings/";
inline constexpr char kChromeUISigninEmailConfirmationHost[] =
    "signin-email-confirmation";
inline constexpr char kChromeUISigninEmailConfirmationURL[] =
    "chrome://signin-email-confirmation";
inline constexpr char kChromeUISigninErrorHost[] = "signin-error";
inline constexpr char kChromeUISigninErrorURL[] = "chrome://signin-error/";
inline constexpr char kChromeUISignInInternalsHost[] = "signin-internals";
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
inline constexpr char kChromeUISignoutConfirmationHost[] =
    "signout-confirmation";
inline constexpr char kChromeUISignoutConfirmationURL[] =
    "chrome://signout-confirmation";
#endif
inline constexpr char kChromeUISiteEngagementHost[] = "site-engagement";
inline constexpr char kChromeUISkillsHost[] = "skills";
inline constexpr char kChromeUISkillsURL[] = "chrome://skills/";
inline constexpr char kChromeUISkillsDialogPath[] = "dialog";
inline constexpr char kChromeUISkillsYourSkillsPath[] = "yourSkills";
inline constexpr char kChromeUISkillsBrowsePath[] = "browse";
inline constexpr char kChromeUISplitViewNewTabPageURL[] =
    "chrome://tab-search.top-chrome/split_new_tab_page.html";
inline constexpr char kChromeUISubresourceFilterInternalsHost[] =
    "subresource-filter-internals";
inline constexpr char kChromeUISuggestInternalsHost[] = "suggest-internals";
inline constexpr char kChromeUISupportToolHost[] = "support-tool";
inline constexpr char kChromeUISyncInternalsHost[] = "sync-internals";
inline constexpr char kChromeUISystemInfoHost[] = "system";
inline constexpr char kChromeUIAiOverlayDialogUntrustedHost[] =
    "ai-overlay-dialog";
inline constexpr char kChromeUIAiOverlayDialogUntrustedURL[] =
    "chrome-untrusted://ai-overlay-dialog/";
inline constexpr char kChromeUITermsHost[] = "terms";
inline constexpr char kChromeUITermsURL[] = "chrome://terms/";
inline constexpr char kChromeUIThemeHost[] = "theme";
inline constexpr char kChromeUIThemeURL[] = "chrome://theme/";
inline constexpr char kChromeUITopChromeDomain[] = "top-chrome";
inline constexpr char kChromeUITranslateInternalsHost[] = "translate-internals";
inline constexpr char kChromeUIUntrustedComposeHost[] = "compose";
inline constexpr char kChromeUIUntrustedComposeUrl[] =
    "chrome-untrusted://compose/";
inline constexpr char kChromeUIUntrustedDataSharingHost[] = "data-sharing";
inline constexpr char kChromeUIUntrustedDataSharingURL[] =
    "chrome-untrusted://data-sharing/";
inline constexpr char kChromeUIUntrustedDataSharingAPIURL[] =
    "chrome-untrusted://data-sharing/data_sharing_api.html";
inline constexpr char kChromeUIUntrustedFavicon2URL[] =
    "chrome-untrusted://favicon2/";
inline constexpr char kChromeUIUntrustedPrintURL[] =
    "chrome-untrusted://print/";
inline constexpr char kChromeUIUntrustedThemeURL[] =
    "chrome-untrusted://theme/";
inline constexpr char kChromeUIUntrustedWebUITestURL[] =
    "chrome-untrusted://webui-test/";
inline constexpr char kChromeUIUsbInternalsHost[] = "usb-internals";
inline constexpr char kChromeUIUserActionsHost[] = "user-actions";
inline constexpr char kChromeUIUserEducationInternalsHost[] =
    "user-education-internals";
inline constexpr char kChromeUIUserEducationInternalsURL[] =
    "chrome://user-education-internals";
inline constexpr char kChromeUIVersionHost[] = "version";
inline constexpr char kChromeUIVersionURL[] = "chrome://version/";
inline constexpr char16_t kChromeUIVersionURL16[] = u"chrome://version/";
inline constexpr char kChromeUIWebRtcLogsHost[] = "webrtc-logs";
inline constexpr char kChromeUIWebuiGalleryHost[] = "webui-gallery";
inline constexpr char kChromeUIWebUITestHost[] = "webui-test";
inline constexpr char kChromeUIWebUIToolbarURL[] =
    "chrome://webui-toolbar.top-chrome";
inline constexpr char kChromeUIWebUIToolbarHost[] = "webui-toolbar.top-chrome";
inline constexpr char kChromeUIWebNNInternalsHost[] = "webnn-internals";
inline constexpr char kChromeUIIndigoInternalsHost[] = "indigo-internals";

#if BUILDFLAG(IS_ANDROID)
inline constexpr char kChromeUIChromeFindsInternalsHost[] =
    "chrome-finds-internals";
inline constexpr char kChromeUIJavaCrashURL[] = "chrome://java-crash/";
inline constexpr char kChromeUINativeBookmarksURL[] =
    "chrome-native://bookmarks/";
inline constexpr char kChromeUINativeNewTabURL[] = "chrome-native://newtab/";
inline constexpr char kChromeUINotificationsInternalsHost[] =
    "notifications-internals";
inline constexpr char kChromeUISnippetsInternalsHost[] = "snippets-internals";
inline constexpr char kChromeUITabStripNtbHost[] = "tabstrip-ntb.top-chrome";
inline constexpr char kChromeUITabStripNtbURL[] =
    "chrome://tabstrip-ntb.top-chrome/";
inline constexpr char kChromeUIWebApksHost[] = "webapks";
#else
inline constexpr char kChromeUIActorTaskSidePanelHost[] =
    "actor-task-side-panel";
inline constexpr char kChromeUIActorTaskSidePanelURL[] =
    "chrome://actor-task-side-panel/";
inline constexpr char kChromeUIAgentPermissionPromptHost[] =
    "agent-permission-prompt";
inline constexpr char kChromeUIAgentPermissionPromptURL[] =
    "chrome://agent-permission-prompt/";
inline constexpr char kChromeUIAgentsFlyoutHost[] = "agents-flyout";
inline constexpr char kChromeUIAppServiceInternalsHost[] =
    "app-service-internals";
inline constexpr char kChromeUIAutofillMlInternalsHost[] =
    "autofill-ml-internals";
inline constexpr char kChromeUIBookmarksSidePanelHost[] =
    "bookmarks-side-panel.top-chrome";
inline constexpr char kChromeUIBookmarksSidePanelURL[] =
    "chrome://bookmarks-side-panel.top-chrome/";
inline constexpr char kChromeUIHistoryClustersSidePanelHost[] =
    "history-clusters-side-panel.top-chrome";
inline constexpr char kChromeUIHistoryClustersSidePanelURL[] =
    "chrome://history-clusters-side-panel.top-chrome/";
inline constexpr char kChromeUILensSidePanelHost[] = "lens";
inline constexpr char kChromeUILensUntrustedSidePanelAPIURL[] =
    "chrome-untrusted://lens/side_panel/side_panel.html";
inline constexpr char kChromeUILensUntrustedSidePanelURL[] =
    "chrome-untrusted://lens/";
inline constexpr char kChromeUIMultistepFilterInternalsHost[] =
    "multistep-filter-internals";
inline constexpr char kChromeUINearbyInternalsHost[] = "nearby-internals";
inline constexpr char kChromeUIOnDeviceInternalsHost[] = "on-device-internals";
inline constexpr char kChromeUIReadLaterHost[] = "read-later";
inline constexpr char kChromeUIReadLaterURL[] = "chrome://read-later/";
// TODO(crbug.com/434151253): Remove once the
// `features::kRemoveReadLaterTopChromeSuffix` kill switch is removed.
inline constexpr char kChromeUIReadLaterTopChromeHost[] =
    "read-later.top-chrome";
inline constexpr char kChromeUIReadLaterTopChromeURL[] =
    "chrome://read-later.top-chrome/";
inline constexpr char kChromeUISearchEngineChoiceHost[] =
    "search-engine-choice";
inline constexpr char kChromeUISearchEngineChoiceURL[] =
    "chrome://search-engine-choice";
inline constexpr char kChromeUISearchEngineSettingsPath[] = "/searchEngines";
inline constexpr char kChromeUISearchSettingsPath[] = "/search";
inline constexpr char kChromeUITabSearchHost[] = "tab-search.top-chrome";
inline constexpr char kChromeUITabSearchURL[] =
    "chrome://tab-search.top-chrome/";
inline constexpr char kChromeUITabsFromOtherDevicesSidePanelHost[] =
    "tabs-from-other-devices";
inline constexpr char kChromeUITabsFromOtherDevicesSidePanelURL[] =
    "chrome://tabs-from-other-devices/";
inline constexpr char kChromeUIUntrustedReadAnythingSidePanelHost[] =
    "read-anything-side-panel.top-chrome";
inline constexpr char kChromeUIUntrustedReadAnythingSidePanelURL[] =
    "chrome-untrusted://read-anything-side-panel.top-chrome/";
inline constexpr char kChromeUIWebAppInternalsHost[] = "web-app-internals";
inline constexpr char kChromeUIWebuiBrowserHost[] = "webui-browser";
inline constexpr char kChromeUIWebuiBrowserURL[] = "chrome://webui-browser/";
inline constexpr char kChromeUIWebUIJsErrorHost[] = "webuijserror";
inline constexpr char kChromeUIWebUIJsErrorURL[] = "chrome://webuijserror/";
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_DESKTOP_ANDROID)
inline constexpr char kChromeUIDiscardsHost[] = "discards";
inline constexpr char kChromeUIDiscardsURL[] = "chrome://discards/";
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
inline constexpr char kChromeUIDefaultBrowserModalURL[] =
    "chrome://default-browser-modal/";
inline constexpr char kChromeUIDefaultBrowserModalHost[] =
    "default-browser-modal";
inline constexpr char kChromeUIWebAppSettingsHost[] = "app-settings";
inline constexpr char kChromeUIWebAppSettingsURL[] = "chrome://app-settings/";
inline constexpr char kChromeUIWhatsNewHost[] = "whats-new";
inline constexpr char kChromeUIWhatsNewURL[] = "chrome://whats-new/";
#endif

#if BUILDFLAG(IS_WIN)
inline constexpr char kChromeUIDefaultBrowserVisualGuidedSetterURL[] =
    "chrome://default-browser/";
inline constexpr char kChromeUIDefaultBrowserVisualGuidedSetterHost[] =
    "default-browser";
#endif

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID)
inline constexpr char kChromeUILinuxProxyConfigHost[] = "linux-proxy-config";
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_ANDROID)
inline constexpr char kChromeUISandboxHost[] = "sandbox";
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
inline constexpr char kChromeUIBrowserSwitchHost[] = "browser-switch";
inline constexpr char kChromeUIBrowserSwitchURL[] = "chrome://browser-switch/";
inline constexpr char kChromeUIIntroDefaultBrowserSubPage[] = "default-browser";
inline constexpr char kChromeUIIntroDefaultBrowserURL[] =
    "chrome://intro/default-browser";
inline constexpr char kChromeUIIntroFinishOrContinueSubPage[] =
    "finish-or-continue";
inline constexpr char kChromeUIIntroHost[] = "intro";
inline constexpr char kChromeUIIntroSignInCelebrationSubPage[] =
    "sign-in-celebration";
inline constexpr char kChromeUIIntroURL[] = "chrome://intro";
inline constexpr char kChromeUIIntroWelcomeSubPage[] = "welcome";
inline constexpr char kChromeUIManagedUserProfileNoticeHost[] =
    "managed-user-profile-notice";
inline constexpr char kChromeUIManagedUserProfileNoticeUrl[] =
    "chrome://managed-user-profile-notice/";
inline constexpr char kChromeUIManagedUserProfileNoticeRefreshURL[] =
    "chrome://managed-user-profile-notice/"
    "managed_user_profile_notice_refresh.html";
inline constexpr char kChromeUIProfileCustomizationHost[] =
    "profile-customization";
inline constexpr char kChromeUIProfileCustomizationURL[] =
    "chrome://profile-customization";
inline constexpr char kChromeUIProfilePickerHost[] = "profile-picker";
inline constexpr char kChromeUIProfilePickerStartupQuery[] = "startup";
inline constexpr char kChromeUIProfilePickerGlicQuery[] = "glic";
inline constexpr char kChromeUIProfilePickerOmniboxEverywhereQuery[] =
    "omnibox-everywhere";
inline constexpr char kChromeUIProfilePickerUrl[] = "chrome://profile-picker/";
inline constexpr char kChromeUIHistorySyncOptinHost[] = "history-sync-optin";
inline constexpr char kChromeUIHistorySyncOptinLoadingPath[] = "loading";
inline constexpr char kChromeUIHistorySyncOptinURL[] =
    "chrome://history-sync-optin/";
inline constexpr char kChromeUIUpdaterHost[] = "updater";
#endif

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
inline constexpr char kChromeUIPrintHost[] = "print";
#endif

#if BUILDFLAG(ENABLE_SESSION_SERVICE)
inline constexpr char kChromeUISessionServiceInternalsPath[] =
    "session-service";
#endif

#if BUILDFLAG(ENTERPRISE_WATERMARK)
inline constexpr char kChromeUIWatermarkHost[] = "watermark";
inline constexpr char kChromeUIWatermarkURL[] = "chrome://watermark/";
#endif

#if BUILDFLAG(ENABLE_SESSION_SERVICE)
inline constexpr char kChromeUITabStripInternalsHost[] = "tab-strip-internals";
#endif

// Settings sub-pages.
//
// NOTE: Add sub page paths to |kChromeSettingsSubPages| in
// chrome_autocomplete_provider_client.cc to be listed by the built-in
// AutocompleteProvider.

inline constexpr char kAccessibilityFontSubPage[] = "accessibility/font";
inline constexpr char kAccessibilitySubPage[] = "accessibility";
inline constexpr char kAccountSubPage[] = "account";
inline constexpr char kAddressesSubPage[] = "addresses";
inline constexpr char kAdPrivacySubPage[] = "adPrivacy";
inline constexpr char kAiAgentsSubPage[] = "ai/agents";
inline constexpr char kAllSitesSettingsSubpage[] = "content/all";
inline constexpr char kAppearanceSubPage[] = "appearance";
inline constexpr char kAutofillSubPage[] = "autofill";
inline constexpr char kAutofillAiSubPage[] = "enhancedAutofill";
inline constexpr char kAutoPictureInPictureSubPage[] =
    "content/autoPictureInPicture";
inline constexpr char kClearBrowserDataSubPage[] = "clearBrowserData";
inline constexpr char kContactInfoSubPage[] = "contactInfo";
inline constexpr char kContentSettingsSubPage[] = "content";
inline constexpr char kCookieSettingsSubPage[] = "cookies";
inline constexpr char kDefaultBrowserSubPage[] = "defaultBrowser";
inline constexpr char kDeviceTabVisibilitySubPage[] = "deviceTabVisibility";
inline constexpr char kDictationSubPage[] = "ai/dictation";
inline constexpr char kDownloadsSubPage[] = "downloads";
inline constexpr char kExperimentalAISettingsSubPage[] = "ai";
inline constexpr char kFileSystemSettingsSubpage[] =
    "content/filesystem/siteDetails";
inline constexpr char kFontsSubPage[] = "fonts";
inline constexpr char kGeneralSubPage[] = "general";
inline constexpr char kGlicSettingsSubpage[] = "ai/gemini";
inline constexpr char kGlicEnterpriseSettingsSubpage[] = "ai/geminienterprise";
inline constexpr char kGlicLoginSettingsSubpage[] = "ai/gemini/login";
inline constexpr char kGoogleServicesSubpage[] = "googleServices";
inline constexpr char kHandlerSettingsSubPage[] = "handlers";
inline constexpr char kHelpSubPage[] = "help";
inline constexpr char kImportDataSubPage[] = "importData";
inline constexpr char kInlineCueMenuSubPage[] = "ai/inlineCueMenu";
inline constexpr char kLanguageOptionsSubPage[] = "languages";
inline constexpr char kLanguagesSubPage[] = "languages/details";
inline constexpr char kManageProfileSubPage[] = "manageProfile";
inline constexpr char kAiHelpMeWriteSubpage[] = "ai/helpMeWrite";
inline constexpr char kOnDeviceSiteDataSubpage[] = "content/siteData";
inline constexpr char kOnStartupSubPage[] = "onStartup";
inline constexpr char kPasskeysSubPage[] = "passkeys";
inline constexpr char kPasswordManagerSubPage[] = "passwords";
inline constexpr char kPaymentsSubPage[] = "payments";
inline constexpr char kIdentityDocsSubPage[] = "identityDocs";
inline constexpr char kTravelSubPage[] = "travel";
inline constexpr char kShoppingSubPage[] = "shopping";
inline constexpr char kOffersAndLoyaltyCardsSubPage[] = "dealsAndRewards";
inline constexpr char kPeopleSubPage[] = "people";
inline constexpr char kPerformanceSubPage[] = "performance";
inline constexpr char kPrivacyGuideSubPage[] = "privacy/guide";
inline constexpr char kPrivacySandboxMeasurementSubpage[] =
    "adPrivacy/measurement";
inline constexpr char kPrivacySubPage[] = "privacy";
inline constexpr char kResetProfileSettingsSubPage[] = "resetProfileSettings";
inline constexpr char kResetSubPage[] = "reset";
inline constexpr char kSafeBrowsingEnhancedProtectionSubPage[] =
    "security?q=enhanced";
inline constexpr char kSafetyCheckSubPage[] = "safetyCheck";
inline constexpr char kSafetyHubSubPage[] = "safetyCheck";
inline constexpr char kSearchEnginesSubPage[] = "searchEngines";
inline constexpr char kSearchSubPage[] = "search";
inline constexpr char kSecurityKeysSubPage[] = "securityKeys";
inline constexpr char kSecuritySubPage[] = "security";
inline constexpr char kSignOutSubPage[] = "signOut";
inline constexpr char kSiteDetailsSubpage[] = "content/siteDetails";
#if BUILDFLAG(IS_ANDROID)
// Android shows settings in a native page rather than the settings WebUI, and
// does not nest the site details page under the content settings page. Keep in
// sync with the route registered in SettingsFragmentRegistry.java.
inline constexpr char kAndroidSiteDetailsSubpage[] = "siteDetails";
#endif  // BUILDFLAG(IS_ANDROID)
inline constexpr char kSiteSettingsAdsSubPage[] = "content/ads";
inline constexpr char kSiteSettingsArSubPage[] = "content/ar";
inline constexpr char kSiteSettingsAutoVerifySubPage[] = "content/autoVerify";
inline constexpr char kSiteSettingsAutomaticDownloadsSubPage[] =
    "content/automaticDownloads";
inline constexpr char kSiteSettingsAutomaticFullscreenSubPage[] =
    "content/automaticFullScreen";
inline constexpr char kSiteSettingsBackgroundSyncSubPage[] =
    "content/backgroundSync";
inline constexpr char kSiteSettingsBluetoothDevicesSubPage[] =
    "content/bluetoothDevices";
inline constexpr char kSiteSettingsBluetoothScanningSubPage[] =
    "content/bluetoothScanning";
inline constexpr char kSiteSettingsCameraSubPage[] = "content/camera";
inline constexpr char kSiteSettingsCapturedSurfaceControlSubPage[] =
    "content/capturedSurfaceControl";
inline constexpr char kSiteSettingsClipboardSubPage[] = "content/clipboard";
inline constexpr char kSiteSettingsFederatedIdentityApiSubPage[] =
    "content/federatedIdentityApi";
inline constexpr char kSiteSettingsFileSystemWriteSubPage[] =
    "content/filesystem";
inline constexpr char kSiteSettingsHandTrackingSubPage[] =
    "content/handTracking";
inline constexpr char kSiteSettingsHidDevicesSubPage[] = "content/hidDevices";
inline constexpr char kSiteSettingsIdleDetectionSubPage[] =
    "content/idleDetection";
inline constexpr char kSiteSettingsImagesSubPage[] = "content/images";
inline constexpr char kSiteSettingsInsecureContentSubPage[] =
    "content/insecureContent";
inline constexpr char kSiteSettingsJavascriptOptimizerSubPage[] = "content/v8";
inline constexpr char kSiteSettingsJavascriptSubPage[] = "content/javascript";
inline constexpr char kSiteSettingsKeyboardLockSubPage[] =
    "content/keyboardLock";
inline constexpr char kSiteSettingsLocalFontsSubPage[] = "content/localFonts";
inline constexpr char kSiteSettingsLocalNetworkSubPage[] =
    "content/localNetwork";
inline constexpr char kSiteSettingsLocationSubPage[] = "content/location";
inline constexpr char kSiteSettingsLoopbackNetworkSubPage[] =
    "content/loopbackNetwork";
inline constexpr char kSiteSettingsMicrophoneSubPage[] = "content/microphone";
inline constexpr char kSiteSettingsMidiDevicesSubPage[] = "content/midiDevices";
inline constexpr char kSiteSettingsNotificationsSubPage[] =
    "content/notifications";
inline constexpr char kSiteSettingsPaymentHandlerSubPage[] =
    "content/paymentHandler";
inline constexpr char kSiteSettingsPdfDocumentsSubPage[] =
    "content/pdfDocuments";
inline constexpr char kSiteSettingsPopupsSubPage[] = "content/popups";
inline constexpr char kSiteSettingsProtectedContentSubPage[] =
    "content/protectedContent";
inline constexpr char kSiteSettingsSensorsSubPage[] = "content/sensors";
inline constexpr char kSiteSettingsSerialPortsSubPage[] = "content/serialPorts";
inline constexpr char kSiteSettingsSmartCardReadersSubPage[] =
    "content/smartCardReaders";
inline constexpr char kSiteSettingsSoundSubPage[] = "content/sound";
inline constexpr char kSiteSettingsStorageAccessSubPage[] =
    "content/storageAccess";
inline constexpr char kSiteSettingsUsbDevicesSubPage[] = "content/usbDevices";
inline constexpr char kSiteSettingsVrSubPage[] = "content/vr";
inline constexpr char kSiteSettingsWebAppInstallationSubPage[] =
    "content/webAppInstallations";
inline constexpr char kSiteSettingsWebPrintingSubPage[] = "content/webPrinting";
inline constexpr char kSiteSettingsWindowManagementSubPage[] =
    "content/windowManagement";
inline constexpr char kSiteSettingsZoomLevelsSubPage[] = "content/zoomLevels";
inline constexpr char kSkillsSubPage[] = "ai/skills";
inline constexpr char kSuggestionsFromGeminiSubPage[] = "enhancedAutofill";
inline constexpr char kSuggestionsSubPage[] = "ai/suggestions";
inline constexpr char kSyncSetupSubPage[] = "syncSetup";
inline constexpr char kSyncSetupAdvancedSubPage[] = "syncSetup/advanced";
inline constexpr char kSystemSubPage[] = "system";
inline constexpr char kTriggeredResetProfileSettingsSubPage[] =
    "triggeredResetProfileSettings";

#if !BUILDFLAG(IS_ANDROID) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
inline constexpr char kChromeUICastFeedbackHost[] = "cast-feedback";
inline constexpr char kChromeUICastFeedbackURL[] = "chrome://cast-feedback";
inline constexpr char kOnDeviceAiSubpage[] = "ai/onDeviceAi";
#endif

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
inline constexpr char kChromeUICertificateManagerDialogURL[] =
    "chrome://certificate-manager";
inline constexpr char kChromeUICertificateManagerHost[] = "certificate-manager";
inline constexpr char kChromeUICertificateRedirectPath[] = "/certificates";
inline constexpr char kChromeUICertificateRedirectURL[] =
    "chrome://settings/certificates";
#endif  // BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)

#if BUILDFLAG(IS_MAC)
inline constexpr char kChromeUIUnexportableKeysInternalsHost[] =
    "unexportable-keys-internals";
#endif  // BUILDFLAG(IS_MAC)

// Extensions sub pages.
inline constexpr char kExtensionConfigureCommandsSubPage[] =
    "configureCommands";

// Gets the hosts/domains that are shown in chrome://chrome-urls.
base::span<const base::cstring_view> ChromeURLHosts();

// Gets the URL strings of "debug" pages which are dangerous and not for general
// consumption.
base::span<const base::cstring_view> ChromeDebugURLs();

}  // namespace chrome

#endif  // CHROME_COMMON_WEBUI_URL_CONSTANTS_H_
