// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_urls_for_test.h"

#include <string_view>

#include "base/containers/span.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/ttc/core/buildflags.h"
#include "components/bidi_mapper/buildflags.h"
#include "components/on_device_translation/buildflags/buildflags.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "device/vr/buildflags/buildflags.h"
#include "printing/buildflags/buildflags.h"
#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#endif

base::span<const std::string_view> GetChromeUrlsForTest() {
  // Using a hardcoded list because this is used to parameterize tests,
  // and test parameters cannot be generated at runtime from the
  // WebUIConfigMap. The WebUIUrlBrowserTest.UrlsInTestList test validates
  // that all URLs registered in the config map at runtime are added to
  // one of the lists below.
  static constexpr std::string_view kChromeUrls[] = {
#if defined(NDEBUG)
      // TODO(crbug.com/487113801): Investigate why tests are flaky on dbg bots.
      "chrome://accessibility",
#endif
// TODO:(https://crbug.com/40265685): Flakily crashes on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
      "chrome://app-service-internals",
#endif
      "chrome://actor-internals",
      "chrome://actor-overlay",
      "chrome://actor-task-side-panel.top-chrome",
      "chrome://agent-permission-prompt",
      "chrome://agents-flyout.top-chrome",
      "chrome://autofill-ml-internals",
      "chrome://autofill-internals",

      "chrome://batch-upload",

#if BUILDFLAG(ENABLE_BIDI_MAPPER)
      "chrome-untrusted://bidi-mapper",
#endif

      "chrome://bookmarks",
      "chrome://bookmarks-side-panel.top-chrome",
      "chrome://browser-actuator-internals",
      "chrome://certificate-manager",
      "chrome://chrome-urls",
      "chrome://color-pipeline-internals",
      "chrome://commerce-internals",
      "chrome://components",
      "chrome://connection-help",
      "chrome://connection-monitoring-detected",
      "chrome://connectors-internals",
      "chrome://content-settings",
#if !BUILDFLAG(IS_ANDROID)
      "chrome://contextual-cueing-internals",
#endif
      "chrome://context-hub",
#if !BUILDFLAG(IS_ANDROID)
      "chrome://craft",
#endif
      "chrome://crashes",
// TODO(crbug.com/40913109): Re-enable this test
#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)
      "chrome://credits",
#endif
#if !BUILDFLAG(IS_ANDROID)
      "chrome://critical-actions-internals",
#endif
      "chrome://customize-chrome-side-panel.top-chrome",
      "chrome://data-sharing-internals",

#if !BUILDFLAG(IS_CHROMEOS)
      "chrome://default-browser-modal",
#endif

#if BUILDFLAG(IS_WIN)
      "chrome://default-browser",
#endif

      "chrome://debug-webuis-disabled",
      "chrome://device-log",
      "chrome://download-internals",
      "chrome://downloads",
      "chrome://drive-picker-host",
      "chrome://extensions",
      "chrome://extensions-internals",
      "chrome://extensions-zero-state",
      "chrome://family-link-user-internals",
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      "chrome://feature-showcase/?steps=password-manager",
#endif
      "chrome://flags",
      "chrome://gcm-internals",
      "chrome://gpu",
      "chrome://histograms",
      "chrome://history",
      "chrome://history-clusters-side-panel.top-chrome",
      "chrome://indexeddb-internals",
      "chrome://infobar-internals",
#if !BUILDFLAG(IS_ANDROID)
      "chrome://indigo-internals",
#endif
      "chrome://inspect",
#if !BUILDFLAG(IS_ANDROID)
      "chrome://iwa-dev",
#endif
      "chrome://internals/session-service",
      "chrome://interstitials",
      "chrome://interstitials/ssl",
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)
      "chrome://linux-proxy-config",
#endif
      "chrome://location-internals",
      "chrome://local-state",
      "chrome://management",
      "chrome://media-engagement",
      "chrome://media-internals",
      "chrome://media-router-internals",
      "chrome://metrics-internals",
      "chrome://multistep-filter-internals",
      "chrome://net-export",
      "chrome://net-internals",
      "chrome://network-errors",
      "chrome://new-tab-page",
      "chrome://newtab-footer",
      "chrome://new-tab-page-third-party",
      "chrome://newtab",
      "chrome://notebooks-internals",
      "chrome://ntp-tiles-internals",
      "chrome://omnibox-internals",
      "chrome://on-device-internals",

#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION) && !BUILDFLAG(IS_CHROMEOS)
      "chrome://on-device-translation-internals",
#endif

      "chrome://optimization-guide-internals",
#if !BUILDFLAG(IS_ANDROID)
      "chrome://organizer-panel.top-chrome",
      "chrome://page-action-internals",
#endif
      "chrome://password-manager",
      "chrome://password-manager-internals",
      "chrome://policy",
      "chrome://predictors",

  // TODO(crbug.com/511254271): Flaky on some Linux and ChromeOS builders.
#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)
      "chrome://prefs-internals",
#endif

      "chrome://private-ai-internals",
      "chrome://process-internals",
      "chrome://profile-internals",
      "chrome://quota-internals",
      "chrome://read-later",
      "chrome://regional-capabilities-internals",
      "chrome://reset-password",
      "chrome://safe-browsing",
      "chrome://saved-tab-groups-unsupported",
      "chrome://search-engine-choice",
      "chrome://serviceworker-internals",
      "chrome://segmentation-internals",
      "chrome://settings",
      "chrome://shopping-insights-side-panel.top-chrome",
      "chrome://signin-internals",
      "chrome://site-engagement",
      "chrome://subresource-filter-internals",
      "chrome://suggest-internals",
      "chrome://support-tool",
      "chrome://sync-internals",
      "chrome://system",
      "chrome://tab-search.top-chrome",
      "chrome://tab-strip-internals",
      "chrome://tabs-from-other-devices.top-chrome",
      "chrome://terms",
      "chrome://traces",
      "chrome://traces-internals",
      "chrome://tracing",
      "chrome://translate-internals",
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
      "chrome://ttc-internals",
#endif
      "chrome://ukm",
      "chrome://usb-internals",
      "chrome://user-actions",
      "chrome://user-education-internals",
      "chrome://version",
      "chrome://web-app-internals",
      "chrome://webnn-internals",
      "chrome://webrtc-internals",
      "chrome://webrtc-logs",
      "chrome://webui-gallery",

#if BUILDFLAG(ENABLE_VR)
      "chrome://webxr-internals",
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
      "chrome://whats-new",
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      "chrome://cast-feedback",
#endif

#if BUILDFLAG(IS_ANDROID)
      "chrome://chrome-finds-internals",
      "chrome://explore-sites-internals",
      "chrome://internals/notifications",
      "chrome://internals/query-tiles",
      "chrome://snippets-internals",
      "chrome://webapks",
#endif

#if BUILDFLAG(IS_CHROMEOS)
      "chrome://accessory-update",
      "chrome://account-manager-error",
      "chrome://account-migration-welcome",
      "chrome://add-supervision/",
      "chrome://app-disabled",
      "chrome://camera-app/views/main.html",
      "chrome://bluetooth-pairing",
      "chrome://certificate-manager/",
      "chrome://cloud-upload",
      "chrome://connectivity-diagnostics",
      "chrome://crostini-installer",
      "chrome://cryptohome",
      "chrome://diagnostics",
      "chrome://drive-internals",
      "chrome://emoji-picker",
      "chrome://file-manager",
      "chrome://help-app",
      "chrome://multidevice-internals",
      "chrome://multidevice-setup",
      "chrome://nearby",
      "chrome://nearby-internals",
      "chrome://network",
      "chrome://office-fallback",
      "chrome://os-feedback",
      "chrome-untrusted://os-feedback",
      "chrome://os-settings",
      "chrome://parent-access",
      "chrome://password-change",
      "chrome://personalization",
      "chrome://power",
      "chrome://print-management",
      "chrome://proximity-auth/proximity_auth.html",
      "chrome://scanning",
      "chrome://set-time",
      "chrome://shimless-rma",
      "chrome://shortcut-customization",
      "chrome://smb-credentials-dialog",
      "chrome://smb-share-dialog",
      "chrome://urgent-password-expiry-notification",
      "chrome://sys-internals",
#endif
#if !BUILDFLAG(IS_CHROMEOS)
      "chrome://apps",
      "chrome://browser-switch",
      "chrome://browser-switch/internals",
      "chrome://intro",
      "chrome://profile-customization/?debug",
      "chrome://signin-email-confirmation",
#endif
#if !BUILDFLAG(IS_MAC)
      "chrome://sandbox",
#endif  // !BUILDFLAG(IS_MAC)
#if !BUILDFLAG(IS_MAC)
      // TODO(crbug.com/40772380): this test is flaky on mac.
      "chrome://bluetooth-internals",
#endif
#if BUILDFLAG(IS_WIN)
      "chrome://conflicts",
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      "chrome://signin-dice-web-intercept.top-chrome/?debug",
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT) && !BUILDFLAG(IS_CHROMEOS)
      "chrome://signout-confirmation",
