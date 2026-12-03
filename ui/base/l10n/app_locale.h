// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_L10N_APP_LOCALE_H_
#define UI_BASE_L10N_APP_LOCALE_H_

#include "base/callback_list.h"
#include "base/component_export.h"

namespace base::i18n {
class LanguageTag;
}
namespace ui::test {
class ScopedApplicationLocale;
}

// Process-wide storage for the application locale, i.e. the locale that the
// UI is displayed in. It is initialized from the platform settings, falling
// back to "en-US", and the default ICU locale is kept in sync with it.
// GetApplicationLocale() and SetApplicationLocale() are safe to call from any
// thread.
namespace ui_l10n {

using OnAppLocaleUpdatedCallbackList =
    base::RepeatingCallbackList<void(const base::i18n::LanguageTag&)>;

class COMPONENT_EXPORT(UI_BASE) AppLocaleSetterKey;

COMPONENT_EXPORT(UI_BASE) base::i18n::LanguageTag GetApplicationLocale();

// `callback` runs synchronously on the thread calling SetApplicationLocale(),
// so it must be cheap and must not call SetApplicationLocale() or this
// function. Registering and destroying subscriptions must happen on a single
// sequence.
COMPONENT_EXPORT(UI_BASE)
base::CallbackListSubscription RegisterOnAppLocaleUpdatedCallback(
    OnAppLocaleUpdatedCallbackList::CallbackType callback);

COMPONENT_EXPORT(UI_BASE)
void SetApplicationLocale(AppLocaleSetterKey,
                          const base::i18n::LanguageTag& locale);

// Passkey that restricts who may call SetApplicationLocale().
class COMPONENT_EXPORT(UI_BASE) AppLocaleSetterKey {
 public:
  ~AppLocaleSetterKey() = default;

 private:
  friend class ui::test::ScopedApplicationLocale;
  AppLocaleSetterKey() = default;
};

}  // namespace ui_l10n

#endif  // UI_BASE_L10N_APP_LOCALE_H_
