// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/font_fallback_linux.h"

#include <fontconfig/fontconfig.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/lru_cache.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/i18n/icubridge/normalizer.h"
#include "base/i18n/language_tag.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/trace_event/trace_event.h"
#include "skia/ext/font_utils.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/utf16.h"
#include "third_party/skia/include/core/SkFontMgr.h"
#include "third_party/skia/include/core/SkString.h"
#include "third_party/skia/include/core/SkTypeface.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_fallback.h"
#include "ui/gfx/linux/fontconfig_util.h"
#include "ui/gfx/platform_font.h"

namespace gfx {

namespace {

const char kFontFormatTrueType[] = "TrueType";
const char kFontFormatCFF[] = "CFF";

// Variation Selector-15 (U+FE0E) requests text presentation per Unicode UTS
// #51.
constexpr UChar32 kVariationSelector15 = 0xFE0E;

base::span<FcPattern* const> FontSetPatterns(
    const FcFontSet& font_set LIFETIME_BOUND) {
  // SAFETY: checked_cast ensures nfont >= 0, and Fontconfig guarantees fonts is
  // non-null when nfont > 0. Its first nfont entries are initialized patterns.
  return UNSAFE_BUFFERS(
      base::span(font_set.fonts, base::checked_cast<size_t>(font_set.nfont)));
}

bool IsFontColor(FcPattern* pattern) {
  FcBool fc_color = FcFalse;
  return FcPatternGetBool(pattern, FC_COLOR, 0, &fc_color) == FcResultMatch &&
         fc_color != FcFalse;
}

bool TypefaceMayRenderColorEmoji(SkTypeface* typeface) {
  if (!typeface) {
    return false;
  }
  static constexpr SkFontTableTag kCOLR = SkSetFourByteTag('C', 'O', 'L', 'R');
  static constexpr SkFontTableTag kCBDT = SkSetFourByteTag('C', 'B', 'D', 'T');
  static constexpr SkFontTableTag kSbix = SkSetFourByteTag('s', 'b', 'i', 'x');
  if (typeface->getTableSize(kCOLR) > 0 || typeface->getTableSize(kCBDT) > 0 ||
      typeface->getTableSize(kSbix) > 0) {
    return true;
  }
  SkString family_name;
  typeface->getFamilyName(&family_name);
  return base::EqualsCaseInsensitiveASCII(family_name.c_str(),
                                          "Noto Color Emoji");
}

// Returns the canonical NFD decomposition of `codepoint`, or an empty vector
// when `codepoint` has no decomposition.
std::vector<UChar32> UnicodeDecomposeCodepoint(UChar32 codepoint) {
  // Characters below U+00C0 have no canonical decomposition.
  if (codepoint < 0xC0 || !base::IsValidCodepoint(codepoint)) {
    return {};
  }

  std::u16string codepoint_text;
  base::WriteUnicodeCharacter(codepoint, &codepoint_text);
  std::u16string decomposed_text =
      base::i18n::IcuBridge::GetInstance().normalizer().Normalize(
          base::i18n::IcuBridge::Normalizer::NormalizationForm::NFD,
          codepoint_text);
  if (decomposed_text == codepoint_text) {
    return {};
  }

  std::vector<UChar32> decomposed;
  base::span<const char16_t> decomposed_span(decomposed_text);
  size_t offset = 0;
  while (offset < decomposed_span.size()) {
    UChar32 decomposed_codepoint = 0;
    U16_NEXT(decomposed_span, offset, decomposed_span.size(),
             decomposed_codepoint);
    decomposed.push_back(decomposed_codepoint);
  }
  return decomposed;
}

bool IsValidFontFromPattern(FcPattern* pattern) {
  // Ignore any bitmap fonts users may still have installed from last
  // century.
  if (!IsFontScalable(pattern))
    return false;

  // Take only supported font formats on board.
  std::string format = GetFontFormat(pattern);
  if (format != kFontFormatTrueType && format != kFontFormatCFF)
    return false;

  // Ignore any fonts FontConfig knows about, but that we don't have
  // permission to read.
  base::FilePath font_path = GetFontPath(pattern);
  if (font_path.empty() || access(font_path.AsUTF8Unsafe().c_str(), R_OK))
    return false;

  return true;
}

// This class uniquely identified a typeface. A typeface can be identified by
// its file path and it's ttc index.
class TypefaceCacheKey {
 public:
  TypefaceCacheKey(const base::FilePath& font_path, int ttc_index)
      : font_path_(font_path), ttc_index_(ttc_index) {}
  TypefaceCacheKey(const TypefaceCacheKey&) = default;
  TypefaceCacheKey& operator=(const TypefaceCacheKey&) = default;

