// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/win/ui/l10n_util.h"

#include <windows.h>

#include <stddef.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/debug/alias.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/i18n/win/embedded_i18n/language_selector.h"
#include "base/i18n/win/preferred_languages.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/win/current_module.h"
#include "chrome/updater/util/util.h"
#include "chrome/updater/util/win_util.h"
#include "chrome/updater/win/installer/exit_code.h"
#include "chrome/updater/win/ui/resources/updater_installer_strings.h"

namespace updater {
namespace {

constexpr base::i18n::LanguageSelector::LangToOffset kLanguageOffsetPairs[] = {
#define HANDLE_LANGUAGE(l_, o_) {L## #l_, o_},
    DO_LANGUAGES
#undef HANDLE_LANGUAGE
};

size_t GetLanguageOffset(const std::wstring& lang) {
  return base::i18n::LanguageSelector(lang, kLanguageOffsetPairs).offset();
}

}  // namespace

std::wstring GetPreferredLanguage() {
  const std::vector<base::i18n::LanguageTag> languages =
      base::i18n::GetUserPreferredUILanguageList();
  if (languages.empty()) {
    return L"en-us";
  }

  return base::ASCIIToWide(languages[0].tag_string());
}

std::wstring GetLocalizedString(unsigned int base_message_id,
                                std::wstring lang) {
  ::SetLastError(ERROR_SUCCESS);

  if (lang.empty()) {
    lang = GetPreferredLanguage();
  }

  // Map `base_message_id` to the base id for the current install mode.
  const unsigned int message_id = base_message_id + GetLanguageOffset(lang);

  // Use the zero-copy form of `LoadStringW`: passing `cchBufferMax == 0`
  // causes `lpBuffer` to be treated as `LPWSTR*` and receives a pointer to
  // the (non-null-terminated) string image directly in the resource section.
  LPCWSTR str_ptr = nullptr;
  const int str_len = ::LoadStringW(CURRENT_MODULE(), message_id,
                                    reinterpret_cast<LPWSTR>(&str_ptr), 0);
  if (str_len > 0 && str_ptr) {
    return std::wstring(str_ptr, static_cast<size_t>(str_len));
  }
  const DWORD error_code = ::GetLastError();
  base::debug::Alias(&base_message_id);
  base::debug::Alias(&message_id);
  base::debug::Alias(&error_code);
  DEBUG_ALIAS_FOR_CSTR(dbg_lang, base::WideToUTF8(lang).c_str(), 16);
  VLOG(2) << base_message_id << ", " << message_id << ", " << error_code << ", "
          << lang;
  SCOPED_CRASH_KEY_NUMBER("l10_util", "base_message_id", base_message_id);
  SCOPED_CRASH_KEY_NUMBER("l10_util", "message_id", message_id);
  SCOPED_CRASH_KEY_NUMBER("l10_util", "error_code", error_code);
  SCOPED_CRASH_KEY_STRING32("l10_util", "lang", dbg_lang);
  base::debug::DumpWithoutCrashing();
  return std::wstring();
}

LanguageInfo GetLanguageInfo(const std::wstring& lang) {
  const base::i18n::LanguageSelector selector(
      lang.empty() ? GetPreferredLanguage() : lang, kLanguageOffsetPairs);
  // `LanguageTag` canonicalizes aliases such as `iw` to `he`. Keep the embedded
  // key for resource lookup/direction and the canonical tag for HTML.
  const auto mapping =
      std::ranges::find(kLanguageOffsetPairs, selector.offset(),
                        [](const auto& entry) { return entry.second; });
  CHECK(mapping != std::ranges::end(kLanguageOffsetPairs));
  const std::wstring translation(mapping->first);
  // Keep this list in sync when adding embedded RTL translations.
  static constexpr std::wstring_view kRtlTranslations[] = {L"ar", L"fa", L"iw",
                                                           L"ur"};
  return {.translation = translation,
          .language = std::string(selector.selected_translation().tag_string()),
          .is_rtl = std::ranges::contains(kRtlTranslations, translation)};
}

std::wstring GetLocalizedStringF(unsigned int base_message_id,
                                 const std::wstring& replacement,
                                 const std::wstring& lang) {
  return GetLocalizedStringF(base_message_id,
                             std::vector<std::wstring>{replacement}, lang);
}

std::wstring GetLocalizedStringF(unsigned int base_message_id,
                                 std::vector<std::wstring> replacements,
                                 const std::wstring& lang) {
  // Replacements start at index 1 because the implementation of
  // ReplaceStringPlaceholders does i+1, so the first placeholder would be `$1`.
  // A `$0` is considered an invalid placeholder.
  replacements.insert(replacements.begin(), {});
  return base::ReplaceStringPlaceholders(
      GetLocalizedString(base_message_id, lang), replacements, nullptr);
}

std::wstring GetLocalizedMetainstallerErrorString(DWORD exit_code,
                                                  DWORD windows_error,
                                                  const std::wstring& lang) {
#define METAINSTALLER_ERROR_SWITCH_ENTRY(exit_code)                        \
  case std::to_underlying(exit_code):                                      \
    return GetLocalizedStringF(                                            \
        IDS_GENERIC_METAINSTALLER_ERROR_BASE,                              \
        {L#exit_code, windows_error ? GetTextForSystemError(windows_error) \
                                    : std::wstring()},                     \
        lang)

  switch (exit_code) {
    METAINSTALLER_ERROR_SWITCH_ENTRY(TEMP_DIR_FAILED);
    METAINSTALLER_ERROR_SWITCH_ENTRY(UNPACKING_FAILED);
    METAINSTALLER_ERROR_SWITCH_ENTRY(GENERIC_INITIALIZATION_FAILURE);
    METAINSTALLER_ERROR_SWITCH_ENTRY(COMMAND_STRING_OVERFLOW);
    METAINSTALLER_ERROR_SWITCH_ENTRY(WAIT_FOR_PROCESS_FAILED);
    METAINSTALLER_ERROR_SWITCH_ENTRY(PATH_STRING_OVERFLOW);
    METAINSTALLER_ERROR_SWITCH_ENTRY(UNABLE_TO_GET_WORK_DIRECTORY);
    METAINSTALLER_ERROR_SWITCH_ENTRY(UNABLE_TO_EXTRACT_ARCHIVE);
    METAINSTALLER_ERROR_SWITCH_ENTRY(UNEXPECTED_ELEVATION_LOOP);
    METAINSTALLER_ERROR_SWITCH_ENTRY(UNEXPECTED_DE_ELEVATION_LOOP);
    METAINSTALLER_ERROR_SWITCH_ENTRY(UNEXPECTED_ELEVATION_LOOP_SILENT);
    METAINSTALLER_ERROR_SWITCH_ENTRY(UNABLE_TO_SET_DIRECTORY_ACL);
    METAINSTALLER_ERROR_SWITCH_ENTRY(INVALID_OPTION);
    METAINSTALLER_ERROR_SWITCH_ENTRY(FAILED_TO_DE_ELEVATE_METAINSTALLER);
    METAINSTALLER_ERROR_SWITCH_ENTRY(RUN_SETUP_FAILED_FILE_NOT_FOUND);
    METAINSTALLER_ERROR_SWITCH_ENTRY(RUN_SETUP_FAILED_PATH_NOT_FOUND);
    METAINSTALLER_ERROR_SWITCH_ENTRY(RUN_SETUP_FAILED_COULD_NOT_CREATE_PROCESS);
    METAINSTALLER_ERROR_SWITCH_ENTRY(UNABLE_TO_GET_EXE_PATH);

    case UNSUPPORTED_WINDOWS_VERSION:
      return GetLocalizedString(IDS_UPDATER_OS_NOT_SUPPORTED_BASE, lang);
    case FAILED_TO_ELEVATE_METAINSTALLER:
      return GetLocalizedStringF(IDS_FAILED_TO_ELEVATE_METAINSTALLER_BASE,
                                 GetTextForSystemError(windows_error), lang);
    case UPDATER_EXIT_CODE:
    default:
      VLOG(2) << __func__ << ": exit_code=" << exit_code;
      return {};
  }
#undef METAINSTALLER_ERROR_SWITCH_ENTRY
}

}  // namespace updater
