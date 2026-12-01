// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/extensions/file_manager/private_api_strings.h"

#include <memory>
#include <utility>

#include "base/check_deref.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/values.h"
#include "chrome/browser/ash/file_manager/file_manager_string_util.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "extensions/common/extension_l10n_util.h"

namespace extensions {

FileManagerPrivateGetStringsFunction::FileManagerPrivateGetStringsFunction() =
    default;

FileManagerPrivateGetStringsFunction::~FileManagerPrivateGetStringsFunction() =
    default;

ExtensionFunction::ResponseAction FileManagerPrivateGetStringsFunction::Run() {
  const base::i18n::LanguageTag& application_locale =
      g_browser_process->GetFeatures()->application_locale_storage()->GetTag();
  base::DictValue dict = GetFileManagerStrings(application_locale);

  // TODO(danft): Have extension_l10n_util::CurrentLocaleOrDefault() return a
  // base::i18n::LanguageTag.
  const base::i18n::LanguageTag locale =
      base::i18n::GetLanguageTagFromString(
          extension_l10n_util::CurrentLocaleOrDefault())
          .value_or(base::i18n::GetKnownLanguageTag("und"));
  AddFileManagerFeatureStrings(
      locale, application_locale,
      CHECK_DEREF(g_browser_process->variations_service()),
      Profile::FromBrowserContext(browser_context()), &dict);

  return RespondNow(WithArguments(std::move(dict)));
}

}  // namespace extensions