  const base::FilePath& font_path() const { return font_path_; }
  int ttc_index() const { return ttc_index_; }

  bool operator<(const TypefaceCacheKey& other) const {
    return std::tie(ttc_index_, font_path_) <
           std::tie(other.ttc_index_, other.font_path_);
  }

 private:
  base::FilePath font_path_;
  int ttc_index_;
};

// Returns a SkTypeface for a given font path and ttc_index. The typeface is
// cached to avoid reloading the font from file. SkTypeface is not caching
// these requests.
sk_sp<SkTypeface> GetSkTypefaceFromPathAndIndex(const base::FilePath& font_path,
                                                int ttc_index) {
  using TypefaceCache = std::map<TypefaceCacheKey, sk_sp<SkTypeface>>;
  static base::NoDestructor<TypefaceCache> typeface_cache;

  if (font_path.empty())
    return nullptr;

  TypefaceCache* cache = typeface_cache.get();
  TypefaceCacheKey key(font_path, ttc_index);
  TypefaceCache::iterator entry = cache->find(key);
  if (entry != cache->end())
    return sk_sp<SkTypeface>(entry->second);

  sk_sp<SkFontMgr> font_mgr = skia::DefaultFontMgr();
  std::string filename = font_path.AsUTF8Unsafe();
  sk_sp<SkTypeface> typeface =
      font_mgr->makeFromFile(filename.c_str(), ttc_index);
  (*cache)[key] = typeface;

  return sk_sp<SkTypeface>(typeface);
}

// Implements a fallback font cache over FontConfig API.
//
// A MRU cache is kept from a font to its potential fallback fonts.
// The key (e.g. FallbackFontEntry) contains the font for which
// fallback font must be returned.
//
// For each key, the cache is keeping a set (e.g. FallbackFontEntries) of
// potential fallback font (e.g. FallbackFontEntry). Each fallback font entry
// contains the supported codepoints (e.g. charset). The fallback font returned
// by GetFallbackFont(...) depends on the input text and is using the charset
// to determine the best candidate.
class FallbackFontKey {
 public:
  FallbackFontKey(const base::i18n::LanguageTag& locale, Font font)
      : locale_(locale), font_(font) {}

  FallbackFontKey(const FallbackFontKey&) = default;

  FallbackFontKey& operator=(const FallbackFontKey&) = delete;

  ~FallbackFontKey() = default;

  bool operator<(const FallbackFontKey& other) const {
    if (font_.GetFontSize() != other.font_.GetFontSize())
      return font_.GetFontSize() < other.font_.GetFontSize();
    if (font_.GetStyle() != other.font_.GetStyle())
      return font_.GetStyle() < other.font_.GetStyle();
    if (font_.GetFontName() != other.font_.GetFontName())
      return font_.GetFontName() < other.font_.GetFontName();
    return locale_ < other.locale_;
  }

 private:
  base::i18n::LanguageTag locale_;
  Font font_;
};

class FallbackFontEntry {
 public:
  FallbackFontEntry(const base::FilePath& font_path,
                    int ttc_index,
                    FontRenderParams font_params,
                    FcCharSet* charset,
                    bool is_color)
      : font_path_(font_path),
        ttc_index_(ttc_index),
        font_params_(font_params),
        charset_(FcCharSetCopy(charset)),
        is_color_(is_color) {}

  FallbackFontEntry(const FallbackFontEntry& other)
      : font_path_(other.font_path_),
        ttc_index_(other.ttc_index_),
        font_params_(other.font_params_),
        charset_(FcCharSetCopy(other.charset_)),
        is_color_(other.is_color_),
        font_(other.font_) {}

