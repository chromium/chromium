// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_FEATURES_H_
#define CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_FEATURES_H_

#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/default_browser/default_browser_setter.h"
#include "url/gurl.h"

namespace default_browser {

enum class DefaultBrowserPromptSurface {
  kInfobar = 0,
  kBubbleDialog = 1,
  kModalDialogWithSettingsIllustration = 2,
  kModalDialogWithoutSettingsIllustration = 3,
};

// Returns whether the default browser changed os notification feature flag is
// enabled.
bool IsDefaultBrowserChangedOsNotificationEnabled();

// Returns whether the experimental default browser prompt surfaces are enabled
// (`kDefaultBrowserPromptSurfaces` on Windows 11+,
// `kDefaultBrowserPromptSurfacesWin10` on Windows 10).
bool IsDefaultBrowserPromptSurfacesEnabled();

// Returns whether a modal dialog default browser prompt surface is enabled
// (with or without settings illustration). On Windows 11+, checks the raw
// surface param of `kDefaultBrowserPromptSurfaces` rather than calling
// `GetDefaultBrowserPromptSurface()` to avoid enrolling clients in
// `kDefaultBrowserStickyModal` before a prompt is shown. On Windows 10, returns
// whether `kDefaultBrowserPromptSurfacesWin10` is enabled.
bool IsDefaultBrowserModalPromptSurfaceEnabled();

// Returns whether default browser check validations are enabled.
bool IsPerformDefaultBrowserCheckValidationsEnabled();

// Returns whether the modal dialog default browser prompt should remain open
// after clicking the confirm action and switch to a retry state on focus
// return. Since this queries `kDefaultBrowserStickyModal`, it must only be
// called once the prompt surface is known to be a modal dialog.
bool IsDefaultBrowserModalSticky();

// Returns whether the visual guided setter docking feature flag is enabled.
bool IsVisualGuidedSetterDockingEnabled();

// Returns whether the Windows default browser monitor should watch parent
// UrlAssociations keys with trailing-edge debouncing.
bool IsDefaultBrowserMonitorUrlAssociationsEnabled();

// Returns the UI surface to use for Default Browser Prompt. Defaults to Infobar
// when the platform's prompt surfaces feature (`kDefaultBrowserPromptSurfaces`
// on Windows 11+, `kDefaultBrowserPromptSurfacesWin10` on Windows 10) is
// disabled.
DefaultBrowserPromptSurface GetDefaultBrowserPromptSurface();

// Returns the type of setter to use for the Default Browser interaction. Below
// Windows 11, returns `kShellIntegration` without querying
// `kDefaultBrowserSetterSelection` (the guided setters are Windows 11 only).
// Also falls back to `kShellIntegration` when the feature is disabled or the
// selected setter is unsupported on this platform.
DefaultBrowserSetterType GetDefaultBrowserSetterType();

// Returns the URL for the visual guided setter.
GURL GetDefaultBrowserVisualGuideURL();

// Enables the default browser prompt surfaces (e.g. invalidation, reprompt).
BASE_DECLARE_FEATURE(kDefaultBrowserPromptSurfaces);

BASE_DECLARE_FEATURE_PARAM(DefaultBrowserPromptSurface,
                           kDefaultBrowserPromptSurfaceParam);

// Enables the default browser modal prompt on Windows 10.
BASE_DECLARE_FEATURE(kDefaultBrowserPromptSurfacesWin10);

// Enables the sticky modal default browser prompt experiment on Windows 11+.
// Only takes effect when `kDefaultBrowserPromptSurfaces` selects a modal dialog
// prompt surface; ignored on Windows 10.
BASE_DECLARE_FEATURE(kDefaultBrowserStickyModal);

// Parameter for whether the modal dialog prompt should remain open (sticky)
// until default is set or dismissed.
BASE_DECLARE_FEATURE_PARAM(bool, kIsSticky);

// Parameter for whether the modal dialog prompt uses the settings illustration.
BASE_DECLARE_FEATURE_PARAM(bool, kWithSettingsIllustration);

// Enables the framework to perform additional checks when detecting default
// browser.
BASE_DECLARE_FEATURE(kPerformDefaultBrowserCheckValidations);

// Enables the framework to show Os Notification when Chrome is no longer the
// default browser.
BASE_DECLARE_FEATURE(kDefaultBrowserChangedOsNotification);

// Enables the framework to support multiple setter. When disabled, the setter
// will default to the the `DefaultBrowserSetterType::kShellIntegration`.
BASE_DECLARE_FEATURE(kDefaultBrowserSetterSelection);

// Enables continuous docking in the visual guided setter.
BASE_DECLARE_FEATURE(kVisualGuidedSetterDocking);

// Switch linked to the flag `kDefaultBrowserSetterSelection` that help to set a
// given setter (e.g. shell_integration, visual_guide).
BASE_DECLARE_FEATURE_PARAM(DefaultBrowserSetterType,
                           kDefaultBrowserSetterParam);

#if BUILDFLAG(IS_WIN)
// Parameter for the URL used by the visual guided setter.
BASE_DECLARE_FEATURE_PARAM(std::string, kDefaultBrowserVisualGuideUrlParam);
#endif

// Parameter for the maximum amount of time we should wait for the Settings
// window.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kFindSettingsTimeout);

// Enables watching parent UrlAssociations registry keys on Windows with
// trailing-edge debouncing.
BASE_DECLARE_FEATURE(kDefaultBrowserMonitorUrlAssociations);

// Trailing-edge debounce delay for coalescing bursts of registry writes under
// UrlAssociations before notifying default browser monitor observers.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kMonitorDebounceDelay);

}  // namespace default_browser

#endif  // CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_FEATURES_H_
