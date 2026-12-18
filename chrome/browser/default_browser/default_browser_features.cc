// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_features.h"

#include <array>
#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/common/webui_url_constants.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include <optional>
#include <vector>

#include "base/i18n/language_tag.h"
#include "base/i18n/win/preferred_languages.h"
#include "base/win/windows_version.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "components/application_locale_storage/application_locale_storage.h"
#endif

namespace default_browser {

namespace {

bool IsWin11OrGreater() {
#if BUILDFLAG(IS_WIN)
  return base::win::GetVersion() >= base::win::Version::WIN11;
#else
  return false;
#endif
}

bool IsModalPromptSurface(DefaultBrowserPromptSurface surface) {
  return surface == DefaultBrowserPromptSurface::
                        kModalDialogWithSettingsIllustration ||
         surface == DefaultBrowserPromptSurface::
                        kModalDialogWithoutSettingsIllustration;
}

DefaultBrowserPromptSurface GetConfiguredPromptSurface() {
  if (!IsDefaultBrowserPromptSurfacesEnabled()) {
    return DefaultBrowserPromptSurface::kInfobar;
  }
  return IsWin11OrGreater() ? kDefaultBrowserPromptSurfaceParam.Get()
                            : DefaultBrowserPromptSurface::
                                  kModalDialogWithSettingsIllustration;
}

// Whether `setter_type` can run on this platform. The guided setters require
// the Windows 11 Settings "Default apps" page; `GetDefaultBrowserSetterType()`
// already returns early below Windows 11 to avoid trial activation, so this
// serves as a defensive guard.
bool IsSetterTypeSupported(DefaultBrowserSetterType setter_type) {
  switch (setter_type) {
    case DefaultBrowserSetterType::kShellIntegration:
      return true;
    case DefaultBrowserSetterType::kVisualGuide:
    case DefaultBrowserSetterType::kAnnotatedShellIntegration:
      return IsWin11OrGreater();
  }
  NOTREACHED();
}

}  // namespace

bool IsDefaultBrowserChangedOsNotificationEnabled() {
  return IsWin11OrGreater() &&
         base::FeatureList::IsEnabled(kDefaultBrowserChangedOsNotification);
}

bool IsDefaultBrowserPromptSurfacesEnabled() {
#if BUILDFLAG(IS_WIN)
  // Windows 10 is Chrome's minimum supported Windows version, so the false
  // branch of `IsWin11OrGreater()` targets Windows 10 (and Windows Server
  // 2016-2022, whose version enums also compare below `WIN11`).
  return IsWin11OrGreater()
             ? base::FeatureList::IsEnabled(kDefaultBrowserPromptSurfaces)
             : base::FeatureList::IsEnabled(kDefaultBrowserPromptSurfacesWin10);
#else
  return false;
#endif
}

bool IsDefaultBrowserModalPromptSurfaceEnabled() {
  return IsModalPromptSurface(GetConfiguredPromptSurface());
}

bool IsPerformDefaultBrowserCheckValidationsEnabled() {
  return IsWin11OrGreater() &&
         base::FeatureList::IsEnabled(kPerformDefaultBrowserCheckValidations);
}

bool IsDefaultBrowserModalSticky() {
#if BUILDFLAG(IS_WIN)
  if (!IsWin11OrGreater()) {
    return false;
  }
  // When the visual guided setter is selected, disable sticky modal because
  // the visual guide opens its own dedicated full-tab stage.
  if (GetDefaultBrowserSetterType() == DefaultBrowserSetterType::kVisualGuide) {
    return false;
  }
  return base::FeatureList::IsEnabled(kDefaultBrowserStickyModal) &&
         kIsSticky.Get();
#else
  return false;
#endif
}

bool IsVisualGuidedSetterDockingEnabled() {
#if BUILDFLAG(IS_WIN)
  return base::FeatureList::IsEnabled(kVisualGuidedSetterDocking);
#else
  return false;
#endif
}

bool IsDefaultBrowserMonitorUrlAssociationsEnabled() {
#if BUILDFLAG(IS_WIN)
  return base::FeatureList::IsEnabled(kDefaultBrowserMonitorUrlAssociations);
#else
  return false;
#endif
}

DefaultBrowserPromptSurface GetDefaultBrowserPromptSurface() {
  DefaultBrowserPromptSurface prompt_surface = GetConfiguredPromptSurface();
  // Only query `kDefaultBrowserStickyModal` for a modal dialog on Windows 11+
  // so only clients that can be shown the sticky modal are enrolled.
  if (IsWin11OrGreater() && IsModalPromptSurface(prompt_surface) &&
      base::FeatureList::IsEnabled(kDefaultBrowserStickyModal)) {
    prompt_surface =
        kWithSettingsIllustration.Get()
            ? DefaultBrowserPromptSurface::kModalDialogWithSettingsIllustration
            : DefaultBrowserPromptSurface::
                  kModalDialogWithoutSettingsIllustration;
  }
#if BUILDFLAG(IS_WIN)
  // The modal prompt surface with settings illustration features an OS-level
  // diagram of Windows Settings with text in English. Because the visual UI
  // in Windows Settings reflects the user's primary Windows OS display language
  // (rather than Chrome's browser UI locale), display the illustration only
  // when the Windows display language is English. For non-English Windows UI
  // locales, fall back to the self-contained illustration-free modal dialog.
  if (prompt_surface ==
      DefaultBrowserPromptSurface::kModalDialogWithSettingsIllustration) {
    // When the visual guided setter is selected, use the illustration-free
    // modal dialog because guidance is provided by the visual guide instead
    // of an inline illustration.
    if (GetDefaultBrowserSetterType() ==
        DefaultBrowserSetterType::kVisualGuide) {
      return DefaultBrowserPromptSurface::
          kModalDialogWithoutSettingsIllustration;
    }

    std::optional<base::i18n::LanguageTag> os_locale;
    const std::vector<base::i18n::LanguageTag> os_languages =
        base::i18n::GetUserPreferredUILanguageList();
    if (!os_languages.empty()) {
      os_locale = os_languages[0];
    } else if (g_browser_process && g_browser_process->GetFeatures()) {
      os_locale = g_browser_process->GetFeatures()
                      ->application_locale_storage()
                      ->GetTag();
    }

    if (!os_locale.has_value() || os_locale->language_subtag() != "en") {
      return DefaultBrowserPromptSurface::
          kModalDialogWithoutSettingsIllustration;
    }
  }
#endif

  return prompt_surface;
}

DefaultBrowserSetterType GetDefaultBrowserSetterType() {
  // All non-shell-integration setters require Windows 11; return early so
  // other platforms do not activate `kDefaultBrowserSetterSelection`.
  if (!IsWin11OrGreater()) {
    return DefaultBrowserSetterType::kShellIntegration;
  }
  if (!base::FeatureList::IsEnabled(kDefaultBrowserSetterSelection)) {
    return DefaultBrowserSetterType::kShellIntegration;
  }

  const DefaultBrowserSetterType setter_type = kDefaultBrowserSetterParam.Get();
  // Fall back to the setter that runs everywhere.
  if (!IsSetterTypeSupported(setter_type)) {
    return DefaultBrowserSetterType::kShellIntegration;
  }
  return setter_type;
}

GURL GetDefaultBrowserVisualGuideURL() {
#if BUILDFLAG(IS_WIN)
  return GURL(kDefaultBrowserVisualGuideUrlParam.Get());
#else
  return GURL();
#endif
}

BASE_FEATURE(kDefaultBrowserPromptSurfaces, base::FEATURE_ENABLED_BY_DEFAULT);

constexpr inline auto kDefaultBrowserPromptSurfaceOptions =
    std::to_array<base::FeatureParam<DefaultBrowserPromptSurface>::Option>({
        {DefaultBrowserPromptSurface::kInfobar, "infobar"},
        {DefaultBrowserPromptSurface::kBubbleDialog, "bubble_dialog"},
        {DefaultBrowserPromptSurface::kModalDialogWithSettingsIllustration,
         "modal_dialog_with_settings_illustration"},
        {DefaultBrowserPromptSurface::kModalDialogWithoutSettingsIllustration,
         "modal_dialog_without_settings_illustration"},
    });

BASE_FEATURE_ENUM_PARAM(
    DefaultBrowserPromptSurface,
    kDefaultBrowserPromptSurfaceParam,
    &kDefaultBrowserPromptSurfaces,
    "prompt_surface",
    DefaultBrowserPromptSurface::kModalDialogWithSettingsIllustration,
    kDefaultBrowserPromptSurfaceOptions);

BASE_FEATURE(kDefaultBrowserPromptSurfacesWin10,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDefaultBrowserStickyModal, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool, kIsSticky, &kDefaultBrowserStickyModal, true);

BASE_FEATURE_PARAM(bool,
                   kWithSettingsIllustration,
                   &kDefaultBrowserStickyModal,
                   false);

BASE_FEATURE(kPerformDefaultBrowserCheckValidations,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDefaultBrowserChangedOsNotification,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDefaultBrowserSetterSelection, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kVisualGuidedSetterDocking, base::FEATURE_DISABLED_BY_DEFAULT);

constexpr inline auto kDefaultBrowserSetterSelectionOption =
    std::to_array<base::FeatureParam<DefaultBrowserSetterType>::Option>(
        {{DefaultBrowserSetterType::kShellIntegration, "shell_integration"},
         {DefaultBrowserSetterType::kVisualGuide, "visual_guide"},
         {DefaultBrowserSetterType::kAnnotatedShellIntegration,
          "annotated_shell_integration"}});

BASE_FEATURE_ENUM_PARAM(DefaultBrowserSetterType,
                        kDefaultBrowserSetterParam,
                        &kDefaultBrowserSetterSelection,
                        "setter_option",
                        DefaultBrowserSetterType::kShellIntegration,
                        kDefaultBrowserSetterSelectionOption);

#if BUILDFLAG(IS_WIN)
BASE_FEATURE_PARAM(std::string,
                   kDefaultBrowserVisualGuideUrlParam,
                   &kDefaultBrowserSetterSelection,
                   chrome::kChromeUIDefaultBrowserVisualGuidedSetterURL);
#endif

BASE_FEATURE_PARAM(base::TimeDelta,
                   kFindSettingsTimeout,
                   &kDefaultBrowserSetterSelection,
                   base::Seconds(5));

BASE_FEATURE(kDefaultBrowserMonitorUrlAssociations,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kMonitorDebounceDelay,
                   &kDefaultBrowserMonitorUrlAssociations,
                   base::Milliseconds(400));

}  // namespace default_browser
