// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/font_list.h"

#include <windows.h>

#include <dwrite.h>
#include <wrl/client.h>

#include <string>

#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/strings/utf_string_conversions.h"
#include "base/trace_event/trace_event.h"
#include "base/values.h"
#include "ui/gfx/win/direct_write.h"

namespace content {

base::ListValue GetFontList_SlowBlocking() {
  TRACE_EVENT0("fonts", "GetFontList_SlowBlocking");

  base::ListValue font_list;

  Microsoft::WRL::ComPtr<IDWriteFactory> factory;
  gfx::win::CreateDWriteFactory(&factory);
  if (!factory)
    return font_list;

  Microsoft::WRL::ComPtr<IDWriteFontCollection> collection;
  if (FAILED(factory->GetSystemFontCollection(&collection)))
    return font_list;

  // Retrieve the localized font family name. If there is no localized name,
  // used the native name instead.
  const base::i18n::LanguageTag locale = base::i18n::GetDefaultIcuLocale();

  const UINT32 family_count = collection->GetFontFamilyCount();
  for (UINT32 family_index = 0; family_index < family_count; ++family_index) {
    Microsoft::WRL::ComPtr<IDWriteFontFamily> font_family;
    Microsoft::WRL::ComPtr<IDWriteLocalizedStrings> family_names;
    if (FAILED(collection->GetFontFamily(family_index, &font_family)) ||
        FAILED(font_family->GetFamilyNames(&family_names))) {
      continue;
    }

    // Retrieve the native font family name. Try the "en-US" locale and if it's
    // not present, used the first available localized name.
    std::optional<std::string> native_name = gfx::win::RetrieveLocalizedString(
        family_names.Get(), base::i18n::GetKnownLanguageTag("en-US"));
    if (!native_name) {
      native_name =
          gfx::win::RetrieveLocalizedString(family_names.Get(), std::nullopt);
      if (!native_name) {
        continue;
      }
    }

    std::optional<std::string> localized_name =
        gfx::win::RetrieveLocalizedString(family_names.Get(), locale);
    if (!localized_name) {
      localized_name = native_name;
    }

    base::ListValue font_item;
    font_item.Append(native_name.value());
    font_item.Append(localized_name.value());
    font_list.Append(std::move(font_item));
  }
  std::sort(font_list.begin(), font_list.end());
  return font_list;
}

}  // namespace content
