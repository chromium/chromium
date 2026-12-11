// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_extension_strings.h"

#include "base/i18n/language_tag.h"
#include "base/i18n/legacy_language_tag_helpers.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/webui/web_ui_util.h"

namespace extensions {

base::DictValue GetGlicExtensionStrings() {
  base::DictValue dict;
  dict.Set("tabPickerShareTabsLabel",
           l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_SHARE_TABS_LABEL));
  dict.Set("tabPickerSharedTabsCountLabel",
           l10n_util::GetStringFUTF16(
               IDS_GLIC_TAB_PICKER_SHARED_TABS_COUNT_LABEL, u"{count}"));
  dict.Set("tabPickerMaxTabsLimitHint",
           l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_MAX_TABS_LIMIT_HINT));
  dict.Set("tabPickerOpenTabsAriaLabel",
           l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_OPEN_TABS_ARIA_LABEL));
  dict.Set("tabPickerSearchPlaceholder",
           l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_SEARCH_PLACEHOLDER));
  dict.Set("tabPickerEmptySearchTitle",
           l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_EMPTY_SEARCH_TITLE));
  dict.Set("tabPickerEmptyTabsTitle",
           l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_EMPTY_TABS_TITLE));

  const base::i18n::LanguageTag application_locale =
      (g_browser_process && g_browser_process->GetFeatures() &&
       g_browser_process->GetFeatures()->application_locale_storage())
          ? g_browser_process->GetFeatures()
                ->application_locale_storage()
                ->GetTag()
          : base::i18n::GetKnownLanguageTag("en-US");
  webui::SetLoadTimeDataDefaults(application_locale, &dict);
  return dict;
}

}  // namespace extensions