  FallbackFontEntry& operator=(const FallbackFontEntry&) = delete;

  ~FallbackFontEntry() { FcCharSetDestroy(charset_); }

  bool is_color() const { return is_color_; }

  // Returns whether the fallback font support the codepoint.
  bool HasGlyphForCharacter(UChar32 c) const {
    return FcCharSetHasChar(charset_, static_cast<FcChar32>(c));
  }

  // Returns whether the fallback font supports the codepoint or all of its
  // canonically decomposed codepoints.
  bool HasGlyphForCodepoint(UChar32 c,
                            base::span<const UChar32> decomposed) const {
    if (HasGlyphForCharacter(c)) {
      return true;
    }
    return !decomposed.empty() &&
           std::ranges::all_of(decomposed, [this](UChar32 dc) {
             return HasGlyphForCharacter(dc);
           });
  }

  // Returns the font for this entry, or nullopt if the font file can't be
  // parsed. Building the font is expensive (e.g. it reads the family name from
  // the font file), so it is built once and reused. A font updates its render
  // params when the device scale factor or the subpixel rendering setting
  // changes, so it is only reused while its render params are still the ones
  // of this entry, as for a newly built font.
  std::optional<Font> GetFont(int font_size) {
    if (font_ && font_->GetFontRenderParams() == font_params_) {
      DCHECK_EQ(font_->GetFontSize(), font_size);
      return font_;
    }
    sk_sp<SkTypeface> typeface =
        GetSkTypefaceFromPathAndIndex(font_path_, ttc_index_);
    if (!typeface) {
      return std::nullopt;
    }
    font_.emplace(
        PlatformFont::CreateFromSkTypeface(typeface, font_size, font_params_));
    return font_;
  }

 private:
  // Font identity fields.
  base::FilePath font_path_;
  int ttc_index_;

  // Font rendering parameters.
  FontRenderParams font_params_;

  // Font code points coverage.
  raw_ptr<FcCharSet> charset_;

  // Whether Fontconfig reports color glyphs on this pattern.
  bool is_color_;