#endif
      "chrome://webuijserror",
#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
      "chrome://print",
#endif
  };
  return kChromeUrls;
}

base::span<const std::string_view> GetUntestedChromeUrlsForTest() {
  // Don't add new URLs here unless there's a strong reason for them to be
  // exempted from these basic checks.
  static constexpr std::string_view kChromeUntestedUrls[] = {
      "chrome-untrusted://ai-overlay-dialog",
      "chrome-untrusted://compose",
      "chrome-untrusted://data-sharing",
      "chrome-untrusted://drive-picker-host",
      "chrome-untrusted://lens",
      "chrome-untrusted://lens-overlay",
      "chrome-untrusted://ntp-microsoft-auth",
      "chrome-untrusted://print",
      "chrome-untrusted://read-anything-side-panel.top-chrome",
      "chrome://access-code-cast",
#if !defined(NDEBUG)
      // TODO(crbug.com/487113801): Investigate why tests are flaky on dbg bots.
      "chrome://accessibility",
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      "chrome://cross-device-signin-qr-bubble",
#endif
      "chrome://app-settings",
      "chrome://constrained-test",
      "chrome://contextual-tasks",
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
      // TODO(crbug.com/40913109): Re-enable this test
      "chrome://credits",
#endif
      // TODO(crbug.com/40710256): Test failure due to excessive output.
      "chrome://discards",
      // TODO(crbug.com/487571789): TrustedTypesEnabled test is very flaky.
      "chrome://feedback",
      "chrome://glic",
      "chrome://glic-fre",
      "chrome://glic-experimental-opt-in",
      "chrome://glic-tab-picker",
      "chrome-untrusted://glic",
      "chrome://history-sync-optin",
      // Not a valid URL; only internals/session-service is valid.
      "chrome://internals",
      // Note: Disabled because a DCHECK fires when directly visiting the URL.
      "chrome://managed-user-profile-notice",
      "chrome://omnibox-everywhere.top-chrome",
      "chrome://omnibox-popup.top-chrome",
      "chrome://profile-customization",
#if !BUILDFLAG(IS_CHROMEOS)
      // Only enabled for the System profile, so it cannot be loaded in a
      // regular browser tab.
      "chrome://profile-picker",
#endif
      // TODO(crbug.com/434151253): Remove once the
      // `features::kRemoveReadLaterTopChromeSuffix` kill switch is removed.
      // Disabled by default while the kill switch is enabled.
      "chrome://read-later.top-chrome",
      "chrome://signin-dice-web-intercept.top-chrome",
      "chrome://signin-error",
      "chrome://skills",
      // TODO(crbug.com/40137562): Navigating to chrome://tab-strip and quickly
      // navigating away cause DCHECK failure.
      "chrome://tab-strip.top-chrome",
      "chrome://updater",
      "chrome://view-cert",
      "chrome://watermark",
      "chrome://webui-browser",
      "chrome://webui-toolbar.top-chrome",
#if BUILDFLAG(IS_MAC)
      // TODO(crbug.com/40772380): this test is flaky on mac.
      "chrome://bluetooth-internals",
      // New UI only supported on Mac.
      "chrome://unexportable-keys-internals",
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      // Note: Disabled because a DCHECK fires when directly visiting the URL.
      "chrome://signin-reauth",
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT) && !BUILDFLAG(IS_CHROMEOS)
      // TODO(crbug.com/40250068): Move to list above when TrustedTypes are
      // enabled.
      "chrome://chrome-signin/?reason=5",
      "chrome://chrome-signin",
#endif
#if BUILDFLAG(IS_CHROMEOS)
      "chrome-untrusted://boca-app",
      "chrome-untrusted://camera-app",
      "chrome-untrusted://class-tools-remote-display",
      "chrome-untrusted://crosh",
      "chrome-untrusted://demo-mode-app",
      "chrome-untrusted://eche-app",
      "chrome-untrusted://file-manager",
      "chrome-untrusted://focus-mode-player",
      "chrome-untrusted://help-app",
      "chrome-untrusted://help-app-kids-magazine",
      "chrome-untrusted://mako",
      "chrome-untrusted://media-app",
      // TODO(crbug.com/487122203): Fix the issue (see the bug entry for
      // details) and re-enable the test.
      "chrome-untrusted://projector",
      "chrome-untrusted://projector-annotator",
      "chrome-untrusted://sample-system-web-app",
      "chrome-untrusted://scanner-feedback",
      "chrome-untrusted://terminal",
      "chrome://add-supervision",
      "chrome://app-install-dialog",
      // TODO:(https://crbug.com/40265685): Flakily crashes on ChromeOS.
      "chrome://app-service-internals",
      "chrome://arc-overview-tracing",
      "chrome://arc-power-control",
      "chrome://borealis-credits",
      "chrome://borealis-installer",
      "chrome://borealis-motd",
      "chrome://camera-app",
      // TODO(crbug.com/40250068): Move to list above when TrustedTypes are
      // enabled.
      "chrome://chrome-signin",
      "chrome://class-tools-remote-display",
      "chrome://color-internals",
      // Crashes because message handler is not registered outside of the dialog
      // for confirm password change UI.
      "chrome://confirm-password-change",
      "chrome://crostini-credits",
      "chrome://dlp-internals",
      "chrome://eche-app",
      "chrome://enterprise-reporting",
      "chrome://extended-updates-dialog",
      "chrome://files-internals",
      "chrome://floating-workspace",
      "chrome://focus-mode-media",
      "chrome://graduation",
      "chrome://growth-internals",
      "chrome://healthd-internals",
      "chrome://internet-config-dialog",
      "chrome://internet-detail-dialog",
      "chrome://kerberos-in-browser",
      "chrome://launcher-internals",
      "chrome://local-files-migration",
      "chrome://lock-network",
      "chrome://lock-reauth",
      "chrome://mall",
      "chrome://media-app",
      "chrome://mobilesetup",
      "chrome://notification-tester",
      "chrome://oobe",
      "chrome://os-credits",
      // Needs html path to be valid.
      "chrome://proximity-auth",
      "chrome://recorder-app",
      "chrome://sample-system-web-app",
      "chrome://sanitize",
      "chrome://security-curtain",
      "chrome://sensor-info",
      "chrome://status-area-internals",
      "chrome://vc-background",
      "chrome://vm",
#endif
  };
  return kChromeUntestedUrls;
}
