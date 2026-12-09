// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/drive_file_sanitizer.h"

#include <stddef.h>

#include <optional>
#include <string>
#include <string_view>

#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/third_party/icu/icu_utf.h"
#include "third_party/icu/source/common/unicode/uchar.h"

namespace contextual_search {

bool IsValidDriveId(std::string_view id) {
  for (char c : id) {
    if (!base::IsAsciiAlphaNumeric(c) && c != '-' && c != '_') {
      return false;
    }
  }
  return !id.empty();
}

// LINT.IfChange(SanitizeDriveFileName)
namespace {

// Returns whether `code_point` is invisible or non-printing. By Unicode UAX #44
// (DerivedCoreProperties), `Default_Ignorable_Code_Point` and `Cf` cover all
// zero-width/format characters (zero-width joiners/spaces, BiDi controls,
// Unicode tags, variation selectors, fillers; cf. `base/strings/escape.cc`),
// while `Cc`, `Zl`, and `Zp` cover C0/C1 controls and line/paragraph breaks.
// Intentionally preserves visible spacing (`Zs`) and combining marks (`Mn`).
// Keep in sync with `DrivePickerSanitizer` in
// `chrome/browser/resources/drive_picker_host/untrusted/sanitizer.ts` (a
// browser-only rejection triggers `ReportBadMessage()` in AI Mode).
bool IsInvisibleCodePoint(base_icu::UChar32 code_point) {
  return (U_GET_GC_MASK(code_point) &
          (U_GC_CC_MASK | U_GC_CF_MASK | U_GC_ZL_MASK | U_GC_ZP_MASK)) ||
         u_hasBinaryProperty(code_point, UCHAR_DEFAULT_IGNORABLE_CODE_POINT);
}

}  // namespace

std::optional<std::string> SanitizeDriveFileName(std::string_view name) {
  std::string result;
  result.reserve(name.size());
  bool has_non_whitespace = false;
  for (size_t i = 0; i < name.size(); ++i) {
    base_icu::UChar32 code_point;
    if (!base::ReadUnicodeCharacter(name, &i, &code_point)) {
      return std::nullopt;
    }
    if (!IsInvisibleCodePoint(code_point)) {
      if (!u_isUWhiteSpace(code_point)) {
        has_non_whitespace = true;
      }
      base::WriteUnicodeCharacter(code_point, &result);
    }
  }
  if (!has_non_whitespace) {
    return std::nullopt;
  }
  return result;
}
// LINT.ThenChange(//chrome/browser/resources/drive_picker_host/untrusted/sanitizer.ts:SanitizeDriveFileName)

}  // namespace contextual_search