  // The font returned by GetFont().
  std::optional<Font> font_;
};

using FallbackFontEntries = std::vector<FallbackFontEntry>;
using FallbackFontEntriesCache =
    base::LRUCache<FallbackFontKey, FallbackFontEntries>;

// The fallback font cache is a mapping from a font to the potential fallback
// fonts with their codepoint coverage.
FallbackFontEntriesCache* GetFallbackFontEntriesCacheInstance() {
  constexpr int kFallbackFontCacheSize = 256;
  static base::NoDestructor<FallbackFontEntriesCache> cache(
      kFallbackFontCacheSize);
  return cache.get();
}

// The fallback fonts cache is a mapping from a font family name to its
// potential fallback fonts.
using FallbackFontList = std::vector<Font>;
using FallbackFontListCache = base::LRUCache<std::string, FallbackFontList>;

FallbackFontListCache* GetFallbackFontListCacheInstance() {
  constexpr int kFallbackCacheSize = 64;
  static base::NoDestructor<FallbackFontListCache> fallback_cache(
      kFallbackCacheSize);
  return fallback_cache.get();
}

}  // namespace

size_t GetFallbackFontEntriesCacheSizeForTesting() {
  return GetFallbackFontEntriesCacheInstance()->size();
}

size_t GetFallbackFontListCacheSizeForTesting() {
  return GetFallbackFontListCacheInstance()->size();
}

void ClearAllFontFallbackCachesForTesting() {
  GetFallbackFontEntriesCacheInstance()->Clear();
  GetFallbackFontListCacheInstance()->Clear();
}

bool GetFallbackFont(const Font& font,
                     const base::i18n::LanguageTag& locale_tag,
                     std::u16string_view text,
                     Font* result) {
  TRACE_EVENT0("fonts", "gfx::GetFallbackFont");

  // The text passed must be at least length 1.
  if (text.empty())
    return false;

  FallbackFontEntriesCache* cache = GetFallbackFontEntriesCacheInstance();
  FallbackFontKey key(locale_tag, font);
  FallbackFontEntriesCache::iterator cache_entry = cache->Get(key);

  // The cache entry for this font is missing, build it.
  if (cache_entry == cache->end()) {
    ScopedFcPattern pattern(FcPatternCreate());

    // Add pattern for family name.
    std::string font_family = font.GetFontName();
    FcPatternAddString(pattern.get(), FC_FAMILY,
                       reinterpret_cast<const FcChar8*>(font_family.c_str()));

    // Prefer scalable font.
    FcPatternAddBool(pattern.get(), FC_SCALABLE, FcTrue);

    // Add pattern for locale. Fontconfig requires a null-terminated string.
    const std::string locale(locale_tag.tag_string());
    FcPatternAddString(pattern.get(), FC_LANG,
                       reinterpret_cast<const FcChar8*>(locale.c_str()));

    // Add pattern for font style.
    if ((font.GetStyle() & gfx::Font::ITALIC) != 0)
      FcPatternAddInteger(pattern.get(), FC_SLANT, FC_SLANT_ITALIC);

    // Match a font fallback.
    FcConfig* config = GetGlobalFontConfig();
    FcConfigSubstitute(config, pattern.get(), FcMatchPattern);
    FcDefaultSubstitute(pattern.get());

    FallbackFontEntries fallback_font_entries;
    FcResult fc_result;
    FcFontSet* fonts =
        FcFontSort(config, pattern.get(), FcTrue, nullptr, &fc_result);
    if (fonts) {
      // Add each potential fallback font returned by font-config to the
      // set of fallback fonts and keep track of their codepoints coverage.
      for (FcPattern* current_font : FontSetPatterns(*fonts)) {
        if (!IsValidFontFromPattern(current_font)) {
          continue;
        }

        // Retrieve the font identity fields.
        base::FilePath font_path = GetFontPath(current_font);
        int font_ttc_index = GetFontTtcIndex(current_font);

        // Retrieve the charset of the current font.
        FcCharSet* char_set = nullptr;
        fc_result = FcPatternGetCharSet(current_font, FC_CHARSET, 0, &char_set);
        if (fc_result != FcResultMatch || char_set == nullptr)
          continue;

        // Retrieve the font render params.
        FontRenderParams font_params;
        GetFontRenderParamsFromFcPattern(current_font, &font_params);

        fallback_font_entries.emplace_back(font_path, font_ttc_index,
                                           font_params, char_set,
                                           IsFontColor(current_font));
      }
      FcFontSetDestroy(fonts);
    }

    cache_entry = cache->Put(key, std::move(fallback_font_entries));
  }

  struct CodepointQuery {
    UChar32 codepoint = 0;
    std::vector<UChar32> decomposed;
  };

  // Mirror RenderText::ShapeRunsWithFont(), which rejects color-emoji
  // typefaces only for explicit VS-15 (U+FE0E). Without VS-15, Fontconfig's
  // default sort order is preserved (VS-16 and Emoji_Presentation=Yes routing
  // happens earlier in RenderText::ShapeRuns()).
  bool requests_text_presentation = false;
  std::vector<CodepointQuery> queries;
  base::span<const char16_t> text_span(text);
  size_t offset = 0;
  while (offset < text_span.size()) {
    UChar32 c = 0;
    U16_NEXT(text_span, offset, text_span.size(), c);
    if (c == kVariationSelector15) {
      requests_text_presentation = true;
    }
    // Do not count default-ignorable codepoints, as they are ignored by the
    // shaping engine and should not skew fallback font selection.
    if (u_hasBinaryProperty(c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT)) {
      continue;
    }
    queries.push_back({c, UnicodeDecomposeCodepoint(c)});
  }

  if (queries.empty()) {
    return false;
  }

  // Try each font in the cache to find the one with the highest coverage.
  size_t fewest_missing_glyphs = queries.size() + 1;
  FallbackFontEntry* prefered_entry = nullptr;
  std::optional<Font> preferred_font;

  for (auto& entry : cache_entry->second) {
    if (requests_text_presentation && entry.is_color()) {
      continue;
    }

    // Validate that every character has a known glyph in the font.
    size_t missing_glyphs = 0;
    size_t matching_glyphs = 0;
    for (const auto& query : queries) {
      if (entry.HasGlyphForCodepoint(query.codepoint, query.decomposed)) {
        ++matching_glyphs;
      } else {
        ++missing_glyphs;
      }
    }

    if (matching_glyphs > 0 && missing_glyphs < fewest_missing_glyphs) {
      if (requests_text_presentation || missing_glyphs == 0) {
        std::optional<Font> candidate_font = entry.GetFont(font.GetFontSize());
        if (!candidate_font ||
            (requests_text_presentation &&
             TypefaceMayRenderColorEmoji(candidate_font->platform_font()
                                             ->GetNativeSkTypeface()
                                             .get()))) {
          continue;
        }
        preferred_font = std::move(candidate_font);
      }
      fewest_missing_glyphs = missing_glyphs;
      prefered_entry = &entry;
      // The font has coverage for the given text and is a valid fallback font.
      if (missing_glyphs == 0) {
        break;
      }
    }
  }

  // No fonts can be used as font fallback.
  if (!prefered_entry)
    return false;

  if (!preferred_font) {
    preferred_font = prefered_entry->GetFont(font.GetFontSize());
  }
  // The file can't be parsed (e.g. corrupt). This font can't be used as a
  // fallback font.
  if (!preferred_font) {
    return false;
  }

  *result = *preferred_font;
  return true;
}

std::vector<Font> GetFallbackFonts(const Font& font) {
  TRACE_EVENT0("fonts", "gfx::GetFallbackFonts");

  std::string font_family = font.GetFontName();

  // Lookup in the cache for already processed family.
  FallbackFontListCache* font_cache = GetFallbackFontListCacheInstance();
  auto cached_fallback_fonts = font_cache->Get(font_family);
  if (cached_fallback_fonts != font_cache->end()) {
    // Already in cache.
    return cached_fallback_fonts->second;
  }

  // Retrieve the font fallbacks for a given family name.
  FallbackFontList fallback_fonts;
  FcPattern* pattern = FcPatternCreate();
  FcPatternAddString(pattern, FC_FAMILY,
                     reinterpret_cast<const FcChar8*>(font_family.c_str()));

  FcConfig* config = GetGlobalFontConfig();
  if (FcConfigSubstitute(config, pattern, FcMatchPattern) == FcTrue) {
    FcDefaultSubstitute(pattern);
    FcResult result;
    FcFontSet* fonts = FcFontSort(config, pattern, FcTrue, nullptr, &result);
    if (fonts) {
      absl::flat_hash_set<std::string> fallback_names;
      for (FcPattern* fallback_pattern : FontSetPatterns(*fonts)) {
        std::string name_str = GetFontName(fallback_pattern);
        if (name_str.empty()) {
          continue;
        }

        // FontConfig returns multiple fonts with the same family name and
        // different configurations. Check to prevent duplicate family names.
        if (fallback_names.insert(name_str).second)
          fallback_fonts.emplace_back(std::move(name_str), 13);
      }
      FcFontSetDestroy(fonts);
    }
  }
  FcPatternDestroy(pattern);

  // Store the font fallbacks to the cache.
  font_cache->Put(font_family, fallback_fonts);

  return fallback_fonts;
}

namespace {

class CachedFont {
 public:
  // Note: We pass the charset explicitly as callers
  // should not create CachedFont entries without knowing
  // that the FcPattern contains a valid charset.
  CachedFont(FcPattern* pattern, FcCharSet* char_set)
      : supported_characters_(char_set) {
    DCHECK(pattern);
    DCHECK(char_set);
    fallback_font_.name = GetFontName(pattern);
    fallback_font_.filepath = GetFontPath(pattern);
    fallback_font_.ttc_index = GetFontTtcIndex(pattern);
    fallback_font_.is_bold = IsFontBold(pattern);
    fallback_font_.is_italic = IsFontItalic(pattern);
  }

