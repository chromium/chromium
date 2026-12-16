// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/switch_utils.h"

#include <stddef.h>

#include "build/build_config.h"
#include "chrome/common/chrome_switches.h"

#if BUILDFLAG(IS_LINUX)
#include "chrome/browser/lifetime/session_manager_client_linux.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/strings/string_util.h"
#endif  // BUILDFLAG(IS_WIN)

namespace switches {

namespace {

// Switches enumerated here will be removed when a background instance of
// Chrome restarts itself. If your key is designed to only be used once,
// or if it does not make sense when restarting a background instance to
// pick up an automatic update, be sure to add it to this list.
constexpr const char* kSwitchesToRemoveOnAutorestart[] = {
    switches::kApp,
    switches::kAppId,
    switches::kFocus,
    switches::kForceFirstRun,
#if BUILDFLAG(IS_WIN)
    switches::kFromInstaller,
#endif
    switches::kGuest,
    switches::kIncognito,
#if BUILDFLAG(IS_WIN)
    switches::kIsolated,
#endif
    switches::kMakeDefaultBrowser,
    switches::kNoStartupWindow,
#if BUILDFLAG(IS_WIN)
    switches::kNotificationLaunchId,
#endif
    switches::kOmniboxEverywhere,
    switches::kRestoreLastSession,
    switches::kSilentLaunch,
#if BUILDFLAG(IS_LINUX)
    kSmClientIdSwitch,
#endif
#if BUILDFLAG(IS_WIN)
    switches::kStartupForegroundLaunch,
#endif
    switches::kWinJumplistAction};

}  // namespace

void RemoveSwitchesForAutostart(base::CommandLine::SwitchMap* switch_list) {
  for (const char* switch_to_remove : kSwitchesToRemoveOnAutorestart) {
    switch_list->erase(switch_to_remove);
  }

#if BUILDFLAG(IS_WIN)
  // The relaunched browser process shouldn't reuse the /prefetch:# switch of
  // the current process because the process type can change (e.g. a process
  // initially launched in background can be relaunched in foreground).
  static const char kPrefetchSwitchPrefix[] = "prefetch:";
  auto it = switch_list->lower_bound(kPrefetchSwitchPrefix);
  if (it != switch_list->end() &&
      base::StartsWith(it->first, kPrefetchSwitchPrefix,
                       base::CompareCase::SENSITIVE)) {
    switch_list->erase(it);
  }
#endif  // BUILDFLAG(IS_WIN)
}

}  // namespace switches
