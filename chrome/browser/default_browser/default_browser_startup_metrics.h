// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_STARTUP_METRICS_H_
#define CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_STARTUP_METRICS_H_

#include <array>
#include <string_view>

#include "base/time/time.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/installer/util/beacons.h"

namespace default_browser {

// Keys Windows creates or updates when the http/https default changes; the
// default check requires both schemes, and modern Windows 11 builds write to
// `UserChoiceLatest` (and its `ProgId` subkey) without updating legacy
// `UserChoice`.
inline constexpr std::array<std::wstring_view, 6> kUserChoiceKeyPaths = {
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"p\\UserChoice",
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"ps\\UserChoice",
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"p\\UserChoiceLatest",
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"ps\\UserChoiceLatest",
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"p\\UserChoiceLatest\\ProgId",
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"ps\\UserChoiceLatest\\ProgId"};

// Transition between the default-browser state implied by the installer
// beacons and the one observed at this startup.
//
// LINT.IfChange(DefaultBrowserStartupStateTransition)
enum class StartupStateTransition {
  kNoPreviousState = 0,
  kRemainedDefault = 1,
  kRemainedNotDefault = 2,
  kLostDefault = 3,
  kBecameDefault = 4,
  kCurrentStateUnknown = 5,
  kOtherModeIsDefault = 6,
  kMaxValue = kOtherModeIsDefault,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:DefaultBrowserStartupStateTransition)

// Snapshot of the per-user default-browser beacons (null `base::Time` when
// absent). Convenience alias guaranteed to be identical to
// `installer_util::DefaultBrowserBeacons`.
using DefaultBrowserBeacons = installer_util::DefaultBrowserBeacons;

// Returns the initial default-browser beacons captured before the first
// `UpdateDefaultBrowserBeaconWithState()` mutation in this process (or reads
// and caches them from the registry if no mutation has occurred yet).
DefaultBrowserBeacons GetInitialDefaultBrowserBeacons();

// Classifies the transition from the state implied by `beacons` to `current`.
// A FirstNotDefault beacon written after `session_start` was set after this
// process started and is ignored as prior-session state.
StartupStateTransition ClassifyStartupTransition(
    const DefaultBrowserBeacons& beacons,
    base::Time session_start,
    shell_integration::DefaultWebClientState current);

// Classifies against the process creation time and reads the change time only
// for `kLostDefault`.
void RecordStartupStateTransition(
    const DefaultBrowserBeacons& beacons,
    shell_integration::DefaultWebClientState current);

// Records `DefaultBrowser.StartupStateTransition` and, for `kLostDefault`,
// `DefaultBrowser.StartupLostDefault.DaysSinceChange2` (when `change_time` is
// non-null) and `DefaultBrowser.StartupLostDefault.DaysSinceLastWasDefault`
// (when `last_was_default` is non-null).
void RecordStartupStateTransition(StartupStateTransition transition,
                                  base::Time change_time,
                                  base::Time last_was_default,
                                  base::Time now);

// Latest last-write time across `kUserChoiceKeyPaths`. Blocking; null if none
// is readable.
base::Time GetDefaultBrowserChangeTime();

}  // namespace default_browser

#endif  // CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_STARTUP_METRICS_H_