  const FallbackFontData& fallback_font() const { return fallback_font_; }

  bool HasGlyphForCharacter(UChar32 c) const {
    return supported_characters_ && FcCharSetHasChar(supported_characters_, c);
  }

 private:
  FallbackFontData fallback_font_;
  // supported_characters_ is owned by the parent
  // FcFontSet and should never be freed.
  raw_ptr<FcCharSet> supported_characters_;
};

class CachedFontSet {
 public:
  // CachedFontSet takes ownership of the passed FcFontSet.
  static std::unique_ptr<CachedFontSet> CreateForLocale(
      const std::string& locale) {
    FcFontSet* font_set = CreateFcFontSetForLocale(locale);
    return base::WrapUnique(new CachedFontSet(font_set));
  }

  CachedFontSet(const CachedFontSet&) = delete;
  CachedFontSet& operator=(const CachedFontSet&) = delete;

  ~CachedFontSet() {
    fallback_list_.clear();
    FcFontSetDestroy(font_set_);
  }

  bool GetFallbackFontForChar(UChar32 c, FallbackFontData* fallback_font) {
    TRACE_EVENT0("fonts", "gfx::CachedFontSet::GetFallbackFontForChar");

    for (const auto& cached_font : fallback_list_) {
      if (cached_font.HasGlyphForCharacter(c)) {
        *fallback_font = cached_font.fallback_font();
        return true;
      }
    }
    return false;
  }

