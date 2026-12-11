/*
 * Copyright (c) 2011 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/platform/fonts/font_cache.h"

#include <unicode/uscript.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "skia/ext/font_utils.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/platform/font_family_names.h"
#include "third_party/blink/renderer/platform/fonts/android/character_fallback_cache_android.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/fonts/font_face_creation_params.h"
#include "third_party/blink/renderer/platform/fonts/font_fallback_priority.h"
#include "third_party/blink/renderer/platform/fonts/font_platform_data.h"
#include "third_party/blink/renderer/platform/fonts/opentype/color_table_lookup.h"
#include "third_party/blink/renderer/platform/fonts/simple_font_data.h"
#include "third_party/blink/renderer/platform/language.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/character.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "third_party/skia/include/core/SkFontMgr.h"
#include "third_party/skia/include/core/SkFontStyle.h"
#include "third_party/skia/include/core/SkTypeface.h"

namespace blink {

namespace {
const char kNotoColorEmoji[] = "NotoColorEmoji";

uint32_t PackSkiaFontStyle(const SkFontStyle& style) {
  const auto weight =
      static_cast<uint32_t>(std::clamp(style.weight(), 0, 0xFFFF));
  const auto width = static_cast<uint32_t>(std::clamp(style.width(), 1, 0xFF));
  const auto slant = static_cast<uint32_t>(style.slant()) & 0x3u;
  return weight | (width << 16) | (slant << 24);
}

String EncodeBcp47Locales(const Vector<const char*, 4>& locales) {
  StringBuilder builder;
  for (wtf_size_t i = 0; i < locales.size(); ++i) {
    if (i > 0) {
      builder.Append('\n');
    }
    if (locales[i]) {
      builder.Append(base::as_byte_span(std::string_view(locales[i])));
    }
  }
  return builder.ReleaseString();
}

AndroidCharacterFallbackKey MakeCharacterFallbackKey(
    UChar32 character,
    const SkFontStyle& skia_style,
    const Vector<const char*, 4>& locales,
    bool is_serif,
    FontFallbackPriority fallback_priority) {
  static_assert(static_cast<uint8_t>(FontFallbackPriority::kMaxEnumValue) <=
                0x7Fu);
  const auto key_flags = static_cast<uint8_t>(
      (is_serif ? 1u : 0u) | (static_cast<uint8_t>(fallback_priority) << 1));
  return AndroidCharacterFallbackKey{character, PackSkiaFontStyle(skia_style),
                                     EncodeBcp47Locales(locales), key_flags};
}

void InsertBounded(AndroidCharacterFallbackCache& cache,
                   const AndroidCharacterFallbackKey& key,
                   AndroidCharacterFallbackValue value,
                   wtf_size_t max_entries) {
  CHECK_GT(max_entries, 0u);
  if (cache.size() >= max_entries) {
    cache.clear();
  }
  cache.insert(key, std::move(value));
}

struct ScriptExemplar {
  UScriptCode script;
  UChar32 exemplar;
};

// Requests carrying an explicit `und-<Script>` BCP47 tag ask Skia for a
// specific script or variant family in Android's fonts.xml, so they bypass the
// shared script slot and fall back to exact-codepoint caching. `und-Aran`
// (Nastaliq) is exempted unconditionally because Android maps it to a single
// Nastaliq family and `bcp47_locales` keeps it isolated from other locales.
bool HasExplicitNonNastaliqUndScriptTag(const Vector<const char*, 4>& locales) {
  for (const char* tag : locales) {
    if (!tag) {
      continue;
    }
    const std::string_view view(tag);
    if (view.starts_with("und-") && view != "und-Aran") {
      return true;
    }
  }
  return false;
}

std::optional<ScriptExemplar> GetScriptExemplar(
    UChar32 c,
    FontFallbackPriority fallback_priority,
    const Vector<const char*, 4>& locales) {
  if (c < 0 || c > 0xFFFF || IsNonTextFallbackPriority(fallback_priority)) {
    return std::nullopt;
  }
  UErrorCode err = U_ZERO_ERROR;
  const UScriptCode script = uscript_getScript(c, &err);
  if (U_FAILURE(err) || HasExplicitNonNastaliqUndScriptTag(locales)) {
    return std::nullopt;
  }

  // BMP scripts that Android's fonts.xml maps to a single primary fallback
  // family per locale and generic family, sorted alphabetically by UScriptCode.
  // Seeding the shared slot with the exemplar prevents a rare character from
  // populating it with a secondary font.
  static constexpr auto kSingleFamilyAndroidScripts =
      std::to_array<ScriptExemplar>({
          {USCRIPT_ARABIC, 0x0627},    {USCRIPT_ARMENIAN, 0x0531},
          {USCRIPT_BENGALI, 0x0985},   {USCRIPT_DEVANAGARI, 0x0915},
          {USCRIPT_ETHIOPIC, 0x1200},  {USCRIPT_GEORGIAN, 0x10D0},
          {USCRIPT_GUJARATI, 0x0A85},  {USCRIPT_GURMUKHI, 0x0A05},
          {USCRIPT_HAN, 0x4E00},       {USCRIPT_HANGUL, 0xAC00},
          {USCRIPT_HEBREW, 0x05D0},    {USCRIPT_HIRAGANA, 0x3042},
          {USCRIPT_KANNADA, 0x0C85},   {USCRIPT_KATAKANA, 0x30A2},
          {USCRIPT_KHMER, 0x1780},     {USCRIPT_LAO, 0x0E81},
          {USCRIPT_MALAYALAM, 0x0D05}, {USCRIPT_MYANMAR, 0x1000},
          {USCRIPT_ORIYA, 0x0B05},     {USCRIPT_SINHALA, 0x0D85},
          {USCRIPT_TAMIL, 0x0B85},     {USCRIPT_TELUGU, 0x0C05},
          {USCRIPT_THAANA, 0x0780},    {USCRIPT_THAI, 0x0E01},
          {USCRIPT_TIBETAN, 0x0F40},
      });
  if (const auto it = std::ranges::find(kSingleFamilyAndroidScripts, script,
                                        &ScriptExemplar::script);
      it != kSingleFamilyAndroidScripts.end()) {
    return *it;
  }
  return std::nullopt;
}

// Negative keys represent shared script slots, keeping them disjoint from all
// non-negative exact Unicode codepoints.
UChar32 ScriptCacheKeyChar(UScriptCode script) {
  return -(static_cast<UChar32>(script) + 1);
}

}  // namespace

const SimpleFontData* FontCache::TryGMSCoreEmojiFallback(
    const FontDescription& font_description,
    UChar32 c) {
  if (!base::FeatureList::IsEnabled(features::kGMSCoreEmoji)) {
    return nullptr;
  }
  const FontPlatformData* emoji_gms_core_font = GetFontPlatformData(
      font_description,
      FontFaceCreationParams(AtomicString(kNotoColorEmojiCompat)));
  if (emoji_gms_core_font) {
    SkTypeface* probe_coverage_typeface = emoji_gms_core_font->Typeface();
    if (probe_coverage_typeface &&
        probe_coverage_typeface->unicharToGlyph(c) != 0) {
      return FontDataFromFontPlatformData(emoji_gms_core_font);
    }
  }
  return nullptr;
}

FontCache::CharacterFallbackLookupResult FontCache::ResolveCachedTypeface(
    const FontDescription& font_description,
    sk_sp<SkTypeface> typeface) {
  if (!typeface) {
    return CharacterFallbackLookupResult{
        true, GetLastResortFallbackFont(font_description)};
  }
  return CharacterFallbackLookupResult{
      true, FontDataFromFontPlatformData(CreateFontPlatformDataForTypeface(
                std::move(typeface), font_description))};
}

FontCache::CharacterFallbackLookupResult
FontCache::LookupOrSeedScriptSharedFallback(
    const FontDescription& font_description,
    const char* generic_family_name,
    const SkFontStyle& skia_style,
    Bcp47Vector& locales,
    const AndroidCharacterFallbackKey& exact_key,
    FontFallbackPriority fallback_priority,
    wtf_size_t max_entries) {
  const std::optional<ScriptExemplar> script_exemplar =
      GetScriptExemplar(exact_key.character, fallback_priority, locales);
  if (!script_exemplar) {
    return CharacterFallbackLookupResult{};
  }

  AndroidCharacterFallbackKey script_key = exact_key;
  script_key.character = ScriptCacheKeyChar(script_exemplar->script);
  sk_sp<SkTypeface> primary_typeface;
  if (auto script_it = android_character_fallback_cache_.find(script_key);
      script_it != android_character_fallback_cache_.end()) {
    primary_typeface = script_it->value.typeface;
  } else {
    primary_typeface = MatchFamilyStyleCharacter(
        generic_family_name, skia_style, locales.data(), locales.size(),
        script_exemplar->exemplar);
    InsertBounded(
        android_character_fallback_cache_, script_key,
        AndroidCharacterFallbackValue{primary_typeface,
                                      /*should_prefer_gmscore_emoji=*/false},
        max_entries);
  }

  if ((!primary_typeface && exact_key.character == script_exemplar->exemplar) ||
      (primary_typeface &&
       primary_typeface->unicharToGlyph(exact_key.character) != 0)) {
    return ResolveCachedTypeface(font_description, std::move(primary_typeface));
  }
  return CharacterFallbackLookupResult{};
}

