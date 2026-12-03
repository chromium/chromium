// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/l10n/app_locale.h"

#include <cstdlib>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/locale_holder.h"
#include "base/i18n/tag_converters.h"
#include "base/no_destructor.h"
#include "base/strings/string_split.h"
#include "build/build_config.h"
#include "ui/base/l10n/chromium_language_matcher.h"
#include "ui/base/resource/resource_bundle.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/i18n/android_locale.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "ui/base/l10n/l10n_util_win.h"
#endif

namespace ui_l10n {
namespace {

using ::base::i18n::GetKnownLanguageTag;
using ::base::i18n::GetLanguageTagFromString;
using ::base::i18n::LanguageTag;
using ::base::i18n::ThreadSafeLocaleHolder;

// Use --lang and the app pref on Windows.  On Linux, only look at the LC_*/LANG
// environment variables.
std::vector<LanguageTag> GetCandidates() {
  std::vector<LanguageTag> candidates;
#if BUILDFLAG(IS_WIN)
  // Try the overridden locale.
  candidates = l10n_util::GetLocaleOverrides();
  if (candidates.empty()) {
    // If no override was set, defer to ICU
    return {base::i18n::GetDefaultIcuLocale()};
  }
#elif BUILDFLAG(IS_ANDROID)
  // On Android, query java.util.Locale for the default locale.
  candidates.push_back(base::i18n::GetAndroidDefaultLocale());
#elif defined(USE_GLIB) && !BUILDFLAG(IS_CHROMEOS)
  for (const char* var_name : {"LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"}) {
    const char* val = std::getenv(var_name);
    if (!val || *val == '\0') {
      continue;
    }
    for (std::string_view candidate : base::SplitStringPiece(
             val, ":", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
      if (std::optional<LanguageTag> language_tag =
              GetLanguageTagFromString(candidate)) {
        candidates.push_back(*std::move(language_tag));
      }
    }
  }
#endif  // BUILDFLAG(IS_WIN)
  return candidates;
}

bool IsResourceBundleLocale(const LanguageTag& locale) {
  return ui::ResourceBundle::LocaleDataPakExists(
      locale, ui::ResourceBundle::Gender::kDefault);
}

std::optional<LanguageTag> CheckAndResolveLocale(const LanguageTag& locale) {
  if (IsResourceBundleLocale(locale)) {
    return locale;
  }

  std::optional<LanguageTag> matched =
      ui_l10n::GetPlatformLanguageMatcher().Match(locale);
  if (!matched || !IsResourceBundleLocale(*matched)) {
    return std::nullopt;
  }
  return matched;
}

// Resolves the best locale from the platform's locale settings (e.g. the
// `LANGUAGE`/`LC_*`/`LANG` environment variables on Linux), evaluated at call
// time: the first candidate for which resources are available, either exactly
// or via a fallback. Returns std::nullopt if no candidate has resources.
std::optional<LanguageTag> GetLocaleFromPlatform() {
  for (const LanguageTag& candidate : GetCandidates()) {
    // If an exact match is found and resource-bundle data on-disk is found, it
    // is returned immediately.
    if (GetPlatformLanguageMatcher().HasExactMatch(candidate) &&
        IsResourceBundleLocale(candidate)) {
      return candidate;
    }

    // Otherwise, the first candidate that resolves to a `ResourceBundle`
    // locale via `CheckAndResolveLocale` is returned.
    if (std::optional<LanguageTag> resolved =
            CheckAndResolveLocale(candidate)) {
      return *resolved;
    }
  }

  return std::nullopt;
}

LanguageTag GetInitialLocale() {
  if (std::optional<LanguageTag> platform_locale = GetLocaleFromPlatform()) {
    return *platform_locale;
  }
  return GetKnownLanguageTag("en-US");
}

}  // namespace

// Declared in base/i18n/icubridge/default_icu_locale.h, where it is a friend of
// `base::i18n::DefaultIcuLocaleSetterKey`. Keeps the default ICU locale in sync
// with the application locale.
void SyncDefaultIcuLocale(const LanguageTag& locale) {
  base::i18n::SetDefaultIcuLocale(base::i18n::DefaultIcuLocaleSetterKey(),
                                  locale);
}

namespace {

// Returns the holder for the process-wide application locale. On first use,
// initializes it from the platform settings and syncs the default ICU locale.
ThreadSafeLocaleHolder& GetLocaleHolder() {
  static base::NoDestructor<ThreadSafeLocaleHolder> holder([] {
    LanguageTag locale = GetInitialLocale();
    SyncDefaultIcuLocale(locale);
    return locale;
  }());
  return *holder;
}

}  // namespace

base::i18n::LanguageTag GetApplicationLocale() {
  return GetLocaleHolder().GetLocale();
}

base::CallbackListSubscription RegisterOnAppLocaleUpdatedCallback(
    OnAppLocaleUpdatedCallbackList::CallbackType callback) {
  return GetLocaleHolder().RegisterOnLocaleChangedCallback(std::move(callback));
}

void SetApplicationLocale(AppLocaleSetterKey,
                          const base::i18n::LanguageTag& locale) {
  ThreadSafeLocaleHolder& holder = GetLocaleHolder();
  SyncDefaultIcuLocale(locale);
  holder.SetLocale(locale);
}

}  // namespace ui_l10n
