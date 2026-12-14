// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/l10n/test/scoped_resource_bundle_locale.h"

#include <optional>
#include <string>

#include "base/check_is_test.h"
#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "build/build_config.h"
#include "ui/base/resource/resource_bundle.h"

#if !BUILDFLAG(IS_ANDROID)
#include "ui/base/l10n/l10n_util.h"
#endif

namespace ui::test {

// static
std::string ScopedResourceBundleLocale::ReloadLocale(
    const std::string& locale) {
  // `ResourceBundle::ReloadLocaleResources()` calls
  // `l10n_util::GetApplicationLocale()` with `set_icu_locale = true`, which
  // mutates the default ICU locale even when loading the `.pak` file fails.
  // Restore the previous default ICU locale so `ScopedResourceBundleLocale`
  // only changes `ui::ResourceBundle`.
  base::i18n::ScopedDefaultIcuLocale preserve_icu_locale(
      base::i18n::GetDefaultIcuLocale());
#if !BUILDFLAG(IS_ANDROID)
  // Resolve `locale` against the available `.pak` files on disk and reload the
  // resolved locale as is, so reloading works even when
  // `l10n_util::GetApplicationLocale()` ignores `pref_locale` (e.g. on Linux
  // with GLib, or on Apple when a Cocoa locale override is set).
  std::optional<std::string> resolved =
      l10n_util::CheckAndResolveLocale(locale);
  if (!resolved.has_value()) {
    return std::string();
  }
  const std::optional<base::i18n::LanguageTag> resolved_tag =
      base::i18n::GetLanguageTagFromString(*resolved);
  if (!resolved_tag.has_value() ||
      !ui::ResourceBundle::GetSharedInstance().ReloadLocaleResourcesInternal(
          *resolved_tag)) {
    return std::string();
  }
  return *resolved;
#else
  return ui::ResourceBundle::GetSharedInstance().ReloadLocaleResources(locale);
#endif
}

ScopedResourceBundleLocale::ScopedResourceBundleLocale(
    const base::i18n::LanguageTag& locale) {
  CHECK_IS_TEST();
  if (!ui::ResourceBundle::HasSharedInstance()) {
    return;
  }
  prev_locale_ = ui::ResourceBundle::GetSharedInstance().GetLoadedLocale();
#if BUILDFLAG(IS_ANDROID)
  // On Android, `ResourceBundle::LoadLocaleResources()` does not populate
  // `loaded_locale_`, so fall back to the ICU default locale when reloading.
  if (!prev_locale_) {
    prev_locale_ = base::i18n::GetDefaultIcuLocale();
  }
#endif
  if (!prev_locale_) {
    return;
  }
  // If the requested locale's pak file cannot be loaded, fall back to the
  // previous locale so resources remain valid.
  if (ReloadLocale(std::string(locale.tag_string())).empty()) {
    ReloadLocale(std::string(prev_locale_->tag_string()));
    prev_locale_.reset();
  }
}

ScopedResourceBundleLocale::~ScopedResourceBundleLocale() {
  if (prev_locale_ && ui::ResourceBundle::HasSharedInstance()) {
    ReloadLocale(std::string(prev_locale_->tag_string()));
  }
}

}  // namespace ui::test