FontCache::CharacterFallbackLookupResult
FontCache::LookupExactCharacterFallbackCache(
    const FontDescription& font_description,
    const AndroidCharacterFallbackKey& exact_key) {
  auto it = android_character_fallback_cache_.find(exact_key);
  if (it == android_character_fallback_cache_.end()) {
    return CharacterFallbackLookupResult{};
  }
  const AndroidCharacterFallbackValue& cached = it->value;
  if (cached.should_prefer_gmscore_emoji) {
    if (const SimpleFontData* gmscore_data =
            TryGMSCoreEmojiFallback(font_description, exact_key.character)) {
      return CharacterFallbackLookupResult{true, gmscore_data};
    }
  }
  return ResolveCachedTypeface(font_description, cached.typeface);
}

static AtomicString DefaultFontFamily(sk_sp<SkFontMgr> font_manager) {
  // Pass nullptr to get the default typeface. The default typeface in Android
  // is "sans-serif" if exists, or the first entry in fonts.xml.
  sk_sp<SkTypeface> typeface(
      font_manager->legacyMakeTypeface(nullptr, SkFontStyle()));
  if (typeface) {
    SkString family_name;
    typeface->getFamilyName(&family_name);
    if (family_name.size())
      return ToAtomicString(family_name);
  }

  NOTREACHED();
}

