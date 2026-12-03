// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/l10n/app_locale.h"

#include <utility>

#include "base/i18n/language_tag.h"
#include "base/i18n/locale_holder.h"
#include "base/no_destructor.h"

namespace ui_l10n {
namespace {

using ::base::i18n::GetKnownLanguageTag;
using ::base::i18n::LanguageTag;
using ::base::i18n::ThreadSafeLocaleHolder;

ThreadSafeLocaleHolder& GetLocaleHolder() {
  static base::NoDestructor<ThreadSafeLocaleHolder> holder(
      []() { return GetKnownLanguageTag("en-US"); }());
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
  GetLocaleHolder().SetLocale(locale);
}

}  // namespace ui_l10n
