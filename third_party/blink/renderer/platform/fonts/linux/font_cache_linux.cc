/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR
 * ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/platform/fonts/font_cache.h"

#include "base/no_destructor.h"
#include "build/build_config.h"
#include "third_party/blink/public/platform/linux/web_sandbox_support.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/platform/font_family_names.h"
#include "third_party/blink/renderer/platform/fonts/font_fallback_priority.h"
#include "third_party/blink/renderer/platform/fonts/font_platform_data.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/character.h"
#include "third_party/skia/include/core/SkFontStyle.h"
#include "third_party/skia/include/core/SkString.h"
#include "third_party/skia/include/core/SkTypeface.h"
#include "ui/gfx/font_fallback_linux.h"

namespace blink {

static AtomicString& MutableSystemFontFamily() {
  static base::NoDestructor<AtomicString> system_font_family;
  return *system_font_family;
}

// static
const AtomicString& FontCache::SystemFontFamily() {
  return MutableSystemFontFamily();
}

// static
void FontCache::SetSystemFontFamily(const AtomicString& family_name) {
  DCHECK(!family_name.empty());
  MutableSystemFontFamily() = family_name;
}

bool FontCache::GetFontForCharacter(UChar32 c,
                                    const char* preferred_locale,
                                    gfx::FallbackFontData* fallback_font) {
  if (Platform::Current()->GetSandboxSupport()) {
    return Platform::Current()
        ->GetSandboxSupport()
        ->GetFallbackFontForCharacter(c, preferred_locale, fallback_font);
  } else {
    std::string locale = preferred_locale ? preferred_locale : std::string();
    return gfx::GetFallbackFontForChar(c, locale, fallback_font);
  }
}

const SimpleFontData* FontCache::PlatformFallbackFontForCharacter(
    const FontDescription& font_description,
    UChar32 c,
    const SimpleFontData*,
    FontFallbackPriority fallback_priority) {
  if (IsEmojiPresentationEmoji(fallback_priority)) {
    // FIXME crbug.com/591346: We're overriding the fallback character here
    // with the FAMILY emoji in the hope to find a suitable emoji font.
    // This should be improved by supporting fallback for character
    // sequences like DIGIT ONE + COMBINING keycap etc.
    c = uchar::kFamily;
  }

  // First try the specified font with standard style & weight.
  if (!IsEmojiPresentationEmoji(fallback_priority) &&
      (font_description.Style() == kItalicSlopeValue ||
       font_description.Weight() >= kBoldThreshold)) {
    const SimpleFontData* font_data =
        FallbackOnStandardFontStyle(font_description, c);
    if (font_data)
      return font_data;
  }

  // Many Linux distributions' fontconfig rules (e.g., 65-nonlatin.conf) only
  // list legacy fonts for Urdu ("ur") and do not yet include "Noto Nastaliq
  // Urdu". Prefer "Noto Nastaliq Urdu" when the locale script is
  // USCRIPT_ARABIC_NASTALIQ and the character is in the Arabic script.
  if (font_description.GetScriptForFont() == USCRIPT_ARABIC_NASTALIQ &&
      unicode::GetScriptBasedOnUnicodeBlock(c) == USCRIPT_ARABIC &&
      RuntimeEnabledFeatures::NastaliqScriptEnabled()) [[unlikely]] {
    static const base::NoDestructor<AtomicString> kNotoNastaliqUrdu(
        AtomicString::FromLiteral<"Noto Nastaliq Urdu">());
    if (const SimpleFontData* nastaliq =
            GetFontData(font_description, *kNotoNastaliqUrdu)) {
      if (nastaliq->GlyphForCharacter(c)) {
        return nastaliq;
      }
    }
  }

  gfx::FallbackFontData fallback_font;
  if (!FontCache::GetFontForCharacter(
          c,
          IsEmojiPresentationEmoji(fallback_priority)
              ? kColorEmojiLocale
              : font_description.LocaleOrDefault().Ascii().c_str(),
          &fallback_font)) {
    return nullptr;
  }

  // fontconfig's character fallback ignores the requested weight and slant,
  // so it usually returns the regular face of the fallback family. Look up
  // the requested style in that family before synthesizing bold or italic.
  const bool wants_bold =
      font_description.Weight() >= kBoldThreshold && !fallback_font.is_bold;
  const bool wants_italic =
      font_description.Style() == kItalicSlopeValue && !fallback_font.is_italic;
  const AtomicString family_name = AtomicString::FromUtf8(fallback_font.name);
  if ((wants_bold || wants_italic) && !family_name.empty() &&
      family_name != font_family_names::kSystemUi) {
    const SimpleFontData* styled_font_data = GetFontData(
        font_description, family_name, AlternateFontName::kNoAlternate);
    // Only use the result if it is the same family and a real face with the
    // missing style; otherwise fall through to synthesize it below.
    const SkTypeface* typeface =
        styled_font_data ? styled_font_data->PlatformData().Typeface()
                         : nullptr;
    SkString typeface_family;
    if (typeface) {
      typeface->getFamilyName(&typeface_family);
    }
    if (typeface && fallback_font.name == typeface_family.c_str() &&
        (!wants_bold || FontSelectionValue(typeface->fontStyle().weight()) >=
                            kBoldThreshold) &&
        (!wants_italic ||
         typeface->fontStyle().slant() != SkFontStyle::kUpright_Slant) &&
        styled_font_data->GlyphForCharacter(c)) {
      return styled_font_data;
    }
  }

  FontFaceCreationParams creation_params;
  creation_params = FontFaceCreationParams(
      fallback_font.filepath.value(), fallback_font.fontconfig_interface_id,
      fallback_font.ttc_index);

  // Changes weight and/or italic of given FontDescription depends on
  // the result of fontconfig so that keeping the correct font mapping
  // of the given character. See http://crbug.com/32109 for details.
  bool should_set_synthetic_bold = false;
  bool should_set_synthetic_italic = false;
  FontDescription description(font_description);
  if (fallback_font.is_bold && description.Weight() < kBoldThreshold) {
    description.SetWeight(kBoldWeightValue);
  }
  if (!fallback_font.is_bold && description.Weight() >= kBoldThreshold &&
      font_description.SyntheticBoldAllowed()) {
    should_set_synthetic_bold = true;
    description.SetWeight(kNormalWeightValue);
  }
  if (fallback_font.is_italic && description.Style() == kNormalSlopeValue) {
    description.SetStyle(kItalicSlopeValue);
  }
  if (!fallback_font.is_italic && (description.Style() == kItalicSlopeValue) &&
      font_description.SyntheticItalicAllowed()) {
    should_set_synthetic_italic = true;
    description.SetStyle(kNormalSlopeValue);
  }

  const FontPlatformData* substitute_platform_data =
      GetFontPlatformData(description, creation_params);
  if (!substitute_platform_data)
    return nullptr;

  FontPlatformData* platform_data =
      MakeGarbageCollected<FontPlatformData>(*substitute_platform_data);
  platform_data->SetSyntheticBold(should_set_synthetic_bold);
  platform_data->SetSyntheticItalic(should_set_synthetic_italic);
  return FontDataFromFontPlatformData(platform_data);
}

}  // namespace blink