static AtomicString DefaultFontFamily() {
  return DefaultFontFamily(skia::DefaultFontMgr());
}

// static
const AtomicString& FontCache::SystemFontFamily() {
  static base::NoDestructor<AtomicString> system_font_family(
      DefaultFontFamily());
  return *system_font_family;
}

// static
void FontCache::SetSystemFontFamily(const AtomicString&) {}

sk_sp<SkTypeface> FontCache::CreateLocaleSpecificTypeface(
    const FontDescription& font_description,
    const char* locale_family_name) {
  // TODO(crbug.com/1252383, crbug.com/1237860, crbug.com/1233315): Skia handles
  // "und-" by simple string matches, and falls back to the first
  // `fallbackFor="serif"` in the `fonts.xml`. Because all non-CJK languages use
  // "und-" in the AOSP `fonts.xml`, apply locale-specific typeface only to CJK
  // to work around this problem.
  const LayoutLocale& locale = font_description.LocaleOrDefault();
  if (!locale.HasScriptForHan())
    return nullptr;

  const char* bcp47 = locale.LocaleForSkFontMgr();
  DCHECK(bcp47);
  sk_sp<SkTypeface> typeface = MatchFamilyStyleCharacter(
      locale_family_name, font_description.SkiaFontStyle(), &bcp47,
      /* bcp47Count */ 1,
      // |matchFamilyStyleCharacter| is the only API that accepts |bcp47|, but
      // it also checks if a character has a glyph. To look up the first
      // match, use the space character, because all fonts are likely to have
      // a glyph for it.
      uchar::kSpace);
  if (!typeface)
    return nullptr;

  // When the specified family of the specified language does not exist, we want
  // to fall back to the specified family of the default language, but
  // |matchFamilyStyleCharacter| falls back to the default family of the
  // specified language. Get the default family of the language and compare
  // with what we get.
  SkString skia_family_name;
  typeface->getFamilyName(&skia_family_name);
  sk_sp<SkTypeface> fallback =
      MatchFamilyStyleCharacter(nullptr, font_description.SkiaFontStyle(),
                                &bcp47, /* bcp47Count */ 1, uchar::kSpace);
  SkString skia_fallback_name;
  fallback->getFamilyName(&skia_fallback_name);
  if (typeface != fallback)
    return typeface;
  return nullptr;
}