 private:
  static FcFontSet* CreateFcFontSetForLocale(const std::string& locale) {
    FcPattern* pattern = FcPatternCreate();

    if (!locale.empty()) {
      // FcChar* is unsigned char* so we have to cast.
      FcPatternAddString(pattern, FC_LANG,
                         reinterpret_cast<const FcChar8*>(locale.c_str()));
    }

    FcPatternAddBool(pattern, FC_SCALABLE, FcTrue);

    FcConfigSubstitute(0, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);

    if (locale.empty())
      FcPatternDel(pattern, FC_LANG);

    // The result parameter returns if any fonts were found.
    // We already handle 0 fonts correctly, so we ignore the param.
    FcResult result;
    FcFontSet* font_set = FcFontSort(0, pattern, 0, 0, &result);
    FcPatternDestroy(pattern);

    // The caller will take ownership of this FcFontSet.
    return font_set;
  }

  CachedFontSet(FcFontSet* font_set) : font_set_(font_set) {
    FillFallbackList();
  }

  void FillFallbackList() {
    TRACE_EVENT0("fonts", "gfx::CachedFontSet::FillFallbackList");

    DCHECK(fallback_list_.empty());
    if (!font_set_) {
      return;
    }

    for (FcPattern* pattern : FontSetPatterns(*font_set_)) {
      if (!IsValidFontFromPattern(pattern)) {
        continue;
      }

      // Make sure this font can tell us what characters it has glyphs for.
      FcCharSet* char_set;
      if (FcPatternGetCharSet(pattern, FC_CHARSET, 0, &char_set) !=
          FcResultMatch)
        continue;

      fallback_list_.emplace_back(pattern, char_set);
    }
  }

  raw_ptr<FcFontSet> font_set_;  // Owned by this object.
  // CachedFont has a FcCharset* which points into the FcFontSet.
  // If the FcFontSet is ever destroyed, the fallback list
  // must be cleared first.
  std::vector<CachedFont> fallback_list_;
};

typedef std::map<std::string, std::unique_ptr<CachedFontSet>> FontSetCache;
FontSetCache& GetFontSetsByLocale() {
  static base::NoDestructor<FontSetCache> font_sets_by_locale;
  return *font_sets_by_locale;
}

}  // namespace

FallbackFontData::FallbackFontData() = default;
FallbackFontData::FallbackFontData(const FallbackFontData& other) = default;
FallbackFontData& FallbackFontData::operator=(const FallbackFontData& other) =
    default;

bool GetFallbackFontForChar(UChar32 c,
                            const std::string& locale,
                            FallbackFontData* fallback_font) {
  auto& cached_font_set = GetFontSetsByLocale()[locale];
  if (!cached_font_set)
    cached_font_set = CachedFontSet::CreateForLocale(locale);
  return cached_font_set->GetFallbackFontForChar(c, fallback_font);
}

}  // namespace gfx
