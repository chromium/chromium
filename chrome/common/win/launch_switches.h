// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_COMMON_WIN_LAUNCH_SWITCHES_H_
#define CHROME_COMMON_WIN_LAUNCH_SWITCHES_H_

#include <array>

#include "chrome/common/chrome_switches.h"

namespace chrome {

// SECURITY: Switches listed in this file cross a local trust boundary and can
// be supplied by untrusted same-user processes (via ProcessSingleton
// rendezvous or cold-start launch brokers). Before adding any switch here,
// ensure it cannot expose dangerous capabilities to an untrusted local caller
// (e.g. arbitrary code execution, extension/app loading, arbitrary file writes,
// debugging interfaces, or sandbox weakening). Modifications to this file
// require SECURITY_OWNERS review (enforced via OWNERS).

// Command-line switches allowed when forwarding a launch request to an already
// running browser process via ProcessSingleton rendezvous on Windows. These
// switches are also included in the cold-start allowlist (which adds
// `kAllowedColdStartSwitches` on top).
//
// Stored as a `std::array<const char*, N>` so it lives purely in constexpr
// storage with no `.cc` file and converts directly to `base::span<const char*
// const>` for `base::CommandLine::CopySwitchesFrom()`.
//
// Note: `switches::kSourceSingleArgument` is intentionally excluded here
// because cold-start command-line builders must not accept it from untrusted
// callers (they synthesize it from `--single-argument`). The rendezvous
// receiver preserves it separately for `Launch.Mode2` metrics.
inline constexpr auto kAllowedRendezvousSwitches = std::to_array<const char*>({
    // Profile selection.
    ::switches::kProfileDirectory,
    ::switches::kIgnoreProfileDirectoryIfNotExists,
    ::switches::kProfileEmail,
    ::switches::kCreateProfileEmailIfNotExists,
    // Guest and incognito.
    ::switches::kGuest,
    ::switches::kIncognito,
    // Window and tab control.
    ::switches::kNoStartupWindow,
    ::switches::kSilentLaunch,
    ::switches::kOpenInNewWindow,
    ::switches::kOpenInBackground,
    ::switches::kSameTab,
    ::switches::kWindowName,
    ::switches::kFocus,
    // Rendezvous and startup metrics.
    ::switches::kSourceShortcut,
    ::switches::kSourceShortcutLocation,
    ::switches::kSourceAppId,
    ::switches::kStartupForegroundLaunch,
    // Launching apps and PWAs.
    ::switches::kAppId,
    ::switches::kApp,
    ::switches::kAppLaunchUrlForShortcutsMenuItem,
    ::switches::kAppRunOnOsLoginMode,
    ::switches::kOmniboxEverywhere,
    // Jumplist action.
    ::switches::kWinJumplistAction,
    // Notifications from the action center.
    ::switches::kNotificationLaunchId,
    ::switches::kNotificationInlineReply,
    // Launch methods.
    ::switches::kFromBrowserSwitcher,
    // Policy refresh.
    ::switches::kRefreshPlatformPolicy,
    // Uninstall web app.
    ::switches::kUninstallAppId,
});

// Additional command-line switches allowed only on cold start of a Windows
// browser process. These are not needed on ProcessSingleton rendezvous and are
// stripped by the rendezvous receiver.
//
// Note: Content logging switches (`kEnableLogging`, `kLoggingLevel`,
// `kLogFile`) live in `content/public/common/content_switches.h` (which cannot
// be shared with `chrome/browser` via `static_switches` in component builds)
// and are added directly where cold-start command lines are built.
inline constexpr auto kAllowedColdStartSwitches = std::to_array<const char*>({
    // Restarting browser.
    ::switches::kRestart,
    // Restore last session.
    ::switches::kRestoreLastSession,
    // PWA launcher update check.
    ::switches::kPwaLauncherVersion,
    // Do not de-elevate.
    ::switches::kDoNotDeElevateOnLaunch,
    // Launch methods.
    ::switches::kFromInstaller,
    // Icon related.
    ::switches::kShowIcons,
    ::switches::kHideIcons,
    // Startup timing.
    ::switches::kIsolatedStubStartQpcUs,
    // Uninstall related.
    ::switches::kUninstall,
});

}  // namespace chrome

#endif  // CHROME_COMMON_WIN_LAUNCH_SWITCHES_H_