const SimpleFontData* FontCache::PlatformFallbackFontForCharacter(
    const FontDescription& font_description,
    UChar32 c,
    const SimpleFontData*,
    FontFallbackPriority fallback_priority) {
  sk_sp<SkFontMgr> fm(skia::DefaultFontMgr());

  // Pass "serif" to |matchFamilyStyleCharacter| if the `font-family` list
  // contains `serif`, so that it fallbacks to i18n serif fonts that has the
  // specified character. Do this only for `serif` because other generic
  // families do not have the lang-specific fallback list.
  const bool is_serif =
      font_description.GenericFamily() == FontDescription::kSerifFamily;
  const char* generic_family_name = is_serif ? "serif" : nullptr;

  FontFallbackPriority fallback_priority_with_emoji_text = fallback_priority;

  if (fallback_priority == FontFallbackPriority::kText && unicode::IsEmoji(c)) {
    fallback_priority_with_emoji_text = FontFallbackPriority::kEmojiText;
  }

  std::optional<AndroidCharacterFallbackKey> exact_key;
  wtf_size_t max_cache_entries = 0;
  // Negative codepoints are reserved for shared script cache keys.
  if (c >= 0 &&
      base::FeatureList::IsEnabled(features::kAndroidCharacterFallbackCache)) {
    const int configured_max_entries =
        features::kAndroidCharacterFallbackCacheMaxEntries.Get();
    if (configured_max_entries > 0) {
      max_cache_entries = static_cast<wtf_size_t>(configured_max_entries);
      const SkFontStyle skia_style = font_description.SkiaFontStyle();
      Bcp47Vector locales = GetBcp47LocaleForRequest(
          font_description, fallback_priority_with_emoji_text);
      exact_key = MakeCharacterFallbackKey(c, skia_style, locales, is_serif,
                                           fallback_priority_with_emoji_text);
      if (const CharacterFallbackLookupResult script_result =
              LookupOrSeedScriptSharedFallback(
                  font_description, generic_family_name, skia_style, locales,
                  *exact_key, fallback_priority_with_emoji_text,
                  max_cache_entries);
          script_result.hit) {
        return script_result.font;
      }
      if (const CharacterFallbackLookupResult exact_result =
              LookupExactCharacterFallbackCache(font_description, *exact_key);
          exact_result.hit) {
        return exact_result.font;
      }
    }
  }

  const FontPlatformData* font_platform_data =
      CreateFontPlatformDataForCharacter(fm.get(), c, font_description,
                                         generic_family_name,
                                         fallback_priority_with_emoji_text);

  auto is_color = [](const FontPlatformData* fpd) {
    if (fpd && fpd->Typeface()) {
      return ColorTableLookup::TypefaceHasAnySupportedColorTable(
          fpd->Typeface());
    }
    return false;
  };
  // On Android when we request font with specific emoji locale (i.e. "Zsym" or
  // "Zsye"), Skia will first search for the font with the exact emoji locale,
  // if it didn't succeed it will look at fonts with other emoji locales and
  // only after look at the fonts without any emoji locale at all. The only font
  // with "Zsym" locale on Android is "NotoSansSymbols-Regular-Subsetted2.ttf"
  // font, but some text default emoji codepoints that are not present in this
  // font, can be present in other monochromatic fonts without "Zsym" locale
  // (for instance "NotoSansSymbols-Regular-Subsetted.ttf" is a font without
  // emoji locales). So, if text presentation was requested for emoji character,
  // but `CreateFontPlatformDataForCharacter` returned colored font, we should
  // try to get monochromatic font by searching for the font without emoji
  // locales "Zsym" or "Zsye", see
  // https://unicode.org/reports/tr51/#Emoji_Script.
  if (IsTextPresentationEmoji(fallback_priority_with_emoji_text) &&
      is_color(font_platform_data)) {
    font_platform_data = CreateFontPlatformDataForCharacter(
        fm.get(), c, font_description, generic_family_name,
        FontFallbackPriority::kText);
  }

  // Return the GMS Core emoji font if FontFallbackPriority is kEmojiEmoji or
  // kEmojiEmojiWithVs and a) no system fallback was found or b) the system
  // fallback font's PostScript name is "Noto Color Emoji" - then we override
  // the system one with the newer one from GMS core if we have it and if it has
  // glyph coverage. This should improves coverage for sequences such as WOMAN
  // FEEDING BABY, which would otherwise get broken down into multiple
  // individual emoji from the potentially older firmware emoji font.  Don't
  // override it if a fallback font for emoji was returned but its PS name is
  // not NotoColorEmoji as we would otherwise always override an OEMs emoji
  // font.

  bool should_prefer_gmscore_emoji = false;
  const SimpleFontData* gmscore_result = nullptr;
  if (IsEmojiPresentationEmoji(fallback_priority) &&
      base::FeatureList::IsEnabled(features::kGMSCoreEmoji)) {
    auto is_noto_color_emoji = [](const FontPlatformData* fpd) {
      // Determining the PostScript name is required as Skia on Android gives
      // synthetic family names such as "91##fallback" to fallback fonts
      // determined (Compare Skia's SkFontMgr_Android::addFamily). In order to
      // identify if really the Emoji font was returned, compare by PostScript
      // name rather than by family.
      SkString postscript_name;
      if (fpd && fpd->Typeface()) {
        fpd->Typeface()->getPostScriptName(&postscript_name);
      }
      return postscript_name.equals(kNotoColorEmoji);
    };
    if (!font_platform_data || is_noto_color_emoji(font_platform_data)) {
      should_prefer_gmscore_emoji = true;
      gmscore_result = TryGMSCoreEmojiFallback(font_description, c);
    }
  }

  if (exact_key.has_value()) {
    InsertBounded(
        android_character_fallback_cache_, *exact_key,
        AndroidCharacterFallbackValue{
            font_platform_data ? font_platform_data->TypefaceSp() : nullptr,
            should_prefer_gmscore_emoji},
        max_cache_entries);
  }

  if (gmscore_result) {
    return gmscore_result;
  }

  // Remaining case, if fallback priority is not emoij or the GMS core emoji
  // font was not found or an OEM emoji font was not to be overridden.

  if (!font_platform_data) {
    return GetLastResortFallbackFont(font_description);
  }

  return FontDataFromFontPlatformData(font_platform_data);
}

// static
AtomicString FontCache::GetGenericFamilyNameForScript(
    const AtomicString& family_name,
    const AtomicString& generic_family_name_fallback,
    const FontDescription& font_description) {
  // If this is a locale-specifc family name, |FontCache| can handle different
  // typefaces per locale. Let it handle.
  if (GetLocaleSpecificFamilyName(family_name))
    return family_name;

  // If monospace, do not apply CJK hack to find i18n fonts, because
  // i18n fonts are likely not monospace. Monospace is mostly used
  // for code, but when i18n characters appear in monospace, system
  // fallback can still render the characters.
  if (family_name == font_family_names::kMonospace)
    return family_name;

  // The CJK hack below should be removed, at latest when we have
  // serif and sans-serif versions of CJK fonts. Until then, limit it
  // to only when the content locale is available. crbug.com/652146
  const LayoutLocale* content_locale = font_description.Locale();
  if (!content_locale)
    return generic_family_name_fallback;

  // This is a hack to use the preferred font for CJK scripts.
  // TODO(kojii): This logic disregards either generic family name
  // or locale. We need an API that honors both to find appropriate
  // fonts. crbug.com/642340
  UChar32 exampler_char;
  switch (content_locale->GetScriptForFont()) {
    case USCRIPT_SIMPLIFIED_HAN:
    case USCRIPT_TRADITIONAL_HAN:
    case USCRIPT_KATAKANA_OR_HIRAGANA:
      exampler_char = 0x4E00;  // A common character in Japanese and Chinese.
      break;
    case USCRIPT_HANGUL:
      exampler_char = 0xAC00;
      break;
    case USCRIPT_ARABIC_NASTALIQ:
      DCHECK(RuntimeEnabledFeatures::NastaliqScriptEnabled());
      // Use a code point present in both NotoNastaliqUrdu and NotoNaskhArabic.
      // `MatchFamilyStyleCharacter()` selects NotoNastaliqUrdu via the
      // "und-Aran" locale when available, and falls back to NotoNaskhArabic
      // (instead of returning `nullptr`) on older Android versions without
      // NotoNastaliqUrdu.
      exampler_char = 0x06CC;  // U+06CC ARABIC LETTER FARSI YEH
      break;
    default:
      // For other scripts, use the default generic family mapping logic.
      return generic_family_name_fallback;
  }

  Bcp47Vector locales =
      GetBcp47LocaleForRequest(font_description, FontFallbackPriority::kText);
  sk_sp<SkTypeface> typeface = MatchFamilyStyleCharacter(
      nullptr, SkFontStyle(), locales.data(), locales.size(), exampler_char);
  if (!typeface) {
    return g_empty_atom;
  }

  SkString skia_family_name;
  typeface->getFamilyName(&skia_family_name);
  return ToAtomicString(skia_family_name);
}

}  // namespace blink
