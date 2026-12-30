// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/render_text_harfbuzz.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/containers/hashing_lru_cache.h"
#include "base/containers/span.h"
#include "base/debug/alias.h"
#include "base/feature_list.h"
#include "base/hash/hash.h"
#include "base/i18n/base_i18n_switches.h"
#include "base/i18n/break_iterator.h"
#include "base/i18n/char_iterator.h"
#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_macros.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/current_thread.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "skia/ext/codec_utils.h"
#include "skia/ext/font_utils.h"
#include "third_party/abseil-cpp/absl/container/inlined_vector.h"
#include "third_party/icu/source/common/unicode/ubidi.h"
#include "third_party/icu/source/common/unicode/uscript.h"
#include "third_party/icu/source/common/unicode/utf16.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkFontMetrics.h"
#include "third_party/skia/include/core/SkString.h"
#include "third_party/skia/include/core/SkTypeface.h"
#include "ui/gfx/bidi_line_iterator.h"
#include "ui/gfx/buildflags.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/decorated_text.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_fallback.h"
#include "ui/gfx/font_render_params.h"
#include "ui/gfx/harfbuzz_font_skia.h"
#include "ui/gfx/platform_font.h"
#include "ui/gfx/range/range_f.h"
#include "ui/gfx/skia_util.h"
#include "ui/gfx/switches.h"
#include "ui/gfx/text_utils.h"
#include "ui/gfx/utf16_indexing.h"

#if BUILDFLAG(IS_APPLE)
#include "base/apple/foundation_util.h"
#include "base/mac/mac_util.h"
#include "third_party/skia/include/ports/SkTypeface_mac.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/i18n/android_locale.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(USE_HARFRUST_GFX)
#include <hr-hb.h>
#else
#include <hb.h>
#endif

namespace gfx {

namespace {

// Text length limit. Longer strings are slow and not fully tested.
const size_t kMaxTextLength = 10000;

// The maximum number of scripts a Unicode character can belong to. This value
// is arbitrarily chosen to be a good limit because it is unlikely for a single
// character to belong to more scripts.
const size_t kMaxScripts = 32;
// Keep the script buffer on the stack to avoid per-call heap allocations in
// GetScriptExtensions(), ScriptSetIntersect(), and ScriptInterval().
using ScriptVector = absl::InlinedVector<UScriptCode, kMaxScripts>;

// A kill switch to ignore (copy the previous value) of the script extension
// property, in case problems occur by changes in ICU/CLDR.
// Be aware that this feature is off-by-default, unlike other kill switches.
BASE_FEATURE(kCombiningMarkScript, base::FEATURE_DISABLED_BY_DEFAULT);

bool IsCombiningMarkScriptEnabled() {
  static bool is_enabled = false;
  static std::once_flag once_flag;
  std::call_once(once_flag, [] {
    is_enabled = base::FeatureList::IsEnabled(kCombiningMarkScript);
  });
  return is_enabled;
}

bool IsCombiningMarkCodepoint(UChar32 codepoint) {
  return U_GET_GC_MASK(codepoint) & U_GC_M_MASK;
}

// Returns whether the codepoint has the 'extended pictographic' property.
bool IsExtendedPictographicCodepoint(UChar32 codepoint) {
  return u_hasBinaryProperty(codepoint, UCHAR_EXTENDED_PICTOGRAPHIC);
}

// Returns whether the codepoint has emoji properties.
bool IsEmojiRelatedCodepoint(UChar32 codepoint) {
  return u_hasBinaryProperty(codepoint, UCHAR_EMOJI) ||
         u_hasBinaryProperty(codepoint, UCHAR_EMOJI_PRESENTATION) ||
         u_hasBinaryProperty(codepoint, UCHAR_REGIONAL_INDICATOR);
}

// Variation Selector-15 (U+FE0E) and Variation Selector-16 (U+FE0F) are
// zero-width "modifiers" that follow a base codepoint to request,
// respectively, text or emoji presentation per Unicode UTS #51.
constexpr UChar32 kVariationSelector15 = 0xFE0E;
constexpr UChar32 kVariationSelector16 = 0xFE0F;

// Returns true if `text` requests emoji (color) presentation, either via
// an explicit U+FE0F (VS-16) selector or via a codepoint whose Unicode
// `Emoji_Presentation` property is Yes (i.e. defaults to emoji style even
// without VS-16, such as U+1F004 MAHJONG TILE RED DRAGON or U+1F3B2 GAME
// DIE). Per Unicode UTS #51, VS-16 is the canonical signal that the user
// wants the preceding character rendered with emoji presentation, and
// `Emoji_Presentation=Yes` codepoints already imply that signal on their
// own. Treating either as a request is intentional and conservative:
//
//   * If the run is `<text-default emoji> + VS-16` (e.g. "♦\uFE0F",
//     "©\uFE0F"), the platform color emoji font has a glyph and the run is
//     correctly rendered in color.
//   * If the run is `<emoji-default emoji> + VS-16` (e.g. "😀\uFE0F"), the
//     run was already going to render in color via the existing pipeline;
//     letting it shape with the color emoji font produces the same result.
//   * If the run only has VS-16 next to characters the color emoji font
//     does not cover (e.g. ASCII letters with stray VS-16, or an orphaned
//     VS-16), shaping with the color emoji font produces missing glyphs and
//     the run falls through to the existing primary/fallback pipeline,
//     yielding the same result as today.
//
// The earlier, more restrictive heuristic that required `Emoji && !
// Emoji_Presentation` immediately before VS-16 was found to leave a real
// rendering inconsistency: whether a tab title rendered in color depended
// on which characters happened to be in the same run (the OS-level
// fallback path is triggered only when shaping reports missing glyphs, so
// a string like "©️®️‼️⁉️™️ℹ️↔️↕️…" rendered monochrome on Windows while
// the shorter substring "ℹ️↔️↕️…" rendered in color, because some glyphs
// in the longer string were absent from the system text font and forced a
// fallback that incidentally colored the rest). Treating VS-16 as the
// trigger removes that dependency on incidental font coverage and aligns
// native UI with how Blink treats VS-16 in Web content. Extending the
// trigger to `Emoji_Presentation=Yes` codepoints fixes the analogous
// Windows-only issue where bare default-emoji codepoints (notably the
// U+1F000-U+1F02F Mahjong/Domino/Playing-Card block) rendered monochrome
// because the OS font fallback returned Segoe UI Symbol instead of Segoe
// UI Emoji; macOS already gets this right via CoreText's cascade list.
// VS-15 (text presentation) is handled separately by
// RunRequestsTextPresentation at the call site and takes precedence.
bool RunRequestsEmojiPresentation(std::u16string_view text) {
  if (text.find(kVariationSelector16) != std::u16string_view::npos) {
    return true;
  }
  for (base::i18n::UTF16CharIterator iter(text); !iter.end(); iter.Advance()) {
    if (u_hasBinaryProperty(iter.get(), UCHAR_EMOJI_PRESENTATION)) {
      return true;
    }
  }
  return false;
}

// Returns true if `text` contains U+FE0E (VS-15). Per Unicode UTS #51, VS-15
// is the canonical signal that the user wants the preceding character
// rendered with text presentation. This is the dual of
// RunRequestsEmojiPresentation: in native UI (gfx::RenderText) the
// OS-provided font fallback will happily return the platform color emoji
// font for emoji-default codepoints (e.g. U+1F310 GLOBE WITH MERIDIANS +
// VS-15) because that font has the glyph, even though VS-15
// explicitly requests text style. Blink avoids this in Web content via
// FontFallbackPriority + ColorTableLookup; we mirror that policy here by
// refusing to use a color-emoji typeface to shape any run that contains
// VS-15. See ShapeRunsWithFont.
bool RunRequestsTextPresentation(std::u16string_view text) {
  return text.find(kVariationSelector15) != std::u16string_view::npos;
}

constexpr char16_t kZeroWidthJoiner = 0x200D;
constexpr char16_t kCombiningEnclosingCircleBackslash = 0x20E0;

// Returns true if `text` contains a bare text-default emoji: a codepoint with
// the Unicode `Emoji` property but not `Emoji_Presentation` (e.g. U+2764 HEAVY
// BLACK HEART or U+2600 BLACK SUN WITH RAYS) in a run that nothing gives emoji
// presentation. Per Unicode UTS #51 such codepoints default to text
// presentation. To stay aligned with Blink's emoji segmentation (see
// third_party/emoji-segmenter), the run doesn't qualify if it contains:
//   * VS-15, VS-16 or an `Emoji_Presentation=Yes` codepoint, which the other
//     passes in ShapeRuns handle (see RunRequestsTextPresentation and
//     RunRequestsEmojiPresentation);
//   * an `Emoji_Modifier_Base` codepoint (e.g. U+270C VICTORY HAND), which
//     Blink presents as emoji even on its own;
//   * U+200D ZERO WIDTH JOINER or U+20E0 COMBINING ENCLOSING CIRCLE BACKSLASH,
//     because Blink presents emoji ZWJ sequences and emoji followed by U+20E0
//     as emoji.
// Keycap bases (0-9, '#' and '*') have the `Emoji` property only so that they
// can form keycap sequences, so on their own they don't count.
bool RunHasBareTextDefaultEmoji(std::u16string_view text) {
  if (RunRequestsEmojiPresentation(text) || RunRequestsTextPresentation(text)) {
    return false;
  }
  bool has_text_default_emoji = false;
  for (base::i18n::UTF16CharIterator iter(text); !iter.end(); iter.Advance()) {
    const UChar32 codepoint = iter.get();
    if (codepoint == kZeroWidthJoiner ||
        codepoint == kCombiningEnclosingCircleBackslash ||
        u_hasBinaryProperty(codepoint, UCHAR_EMOJI_MODIFIER_BASE)) {
      return false;
    }
    // Since RunRequestsEmojiPresentation() returned false, any `Emoji`
    // codepoint here is text-default.
    if (u_hasBinaryProperty(codepoint, UCHAR_EMOJI) &&
        !base::IsAsciiDigit(codepoint) && codepoint != '#' &&
        codepoint != '*') {
      has_text_default_emoji = true;
    }
  }
  return has_text_default_emoji;
}

// Returns true if `typeface` provides color emoji glyphs. Mirrors the table
// set used by Blink's ColorTableLookup so native UI behavior stays aligned
// with Web content.
bool TypefaceHasColorEmojiTable(SkTypeface* typeface) {
  if (!typeface) {
    return false;
  }
  static constexpr SkFontTableTag kCOLR = SkSetFourByteTag('C', 'O', 'L', 'R');
  static constexpr SkFontTableTag kCBDT = SkSetFourByteTag('C', 'B', 'D', 'T');
  static constexpr SkFontTableTag kSbix = SkSetFourByteTag('s', 'b', 'i', 'x');
  return typeface->getTableSize(kCOLR) > 0 ||
         typeface->getTableSize(kCBDT) > 0 || typeface->getTableSize(kSbix) > 0;
}

// Returns the system color emoji font family name on this platform, or
// nullptr when there is no well-defined platform color emoji font.
const char* GetPlatformColorEmojiFontName() {
#if BUILDFLAG(IS_WIN)
  return "Segoe UI Emoji";
#elif BUILDFLAG(IS_APPLE)
  return "Apple Color Emoji";
#elif BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  return "Noto Color Emoji";
#else
  return nullptr;
#endif
}

// Returns the system font family to try before normal fallback for explicit
// emoji text-presentation (VS-15) runs. This is only needed on Windows: after
// we skip Segoe UI Emoji below, DirectWrite fallback can leave emoji-default
// VS-15 runs without a monochrome candidate and render tofu. Blink's Windows
// text-emoji fallback order prefers Segoe UI Symbol for this case, and this
// pre-pass mirrors that behavior. Other platforms currently find an
// appropriate monochrome fallback after skipping their color emoji fonts, so
// they do not need a hard-coded text-emoji family here.
//
// On Windows the same family is also tried, before DirectWrite fallback, for
// bare text-default emoji that the primary fonts don't cover (see
// RunHasBareTextDefaultEmoji): DirectWrite returns Segoe UI Emoji for many of
// those, whereas Blink prefers Segoe UI Symbol. Other platforms still use the
// OS fallback for them.
const char* GetPlatformTextEmojiFontName() {
#if BUILDFLAG(IS_WIN)
  return "Segoe UI Symbol";
#else
  return nullptr;
#endif
}

// Returns true for the platform's well-known color emoji family even when
// table probing does not expose COLR/CBDT/sbix reliably. Windows DirectWrite
// typefaces in particular can still render color emoji through Segoe UI Emoji
// even if `TypefaceHasColorEmojiTable()` is not enough to identify them, so
// use the family name as a conservative backstop for VS-15 filtering.
bool TypefaceIsKnownPlatformColorEmojiFont(SkTypeface* typeface) {
  const char* color_emoji_font_name = GetPlatformColorEmojiFontName();
  if (!typeface || !color_emoji_font_name) {
    return false;
  }

  SkString family_name;
  typeface->getFamilyName(&family_name);
  return base::EqualsCaseInsensitiveASCII(family_name.c_str(),
                                          color_emoji_font_name);
}

bool TypefaceMayRenderColorEmoji(SkTypeface* typeface) {
  return TypefaceHasColorEmojiTable(typeface) ||
         TypefaceIsKnownPlatformColorEmojiFont(typeface);
}

// Returns true if |codepoint| is a bracket. This is used to avoid "matching"
// brackets picking different font fallbacks, thereby appearing mismatched.
bool IsBracket(UChar32 codepoint) {
  return u_getIntPropertyValue(codepoint, UCHAR_BIDI_PAIRED_BRACKET_TYPE) !=
         U_BPT_NONE;
}

// Returns a vector containing the script and the script extensions of the
// Unicode |codepoint|, as reported by ICU.
ScriptVector GetScriptExtensionsFromIcu(UChar32 codepoint) {
  UErrorCode icu_error = U_ZERO_ERROR;
  ScriptVector result;
  result.resize(kMaxScripts);
  size_t count = uscript_getScriptExtensions(codepoint, result.data(),
                                             result.size(), &icu_error);
  CHECK_NE(icu_error, U_BUFFER_OVERFLOW_ERROR) << " #ext: " << count;
  if (U_FAILURE(icu_error))
    return {};
  result.resize(count);

  return result;
}

// Returns a vector containing the script and the script extensions of the
// Unicode |codepoint|.
ScriptVector GetScriptExtensions(UChar32 codepoint) {
  // Most UI text is ASCII, so avoid the ICU lookup for it. ASCII letters are
  // Latin and all other ASCII code points are Common, without extensions.
  if (codepoint >= 0 && codepoint < 0x80) {
    ScriptVector result = {base::IsAsciiAlpha(codepoint) ? USCRIPT_LATIN
                                                         : USCRIPT_COMMON};
    DCHECK(result == GetScriptExtensionsFromIcu(codepoint));
    return result;
  }
  return GetScriptExtensionsFromIcu(codepoint);
}

// Intersects the script extensions set of |codepoint| with |result| and writes
// to |result|.
void ScriptSetIntersect(UChar32 codepoint, ScriptVector& result) {
  // The recommended implementation strategy is to treat all the characters of a
  // combining character sequence, including spacing combining marks, as having
  // the Script property value of the first character in the sequence.
  // https://www.unicode.org/reports/tr24/#Nonspacing_Marks
  if (IsCombiningMarkScriptEnabled() && IsCombiningMarkCodepoint(codepoint)) {
    return;
  }

  // Each codepoint has a Script property and a Script Extensions (Scx)
  // property.
  //
  // The implicit Script property values 'Common' and 'Inherited' indicate that
  // a codepoint is widely used in many scripts, rather than being associated
  // to a specific script.
  //
  // However, some codepoints that are assigned a value of 'Common' or
  // 'Inherited' are not commonly used with all scripts, but rather only with a
  // limited set of scripts. The Script Extension property is used to specify
  // the set of script which borrow the codepoint.
  //
  // Calls to GetScriptExtensions(...) return the set of scripts where the
  // codepoints can be used.
  // (see table 7 from http://www.unicode.org/reports/tr24/tr24-29.html)
  //
  //     Script     Script Extensions   ->  Results
  //  1) Common       {Common}          ->  {Common}
  //     Inherited    {Inherited}       ->  {Inherited}
  //  2) Latin        {Latn}            ->  {Latn}
  //     Inherited    {Latn}            ->  {Latn}
  //  3) Common       {Hira Kana}       ->  {Hira Kana}
  //     Inherited    {Hira Kana}       ->  {Hira Kana}
  //  4) Devanagari   {Deva Dogr Kthi Mahj}  ->  {Deva Dogr Kthi Mahj}
  //     Myanmar      {Cakm Mymr Tale}  ->  {Cakm Mymr Tale}
  //
  // For most of the codepoints, the script extensions set contains only one
  // element. For CJK codepoints, it's common to see 3-4 scripts. For really
  // rare cases, the set can go above 20 scripts.
  ScriptVector extensions = GetScriptExtensions(codepoint);

  // Implicit script 'inherited' is inheriting scripts from preceding codepoint.
  if (extensions.size() == 1 && extensions[0] == USCRIPT_INHERITED) {
    return;
  }

  CHECK(!std::ranges::contains(extensions, USCRIPT_INHERITED));

  absl::erase_if(result, [&](auto script) {
    return !std::ranges::contains(extensions, script);
  });
}

struct GraphemeProperties {
  bool has_control = false;
  bool has_bracket = false;
  bool has_pictographic = false;
  bool has_emoji = false;
  UBlockCode block = UBLOCK_NO_BLOCK;
};

// Returns the properties for the codepoints part of the given text.
GraphemeProperties RetrieveGraphemeProperties(std::u16string_view text,
                                              bool retrieve_block) {
  GraphemeProperties properties;
  bool first_char = true;
  for (base::i18n::UTF16CharIterator iter(text); !iter.end(); iter.Advance()) {
    const UChar32 codepoint = iter.get();

    if (first_char) {
      first_char = false;
      if (retrieve_block)
        properties.block = ublock_getCode(codepoint);
    }

    if (codepoint == '\n' || codepoint == '\r' || codepoint == ' ')
      properties.has_control = true;
    if (IsBracket(codepoint))
      properties.has_bracket = true;
    if (IsExtendedPictographicCodepoint(codepoint))
      properties.has_pictographic = true;
    if (IsEmojiRelatedCodepoint(codepoint))
      properties.has_emoji = true;
  }

  return properties;
}

// Return whether the grapheme properties are compatible and the grapheme can
// be merge together in the same grapheme cluster.
bool AreGraphemePropertiesCompatible(const GraphemeProperties& first,
                                     const GraphemeProperties& second) {
  // There are 5 constrains to grapheme to be compatible.
  // 1) The newline character and control characters should form a single run so
  //  that the line breaker can handle them easily.
  // 2) Parentheses should be put in a separate run to avoid using different
  // fonts while rendering matching parentheses (see http://crbug.com/396776).
  // 3) Pictographic graphemes should be put in separate run to avoid altering
  // fonts selection while rendering adjacent text (see
  // http://crbug.com/278913).
  // 4) Emoji graphemes should be put in separate run (see
  // http://crbug.com/530021 and http://crbug.com/533721).
  // 5) The 'COMMON' script needs to be split by unicode block. Codepoints are
  // spread across blocks and supported with different fonts.
  return !first.has_control && !second.has_control &&
         first.has_bracket == second.has_bracket &&
         first.has_pictographic == second.has_pictographic &&
         first.has_emoji == second.has_emoji && first.block == second.block;
}

// Splits a text into graphemes with one ICU break iterator that walks forward
// over the text. The callers cut the graphemes at the end of the run they are
// splitting. A grapheme break only depends on the text before it and the next
// character, so a run that starts at a grapheme boundary has the same graphemes
// as the text. After a grapheme was cut, the next run starts inside a grapheme,
// so the iterator restarts there, as if the text started there.
class RunGraphemeIterator {
 public:
  explicit RunGraphemeIterator(std::u16string_view text)
      : text_(text),
        icu_iterator_(text, base::i18n::BreakIterator::BREAK_CHARACTER) {
    CHECK(icu_iterator_.Init());
  }

  // Returns the start of the next grapheme.
  size_t pos() const { return pos_; }

  // Returns the next grapheme, cut at |end|. Does not move pos(); call Skip()
  // to move past it.
  std::u16string_view GetNextGrapheme(size_t end) {
    DCHECK_LT(pos_, end);
    DCHECK_LE(end, text_.size());
    if (pos_ == grapheme_.end()) {
      ReadGrapheme();
    } else if (grapheme_.start() < pos_ && pos_ < grapheme_.end()) {
      // The previous grapheme was cut, so |pos_| is inside |grapheme_|.
      // Restart ICU at |pos_|, as if the text started there.
      icu_iterator_.SetText(text_.substr(pos_));
      offset_ = pos_;
      ReadGrapheme();
    }
    return text_.substr(pos_, std::min<size_t>(grapheme_.end(), end) - pos_);
  }

  // Moves pos() past |grapheme|, which was returned by GetNextGrapheme().
  void Skip(std::u16string_view grapheme) { pos_ += grapheme.size(); }

 private:
  // Reads the grapheme at |pos_| from ICU into |grapheme_|.
  void ReadGrapheme() {
    CHECK(icu_iterator_.Advance());
    grapheme_ = Range(pos_, offset_ + icu_iterator_.pos());
  }

  const std::u16string_view text_;
  base::i18n::BreakIterator icu_iterator_;
  // Where the text of |icu_iterator_| starts in |text_|.
  size_t offset_ = 0;
  // The last grapheme read from |icu_iterator_|.
  Range grapheme_;
  // The start of the next grapheme.
  size_t pos_ = 0;
};

// Returns the next run, which starts at the position of |grapheme_iterator|,
// and moves |grapheme_iterator| to its end. This function is finding the
// breaking point where grapheme properties are no longer compatible
// (see: UNICODE TEXT SEGMENTATION (http://unicode.org/reports/tr29/).
// Breaks before |run_end| and force break after the grapheme starting at
// |run_break|.
Range FindRunBreakingCharacter(UScriptCode script,
                               size_t run_break,
                               size_t run_end,
                               RunGraphemeIterator& grapheme_iterator) {
  const bool is_common_script = (script == USCRIPT_COMMON);
  const size_t run_start = grapheme_iterator.pos();

  // Retrieve the first grapheme and its codepoint properties.
  const std::u16string_view first_grapheme_text =
      grapheme_iterator.GetNextGrapheme(run_end);
  const GraphemeProperties first_grapheme_properties =
      RetrieveGraphemeProperties(first_grapheme_text, is_common_script);
  grapheme_iterator.Skip(first_grapheme_text);

  // Append subsequent graphemes in this grapheme cluster if they are
  // compatible, otherwise break the current run.
  while (grapheme_iterator.pos() < run_end) {
    const std::u16string_view current_grapheme_text =
        grapheme_iterator.GetNextGrapheme(run_end);
    const GraphemeProperties current_grapheme_properties =
        RetrieveGraphemeProperties(current_grapheme_text, is_common_script);

    if (!AreGraphemePropertiesCompatible(first_grapheme_properties,
                                         current_grapheme_properties)) {
      break;
    }

    // Break if the beginning of this grapheme is after |run_break|.
    if (grapheme_iterator.pos() >= run_break) {
      break;
    }
    grapheme_iterator.Skip(current_grapheme_text);
  }

  return Range(run_start, grapheme_iterator.pos());
}

// Find the longest sequence of characters from 0 and up to |length| that have
// at least one common UScriptCode value. Writes the common script value to
// |script| and returns the length of the sequence. Takes the characters' script
// extensions into account. http://www.unicode.org/reports/tr24/#ScriptX
//
// Consider 3 characters with the script values {Kana}, {Hira, Kana}, {Kana}.
// Without script extensions only the first script in each set would be taken
// into account, resulting in 3 runs where 1 would be enough.
size_t ScriptInterval(std::u16string_view text,
                      size_t start,
                      size_t length,
                      UScriptCode* script) {
  DCHECK_GT(length, 0U);

  base::i18n::UTF16CharIterator char_iterator(text.substr(start, length));

  ScriptVector scripts = GetScriptExtensions(char_iterator.get());
  *script = scripts[0];

  while (char_iterator.Advance()) {
    ScriptSetIntersect(char_iterator.get(), scripts);
    if (scripts.empty()) {
      return char_iterator.array_pos();
    }
    *script = scripts[0];
  }

  return length;
}

// A port of hb_icu_script_to_script because harfbuzz on CrOS is built without
// hb-icu. See http://crbug.com/356929
inline hb_script_t ICUScriptToHBScript(UScriptCode script) {
  if (script == USCRIPT_INVALID_CODE)
    return HB_SCRIPT_INVALID;
  return hb_script_from_string(uscript_getShortName(script), -1);
}

bool FontWasAlreadyTried(const sk_sp<SkTypeface>& typeface,
                         const base::flat_set<SkTypefaceID>& fallback_fonts) {
  return fallback_fonts.contains(typeface->uniqueID());
}

void MarkFontAsTried(const sk_sp<SkTypeface>& typeface,
                     base::flat_set<SkTypefaceID>* fallback_fonts) {
  fallback_fonts->insert(typeface->uniqueID());
}

// Returns the line index considering the newline character. Line index is
// incremented if the caret is right after the newline character, i.e, the
// cursor affinity is |CURSOR_BACKWARD| while containing the newline character.
size_t LineIndexForNewline(const size_t line_index,
                           std::u16string_view text,
                           const internal::LineSegment& segment,
                           const SelectionModel& caret) {
  bool at_newline = internal::IsNewlineSegment(text, segment) &&
                    caret.caret_affinity() == CURSOR_BACKWARD;
  return line_index + (at_newline ? 1 : 0);
}

// Helper template function for |TextRunHarfBuzz::GetClusterAt()|. |Iterator|
// can be a forward or reverse iterator type depending on the text direction.
// Returns true on success, or false if an error is encountered.
template <class Iterator>
bool GetClusterAtImpl(size_t pos,
                      Range range,
                      Iterator elements_begin,
                      Iterator elements_end,
                      bool reversed,
                      Range* chars,
                      Range* glyphs) {
  Iterator element = std::upper_bound(elements_begin, elements_end, pos);
  if (element == elements_begin) {
    *chars = range;
    *glyphs = Range();
    return false;
  }

  chars->set_end(element == elements_end ? range.end() : *element);
  glyphs->set_end(reversed ? elements_end - element : element - elements_begin);
  while (--element != elements_begin && *element == *(element - 1));
  chars->set_start(*element);
  glyphs->set_start(
      reversed ? elements_end - element : element - elements_begin);
  if (reversed)
    *glyphs = Range(glyphs->end(), glyphs->start());

  DCHECK(!chars->is_reversed());
  DCHECK(!chars->is_empty());
  DCHECK(!glyphs->is_reversed());
  DCHECK(!glyphs->is_empty());
  return true;
}

// Internal class to generate Line structures. If |multiline| is true, the text
// is broken into lines at |words| boundaries such that each line is no longer
// than |max_width|. If |multiline| is false, only outputs a single Line from
// the given runs. |min_baseline| and |min_height| are the minimum baseline and
// height for each line.
// TODO(ckocagil): Expose the interface of this class in the header and test
//                 this class directly.
class HarfBuzzLineBreaker {
 public:
  HarfBuzzLineBreaker(size_t max_width,
                      int min_baseline,
                      float min_height,
                      float glyph_height_for_test,
                      WordWrapBehavior word_wrap_behavior,
                      std::u16string_view text,
                      const internal::TextRunList& run_list)
      : max_width_((max_width == 0) ? SK_ScalarMax : SkIntToScalar(max_width)),
        min_baseline_(min_baseline),
        min_height_(min_height),
        glyph_height_for_test_(glyph_height_for_test),
        word_wrap_behavior_(word_wrap_behavior),
        text_(text),
        run_list_(run_list),
        max_descent_(0),
        max_ascent_(0),
        text_x_(0),
        available_width_(max_width_) {
    AdvanceLine();
  }

  HarfBuzzLineBreaker(const HarfBuzzLineBreaker&) = delete;
  HarfBuzzLineBreaker& operator=(const HarfBuzzLineBreaker&) = delete;

  // Constructs a single line for |text_| using |run_list_|.
  void ConstructSingleLine() {
    for (size_t i = 0; i < run_list_->size(); i++) {
      const internal::TextRunHarfBuzz& run = *(run_list_->runs()[i]);
      internal::LineSegment segment;
      segment.run = i;
      segment.char_range = run.range;
      segment.x_range = RangeF(SkScalarToFloat(text_x_),
                               SkScalarToFloat(text_x_) + run.shape.width);
      AddLineSegment(segment, false);
    }
  }

  // Constructs multiple lines for |text_| based on words iteration approach.
  void ConstructMultiLines() {
    // Get an iterator that pass through valid line breaking positions.
    // See https://www.unicode.org/reports/tr14/tr14-11.html for lines breaking.
    base::i18n::BreakIterator words(text_,
                                    base::i18n::BreakIterator::BREAK_LINE);
    const bool success = words.Init();
    DCHECK(success);
    if (!success)
      return;

    while (words.Advance()) {
      const Range word_range = Range(words.prev(), words.pos());
      std::vector<internal::LineSegment> word_segments;
      SkScalar word_width = GetWordWidth(word_range, &word_segments);

      // If the last word is '\n', we should advance a new line after adding
      // the word to the current line.
      bool new_line = false;
      if (!word_segments.empty() &&
          internal::IsNewlineSegment(text_, word_segments.back())) {
        new_line = true;

        // Subtract the width of newline segments, they are not drawn.
        if (word_segments.size() != 1u || available_width_ != max_width_)
          word_width -= word_segments.back().width();
      }

      // If the word is not the first word in the line and it can't fit into
      // the current line, advance a new line.
      if (word_width > available_width_ && available_width_ != max_width_)
        AdvanceLine();
      if (!word_segments.empty())
        AddWordToLine(word_segments);
      if (new_line)
        AdvanceLine();
    }
  }

  // Finishes line breaking and outputs the results. Can be called at most once.
  void FinalizeLines(std::vector<internal::Line>* lines, SizeF* size) {
    DCHECK(!lines_.empty());
    // If the last character of the text is a new line character, then the last
    // line is any empty string, which contains no segments. This means that the
    // display_text_index will not have been set in AdvanceLine. So here, set
    // display_text_index to the text length, which is the true text index of
    // the final line.
    internal::Line* line = &lines_.back();
    if (line->display_text_index == 0)
      line->display_text_index = text_.size();
    // Add an empty line to finish the line size calculation and remove it.
    AdvanceLine();
    lines_.pop_back();
    *size = total_size_;
    lines->swap(lines_);
  }

 private:
  // A (line index, segment index) pair that specifies a segment in |lines_|.
  typedef std::pair<size_t, size_t> SegmentHandle;

  internal::LineSegment* SegmentFromHandle(const SegmentHandle& handle) {
    return &lines_[handle.first].segments[handle.second];
  }

  // Finishes the size calculations of the last Line in |lines_|. Adds a new
  // Line to the back of |lines_|.
  void AdvanceLine() {
    if (!lines_.empty()) {
      internal::Line* line = &lines_.back();
      // Compute the line start while the line segments are in the logical order
      // so that the start of the line is the start of the char range,
      // regardless of i18n.
      if (!line->segments.empty())
        line->display_text_index = line->segments[0].char_range.start();
      std::sort(line->segments.begin(), line->segments.end(),
                [this](const internal::LineSegment& s1,
                       const internal::LineSegment& s2) -> bool {
                  return run_list_->logical_to_visual(s1.run) <
                         run_list_->logical_to_visual(s2.run);
                });

      line->size.set_height(
          glyph_height_for_test_
              ? glyph_height_for_test_
              : std::max(min_height_, max_descent_ + max_ascent_));

      line->baseline = std::max(min_baseline_, SkScalarRoundToInt(max_ascent_));
      line->preceding_heights = base::ClampCeil(total_size_.height());
      // Subtract newline segment's width from |total_size_| because it's not
      // drawn.
      float line_width = line->size.width();
      if (!line->segments.empty() &&
          internal::IsNewlineSegment(text_, line->segments.back())) {
        line_width -= line->segments.back().width();
      }
      if (line->segments.size() > 1 &&
          internal::IsNewlineSegment(text_, line->segments.front())) {
        line_width -= line->segments.front().width();
      }
      total_size_.set_height(total_size_.height() + line->size.height());
      total_size_.set_width(std::max(total_size_.width(), line_width));
    }
    max_descent_ = 0;
    max_ascent_ = 0;
    available_width_ = max_width_;
    lines_.push_back(internal::Line());
  }

  // Adds word to the current line. A word may contain multiple segments. If the
  // word is the first word in line and its width exceeds |available_width_|,
  // ignore/truncate/wrap it according to |word_wrap_behavior_|.
  void AddWordToLine(const std::vector<internal::LineSegment>& word_segments) {
    DCHECK(!lines_.empty());
    DCHECK(!word_segments.empty());

    bool has_truncated = false;
    for (const internal::LineSegment& segment : word_segments) {
      if (has_truncated)
        break;

      if (internal::IsNewlineSegment(text_, segment) ||
          segment.width() <= available_width_ ||
          word_wrap_behavior_ == IGNORE_LONG_WORDS) {
        AddLineSegment(segment, true);
      } else {
        DCHECK(word_wrap_behavior_ == TRUNCATE_LONG_WORDS ||
               word_wrap_behavior_ == WRAP_LONG_WORDS);
        has_truncated = (word_wrap_behavior_ == TRUNCATE_LONG_WORDS);

        const internal::TextRunHarfBuzz& run =
            *(run_list_->runs()[segment.run]);
        internal::LineSegment remaining_segment = segment;
        while (!remaining_segment.char_range.is_empty()) {
          size_t cutoff_pos = GetCutoffPos(remaining_segment);
          SkScalar width = run.GetGlyphWidthForCharRange(
              Range(remaining_segment.char_range.start(), cutoff_pos));
          if (remaining_segment.char_range.start() != cutoff_pos) {
            internal::LineSegment cut_segment;
            cut_segment.run = remaining_segment.run;
            cut_segment.char_range =
                Range(remaining_segment.char_range.start(), cutoff_pos);
            cut_segment.x_range = RangeF(SkScalarToFloat(text_x_),
                                         SkScalarToFloat(text_x_ + width));
            AddLineSegment(cut_segment, true);
            // Updates old segment range.
            remaining_segment.char_range.set_start(cutoff_pos);
            remaining_segment.x_range.set_start(SkScalarToFloat(text_x_));
          }
          if (has_truncated)
            break;
          if (!remaining_segment.char_range.is_empty())
            AdvanceLine();
        }
      }
    }
  }

  // Add a line segment to the current line. Note that, in order to keep the
  // visual order correct for ltr and rtl language, we need to merge segments
  // that belong to the same run.
  void AddLineSegment(const internal::LineSegment& segment, bool multiline) {
    DCHECK(!lines_.empty());
    internal::Line* line = &lines_.back();
    const internal::TextRunHarfBuzz& run = *(run_list_->runs()[segment.run]);
    if (!line->segments.empty()) {
      internal::LineSegment& last_segment = line->segments.back();
      // Merge segments that belong to the same run.
      if (last_segment.run == segment.run) {
        DCHECK_EQ(last_segment.char_range.end(), segment.char_range.start());
        // Check there is less than a pixel between one run and the next.
        DCHECK_LE(
            std::abs(last_segment.x_range.end() - segment.x_range.start()),
            1.0f);
        last_segment.char_range.set_end(segment.char_range.end());
        last_segment.x_range.set_end(SkScalarToFloat(text_x_) +
                                     segment.width());
        if (run.font_params.is_rtl &&
            last_segment.char_range.end() == run.range.end())
          UpdateRTLSegmentRanges();
        line->size.set_width(line->size.width() + segment.width());
        text_x_ += segment.width();
        available_width_ -= segment.width();
        return;
      }
    }
    line->segments.push_back(segment);
    line->size.set_width(line->size.width() + segment.width());

    // Newline characters are not drawn for multi-line, ignore their metrics.
    if (!multiline || !internal::IsNewlineSegment(text_, segment)) {
      SkFont font(run.font_params.skia_face, run.font_params.font_size);
      font.setEdging(run.font_params.render_params.antialiasing
                         ? SkFont::Edging::kAntiAlias
                         : SkFont::Edging::kAlias);
      SkFontMetrics metrics;
      font.getMetrics(&metrics);

      // max_descent_ is y-down, fDescent is y-down, baseline_offset is y-down
      max_descent_ = std::max(
          max_descent_, metrics.fDescent + run.font_params.baseline_offset);
      // max_ascent_ is y-up, fAscent is y-down, baseline_offset is y-down
      max_ascent_ = std::max(
          max_ascent_, -(metrics.fAscent + run.font_params.baseline_offset));
    }

    if (run.font_params.is_rtl) {
      rtl_segments_.push_back(
          SegmentHandle(lines_.size() - 1, line->segments.size() - 1));
      // If this is the last segment of an RTL run, reprocess the text-space x
      // ranges of all segments from the run.
      if (segment.char_range.end() == run.range.end())
        UpdateRTLSegmentRanges();
    }
    text_x_ += segment.width();
    available_width_ -= segment.width();
  }

  // Finds the end position |end_pos| in |segment| where the preceding width is
  // no larger than |available_width_|.
  size_t GetCutoffPos(const internal::LineSegment& segment) const {
    DCHECK(!segment.char_range.is_empty());
    const internal::TextRunHarfBuzz& run =
        *(run_list_->runs()[segment.run]).get();
    size_t end_pos = segment.char_range.start();
    SkScalar width = 0;
    while (end_pos < segment.char_range.end()) {
      const SkScalar char_width =
          run.GetGlyphWidthForCharRange(Range(end_pos, end_pos + 1));
      if (width + char_width > available_width_)
        break;
      width += char_width;
      end_pos++;
    }

    const size_t valid_end_pos = std::max(
        segment.char_range.start(), FindValidBoundaryBefore(text_, end_pos));
    if (end_pos != valid_end_pos) {
      end_pos = valid_end_pos;
      width = run.GetGlyphWidthForCharRange(
          Range(segment.char_range.start(), end_pos));
    }

    // |max_width_| might be smaller than a single character. In this case we
    // need to put at least one character in the line. Note that, we should
    // not separate surrogate pair or combining characters.
    // See RenderTextTest.Multiline_MinWidth for an example.
    if (width == 0 && available_width_ == max_width_ &&
        end_pos < segment.char_range.end()) {
      end_pos = std::min(segment.char_range.end(),
                         FindValidBoundaryAfter(text_, end_pos + 1));
    }

    return end_pos;
  }

  // Gets the glyph width for |word_range|, and splits the |word| into different
  // segments based on its runs.
  SkScalar GetWordWidth(const Range& word_range,
                        std::vector<internal::LineSegment>* segments) const {
    if (word_range.is_empty() || segments == nullptr)
      return 0;
    size_t run_start_index = run_list_->GetRunIndexAt(word_range.start());
    size_t run_end_index = run_list_->GetRunIndexAt(word_range.end() - 1);
    SkScalar width = 0;
    for (size_t i = run_start_index; i <= run_end_index; i++) {
      const internal::TextRunHarfBuzz& run = *(run_list_->runs()[i]);
      const Range char_range = run.range.Intersect(word_range);
      DCHECK(!char_range.is_empty());
      const SkScalar char_width = run.GetGlyphWidthForCharRange(char_range);
      width += char_width;

      internal::LineSegment segment;
      segment.run = i;
      segment.char_range = char_range;
      segment.x_range = RangeF(SkScalarToFloat(text_x_ + width - char_width),
                               SkScalarToFloat(text_x_ + width));
      segments->push_back(segment);
    }
    return width;
  }

  // RTL runs are broken in logical order but displayed in visual order. To find
  // the text-space coordinate (where it would fall in a single-line text)
  // |x_range| of RTL segments, segment widths are applied in reverse order.
  // e.g. {[5, 10], [10, 40]} will become {[35, 40], [5, 35]}.
  void UpdateRTLSegmentRanges() {
    if (rtl_segments_.empty())
      return;
    float x = SegmentFromHandle(rtl_segments_[0])->x_range.start();
    for (size_t i = rtl_segments_.size(); i > 0; --i) {
      internal::LineSegment* segment = SegmentFromHandle(rtl_segments_[i - 1]);
      const float segment_width = segment->width();
      segment->x_range = RangeF(x, x + segment_width);
      x += segment_width;
    }
    rtl_segments_.clear();
  }

  const SkScalar max_width_;
  const int min_baseline_;
  const float min_height_;
  const float glyph_height_for_test_;
  const WordWrapBehavior word_wrap_behavior_;
  const std::u16string_view text_;
  const raw_ref<const internal::TextRunList> run_list_;

  // Stores the resulting lines.
  std::vector<internal::Line> lines_;

  float max_descent_;
  float max_ascent_;

  // Text space x coordinates of the next segment to be added.
  SkScalar text_x_;
  // Stores available width in the current line.
  SkScalar available_width_;

  // Size of the multiline text, not including the currently processed line.
  SizeF total_size_;

  // The current RTL run segments, to be applied by |UpdateRTLSegmentRanges()|.
  std::vector<SegmentHandle> rtl_segments_;
};

// Applies a forced text rendering direction if specified by a command-line
// switch.
void ApplyForcedDirection(UBiDiLevel* level) {
  static bool has_switch = base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kForceTextDirection);
  if (!has_switch)
    return;

  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(switches::kForceTextDirection)) {
    std::string force_flag =
        command_line->GetSwitchValueASCII(switches::kForceTextDirection);

    if (force_flag == switches::kForceDirectionRTL)
      *level = UBIDI_RTL;
    if (force_flag == switches::kForceDirectionLTR)
      *level = UBIDI_LTR;
  }
}

internal::TextRunHarfBuzz::FontParams CreateFontParams(
    const Font& primary_font,
    UBiDiLevel bidi_level,
    UScriptCode script,
    const internal::StyleIterator& style) {
  internal::TextRunHarfBuzz::FontParams font_params(primary_font);
  font_params.italic = style.style(TEXT_STYLE_ITALIC);
  font_params.baseline_type = style.baseline();
  font_params.font_size = style.font_size_override();
  font_params.strike = style.style(TEXT_STYLE_STRIKE);
  font_params.underline = style.style(TEXT_STYLE_UNDERLINE);
  font_params.heavy_underline = style.style(TEXT_STYLE_HEAVY_UNDERLINE);
  font_params.weight = style.weight();
  font_params.fill_style = style.fill_style();
  font_params.stroke_width = style.stroke_width();
  font_params.level = bidi_level;
  font_params.script = script;
  // Odd BiDi embedding levels correspond to RTL runs.
  font_params.is_rtl = (font_params.level % 2) == 1;
  return font_params;
}

// On Linux and ChromeOS, GetFallbackFont() already queries FcFontSort() with
// character coverage, whereas GetFallbackFonts() instantiates and shapes every
// installed font family on the system when glyphs are missing. On Windows,
// GetFallbackFont() uses DirectWrite system fallback, so the legacy FontLink
// registry fallback in GetFallbackFonts() is no longer needed.
BASE_FEATURE(kRemoveFontLinkFallbacks,
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

bool IsRemoveFontLinkFallbacks() {
  return base::FeatureList::IsEnabled(kRemoveFontLinkFallbacks);
}

// Creates an `SkTypeface` from a font, `italic`, and a desired `weight`.
// May return null.
sk_sp<SkTypeface> CreateSkiaTypeface(const Font& font,
                                     bool italic,
                                     Font::Weight weight) {
#if BUILDFLAG(IS_APPLE)
  const Font::FontStyle style = italic ? Font::ITALIC : Font::NORMAL;
  Font font_with_style = font.Derive(0, style, weight);
  if (!font_with_style.GetCTFont()) {
    return nullptr;
  }

  return SkMakeTypefaceFromCTFont(font_with_style.GetCTFont());
#else
  SkFontStyle skia_style(
      static_cast<int>(weight), SkFontStyle::kNormal_Width,
      italic ? SkFontStyle::kItalic_Slant : SkFontStyle::kUpright_Slant);
  return skia::MakeTypefaceFromName(font.GetFontName().c_str(), skia_style);
#endif
}

}  // namespace

namespace internal {

TextRunFontParams::TextRunFontParams(const Font& template_font)
    : font(template_font) {}
TextRunFontParams::~TextRunFontParams() = default;
TextRunFontParams::TextRunFontParams(const TextRunFontParams& other) = default;
TextRunFontParams& TextRunFontParams::operator=(
    const TextRunFontParams& other) = default;

bool TextRunFontParams::operator==(const TextRunFontParams& other) const {
  // Empirically, |script| and |weight| are the highest entropy members.
  return script == other.script && weight == other.weight &&
         skia_face == other.skia_face && render_params == other.render_params &&
         font_size == other.font_size &&
         baseline_offset == other.baseline_offset &&
         baseline_type == other.baseline_type && italic == other.italic &&
         strike == other.strike && underline == other.underline &&
         heavy_underline == other.heavy_underline && is_rtl == other.is_rtl &&
         level == other.level && fill_style == other.fill_style &&
         stroke_width == other.stroke_width;
}

void TextRunFontParams::ComputeRenderParamsFontSizeAndBaselineOffset() {
  render_params = font.GetFontRenderParams();
  if (font_size == 0)
    font_size = font.GetFontSize();
  baseline_offset = 0;
  if (baseline_type != BaselineStyle::kNormalBaseline) {
    // Calculate a slightly smaller font. The ratio here is somewhat arbitrary.
    // Proportions from 5/9 to 5/7 all look pretty good.
    const float ratio = 5.0f / 9.0f;
    font_size = base::ClampRound(font.GetFontSize() * ratio);
    switch (baseline_type) {
      case BaselineStyle::kSuperscript:
        baseline_offset = font.GetCapHeight() - font.GetHeight();
        break;
      case BaselineStyle::kSuperior:
        baseline_offset =
            base::ClampRound(font.GetCapHeight() * ratio) - font.GetCapHeight();
        break;
      case BaselineStyle::kSubscript:
        baseline_offset = font.GetHeight() - font.GetBaseline();
        break;
      case BaselineStyle::kInferior:  // Fall through.
      default:
        break;
    }
  }
}

size_t TextRunFontParams::Hash::operator()(const TextRunFontParams& key) const {
  // In practice, |font|, |skia_face|, |render_params|, and |baseline_offset|
  // have not yet been set when this is called.
  return static_cast<size_t>(key.italic) << 0 ^
         static_cast<size_t>(key.strike) << 1 ^
         static_cast<size_t>(key.underline) << 2 ^
         static_cast<size_t>(key.heavy_underline) << 3 ^
         static_cast<size_t>(key.is_rtl) << 4 ^
         static_cast<size_t>(key.weight) << 8 ^
         static_cast<size_t>(key.font_size) << 12 ^
         static_cast<size_t>(key.baseline_type) << 16 ^
         static_cast<size_t>(key.level) << 20 ^
         static_cast<size_t>(key.script) << 24 ^
         static_cast<size_t>(key.fill_style) << 28;
}

bool TextRunFontParams::SetRenderParamsRematchFont(
    const Font& new_font,
    const FontRenderParams& new_render_params) {
  // This takes the font family name from new_font, and calls
  // skia::MakeTypefaceFromName() with that family name and the style
  // information internal to this text run. So it triggers a new font match and
  // looks for adjacent fonts in the family. This works for styling, e.g.
  // styling a run in bold, italic or underline, but breaks font fallback in
  // certain scenarios, as the fallback font may be of a different weight and
  // style than the run's own, so this can lead to a failure of instantiating
  // the correct fallback font.
  sk_sp<SkTypeface> new_skia_face(CreateSkiaTypeface(new_font, italic, weight));
  if (!new_skia_face)
    return false;

  skia_face = new_skia_face;
  font = new_font;
  render_params = new_render_params;
  return true;
}

bool TextRunFontParams::SetRenderParamsOverrideSkiaFaceFromFont(
    const Font& fallback_font,
    const FontRenderParams& new_render_params) {
  PlatformFont* platform_font = fallback_font.platform_font();
  sk_sp<SkTypeface> new_skia_face = platform_font->GetNativeSkTypeface();

  // If pass-through of the Skia native handle fails for PlatformFonts other
  // than PlatformFontSkia, perform rematching.
  if (!new_skia_face)
    return SetRenderParamsRematchFont(fallback_font, new_render_params);

  skia_face = new_skia_face;
  font = fallback_font;
  render_params = new_render_params;
  return true;
}

TextRunHarfBuzz::ShapeOutput::ShapeOutput() = default;
TextRunHarfBuzz::ShapeOutput::~ShapeOutput() = default;
TextRunHarfBuzz::ShapeOutput::ShapeOutput(
    const TextRunHarfBuzz::ShapeOutput& other) = default;
TextRunHarfBuzz::ShapeOutput& TextRunHarfBuzz::ShapeOutput::operator=(
    const TextRunHarfBuzz::ShapeOutput& other) = default;
TextRunHarfBuzz::ShapeOutput::ShapeOutput(
    TextRunHarfBuzz::ShapeOutput&& other) = default;
TextRunHarfBuzz::ShapeOutput& TextRunHarfBuzz::ShapeOutput::operator=(
    TextRunHarfBuzz::ShapeOutput&& other) = default;

TextRunHarfBuzz::TextRunHarfBuzz(const Font& template_font)
    : font_params(template_font) {}

TextRunHarfBuzz::~TextRunHarfBuzz() {}

Range TextRunHarfBuzz::CharRangeToGlyphRange(const Range& char_range) const {
  DCHECK(range.Contains(char_range));
  DCHECK(!char_range.is_reversed());
  DCHECK(!char_range.is_empty());

  Range start_glyphs;
  Range end_glyphs;
  Range temp_range;
  GetClusterAt(char_range.start(), &temp_range, &start_glyphs);
  GetClusterAt(char_range.end() - 1, &temp_range, &end_glyphs);

  return font_params.is_rtl ? Range(end_glyphs.start(), start_glyphs.end())
                            : Range(start_glyphs.start(), end_glyphs.end());
}

size_t TextRunHarfBuzz::CountMissingGlyphs() const {
  return shape.missing_glyph_count;
}

void TextRunHarfBuzz::GetClusterAt(size_t pos,
                                   Range* chars,
                                   Range* glyphs) const {
  DCHECK(chars);
  DCHECK(glyphs);

  bool success = true;
  if (shape.glyph_count == 0 || !range.Contains(Range(pos, pos + 1))) {
    *chars = range;
    *glyphs = Range();
    success = false;
  }

  if (font_params.is_rtl) {
    success &=
        GetClusterAtImpl(pos, range, shape.glyph_to_char.rbegin(),
                         shape.glyph_to_char.rend(), true, chars, glyphs);
  } else {
    success &=
        GetClusterAtImpl(pos, range, shape.glyph_to_char.begin(),
                         shape.glyph_to_char.end(), false, chars, glyphs);
  }

  if (!success) {
    std::string glyph_to_char_string;
    for (size_t i = 0; i < shape.glyph_count && i < shape.glyph_to_char.size();
         ++i) {
      glyph_to_char_string += base::NumberToString(i) + "->" +
                              base::NumberToString(shape.glyph_to_char[i]) +
                              ", ";
    }
    LOG(ERROR) << " TextRunHarfBuzz error, please report at crbug.com/724880:"
               << " range: " << range.ToString()
               << ", rtl: " << font_params.is_rtl << ","
               << " level: '" << font_params.level
               << "', script: " << font_params.script << ","
               << " font: '" << font_params.font.GetActualFontName() << "',"
               << " glyph_count: " << shape.glyph_count << ", pos: " << pos
               << ","
               << " glyph_to_char: " << glyph_to_char_string;
  }
}

RangeF TextRunHarfBuzz::GetGraphemeBounds(RenderText* render_text,
                                          size_t text_index) const {
  DCHECK_LT(text_index, range.end());
  if (shape.glyph_count == 0)
    return RangeF(preceding_run_widths, preceding_run_widths + shape.width);

  Range chars;
  Range glyphs;
  GetClusterAt(text_index, &chars, &glyphs);
  // Obscured glyphs are centered in their allotted space by adjusting their
  // positions during shaping. Include the space preceding the glyph when
  // calculating grapheme bounds.
  const float half_obscured_spacing =
      render_text->obscured() ? render_text->obscured_glyph_spacing() / 2.0f
                              : 0.0f;
  const float cluster_begin_x =
      shape.positions[glyphs.start()].x() - half_obscured_spacing;
  const float cluster_end_x =
      glyphs.end() < shape.glyph_count
          ? shape.positions[glyphs.end()].x() - half_obscured_spacing
          : SkFloatToScalar(shape.width);
  DCHECK_LE(cluster_begin_x, cluster_end_x);

  // A cluster consists of a number of code points and corresponds to a number
  // of glyphs that should be drawn together. A cluster can contain multiple
  // graphemes. In order to place the cursor at a grapheme boundary inside the
  // cluster, we simply divide the cluster width by the number of graphemes.
  ptrdiff_t code_point_count = UTF16IndexToOffset(render_text->GetDisplayText(),
                                                  chars.start(), chars.end());
  if (code_point_count > 1) {
    int before = 0;
    int total = 0;
    for (size_t i = chars.start(); i < chars.end(); ++i) {
      if (render_text->IsGraphemeBoundary(i)) {
        if (i < text_index)
          ++before;
        ++total;
      }
    }
    // With ICU 65.1, DCHECK_GT() below fails.
    // See https://crbug.com/1017047 for more details.
    //
    // DCHECK_GT(total, 0);

    // It's possible for |text_index| to point to a diacritical mark, at the end
    // of |chars|. In this case all the grapheme boundaries come before it. Just
    // provide the bounds of the last grapheme.
    if (before == total)
      --before;

    if (total > 1) {
      if (font_params.is_rtl)
        before = total - before - 1;
      DCHECK_GE(before, 0);
      DCHECK_LT(before, total);
      const float cluster_start = preceding_run_widths + cluster_begin_x;
      const float average_width = (cluster_end_x - cluster_begin_x) / total;
      return RangeF(cluster_start + average_width * before,
                    cluster_start + average_width * (before + 1));
    }
  }

  return RangeF(preceding_run_widths + cluster_begin_x,
                preceding_run_widths + cluster_end_x);
}

RangeF TextRunHarfBuzz::GetGraphemeSpanForCharRange(
    RenderText* render_text,
    const Range& char_range) const {
  if (char_range.is_empty())
    return RangeF();

  DCHECK(!char_range.is_reversed());
  DCHECK(range.Contains(char_range));
  size_t left_index = char_range.start();
  size_t right_index =
      UTF16OffsetToIndex(render_text->GetDisplayText(), char_range.end(), -1);
  DCHECK_LE(left_index, right_index);
  if (font_params.is_rtl)
    std::swap(left_index, right_index);

  const RangeF left_span = GetGraphemeBounds(render_text, left_index);
  return left_index == right_index
             ? left_span
             : RangeF(left_span.start(),
                      GetGraphemeBounds(render_text, right_index).end());
}

SkScalar TextRunHarfBuzz::GetGlyphWidthForCharRange(
    const Range& char_range) const {
  if (char_range.is_empty())
    return 0;

  DCHECK(range.Contains(char_range));
  Range glyph_range = CharRangeToGlyphRange(char_range);

  // The |glyph_range| might be empty or invalid on Windows if a multi-character
  // grapheme is divided into different runs (e.g., there are two font sizes or
  // colors for a single glyph). In this case it might cause the browser crash,
  // see crbug.com/526234.
  if (glyph_range.start() >= glyph_range.end()) {
    DUMP_WILL_BE_NOTREACHED()
        << "The glyph range is empty or invalid! Its char range: ["
        << char_range.start() << ", " << char_range.end()
        << "], and its glyph range: [" << glyph_range.start() << ", "
        << glyph_range.end() << "].";
    return 0;
  }

  return ((glyph_range.end() == shape.glyph_count)
              ? SkFloatToScalar(shape.width)
              : shape.positions[glyph_range.end()].x()) -
         shape.positions[glyph_range.start()].x();
}

void TextRunHarfBuzz::UpdateFontParamsAndShape(
    const FontParams& new_font_params,
    const ShapeOutput& new_shape) {
  if (new_shape.missing_glyph_count < shape.missing_glyph_count) {
    font_params = new_font_params;
    shape = new_shape;
    // Note that |new_shape.glyph_to_char| is indexed from the beginning of
    // |range|, while |shape.glyph_to_char| is indexed from the beginning of
    // its embedding text.
    for (auto& glyph_to_char : shape.glyph_to_char) {
      glyph_to_char += range.start();
    }
  }
}

TextRunList::TextRunList() = default;

TextRunList::~TextRunList() = default;

void TextRunList::Add(std::unique_ptr<TextRunHarfBuzz> run) {
  runs_.push_back(std::move(run));
}

void TextRunList::Reset() {
  runs_.clear();
  width_ = 0.0f;
}

void TextRunList::InitIndexMap() {
  if (runs_.size() == 1) {
    visual_to_logical_ = logical_to_visual_ = std::vector<int32_t>(1, 0);
    return;
  }
  const size_t num_runs = runs_.size();
  std::vector<UBiDiLevel> levels(num_runs);
  for (size_t i = 0; i < num_runs; ++i)
    levels[i] = runs_[i]->font_params.level;
  visual_to_logical_.resize(num_runs);
  ubidi_reorderVisual(&levels[0], num_runs, &visual_to_logical_[0]);
  logical_to_visual_.resize(num_runs);
  ubidi_reorderLogical(&levels[0], num_runs, &logical_to_visual_[0]);
}

void TextRunList::ComputePrecedingRunWidths() {
  // Precalculate run width information.
  width_ = 0.0f;
  for (size_t i = 0; i < runs_.size(); ++i) {
    const auto& run = runs_[visual_to_logical_[i]];
    run->preceding_run_widths = width_;
    width_ += run->shape.width;
  }
}

size_t TextRunList::GetRunIndexAt(size_t position) const {
  for (size_t i = 0; i < runs_.size(); ++i) {
    if (runs_[i]->range.start() <= position && runs_[i]->range.end() > position)
      return i;
  }
  return runs_.size();
}

size_t TextRunList::MissingGlyphCount() const {
  size_t count = 0;
  for (const auto& run : runs_) {
    count += run->shape.missing_glyph_count;
  }
  return count;
}

namespace {

// ShapeRunWithFont cache. Views makes repeated calls to ShapeRunWithFont
// with the same arguments in several places, and typesetting is very expensive.
// To compensate for this, encapsulate all of the input arguments to
// ShapeRunWithFont in ShapeRunWithFontInput, all of the output arguments in
// TextRunHarfBuzz::ShapeOutput, and add ShapeRunCache to map between the two.
// This is analogous to the blink::ShapeCache.
// https://crbug.com/826265

// Input for the stateless implementation of ShapeRunWithFont.
struct ShapeRunWithFontInput {
  ShapeRunWithFontInput(std::u16string_view full_text,
                        const TextRunHarfBuzz::FontParams& font_params,
                        Range full_range,
                        bool obscured,
                        float glyph_width_for_test,
                        int obscured_glyph_spacing,
                        bool subpixel_rendering_suppressed)
      : skia_face(font_params.skia_face),
        render_params(font_params.render_params),
        script(font_params.script),
        font_size(font_params.font_size),
        obscured_glyph_spacing(obscured_glyph_spacing),
        glyph_width_for_test(glyph_width_for_test),
        is_rtl(font_params.is_rtl),
        obscured(obscured),
        subpixel_rendering_suppressed(subpixel_rendering_suppressed) {
    // hb_buffer_add_utf16 will read the previous and next 5 unicode characters
    // (which can have a maximum length of 2 uint16_t) as "context" that is used
    // only for Arabic (which is RTL). Read the previous and next 10 uint16_ts
    // to ensure that we capture all of this context if we're using RTL.
    size_t kContextSize = is_rtl ? 10 : 0;
    size_t context_start = full_range.start() < kContextSize
                               ? 0
                               : full_range.start() - kContextSize;
    size_t context_end =
        std::min(full_text.length(), full_range.end() + kContextSize);
    range = Range(full_range.start() - context_start,
                  full_range.end() - context_start);
    text = std::u16string(
        full_text.substr(context_start, context_end - context_start));

    // Pre-compute the hash to avoid having to re-hash at every comparison.
    // Attempt to minimize collisions by including the typeface, script, font
    // size, text and the text range.
    hash = base::HashInts(hash, skia_face->uniqueID());
    hash = base::HashInts(hash, script);
    hash = base::HashInts(hash, font_size);
    hash = base::HashInts(hash, base::FastHash(base::as_byte_span(text)));
    hash = base::HashInts(hash, range.start());
    hash = base::HashInts(hash, range.length());
  }

  bool operator==(const ShapeRunWithFontInput& other) const {
    return text == other.text && skia_face == other.skia_face &&
           render_params == other.render_params &&
           font_size == other.font_size && range == other.range &&
           script == other.script && is_rtl == other.is_rtl &&
           obscured == other.obscured &&
           glyph_width_for_test == other.glyph_width_for_test &&
           obscured_glyph_spacing == other.obscured_glyph_spacing &&
           subpixel_rendering_suppressed == other.subpixel_rendering_suppressed;
  }

  struct Hash {
    size_t operator()(const ShapeRunWithFontInput& key) const {
      return key.hash;
    }
  };

  sk_sp<SkTypeface> skia_face;
  FontRenderParams render_params;
  UScriptCode script;
  int font_size;
  int obscured_glyph_spacing;
  float glyph_width_for_test;
  bool is_rtl;
  bool obscured;
  bool subpixel_rendering_suppressed;

  // The parts of the input text that may be read by hb_buffer_add_utf16.
  std::u16string text;
  // The conversion of the input range to a range within |text|.
  Range range;
  // The hash is cached to avoid repeated calls.
  size_t hash = 0;
};

// An LRU cache of the results from calling ShapeRunWithFont. The maximum cache
// size used in blink::ShapeCache is 10k. A Finch experiment showed that
// reducing the cache size to 1k has no performance impact.
constexpr int kShapeRunCacheSize = 1000;
using ShapeRunCacheBase = base::HashingLRUCache<ShapeRunWithFontInput,
                                                TextRunHarfBuzz::ShapeOutput,
                                                ShapeRunWithFontInput::Hash>;
class ShapeRunCache : public ShapeRunCacheBase {
 public:
  ShapeRunCache() : ShapeRunCacheBase(kShapeRunCacheSize) {}
};

void ShapeRunWithFont(const ShapeRunWithFontInput& in,
                      TextRunHarfBuzz::ShapeOutput* out) {
  TRACE_EVENT0("ui", "RenderTextHarfBuzz::ShapeRunWithFontInternal");

  hb_font_t* harfbuzz_font =
      CreateHarfBuzzFont(in.skia_face, SkIntToScalar(in.font_size),
                         in.render_params, in.subpixel_rendering_suppressed);

  // Create a HarfBuzz buffer and add the string to be shaped. The HarfBuzz
  // buffer holds our text, run information to be used by the shaping engine,
  // and the resulting glyph data.
  hb_buffer_t* buffer = hb_buffer_create();
  // Note that the value of the |item_offset| argument (here specified as
  // |in.range.start()|) does affect the result, so we will have to adjust
  // the computed offsets.
  hb_buffer_add_utf16(
      buffer, reinterpret_cast<const uint16_t*>(in.text.c_str()),
      static_cast<int>(in.text.length()), in.range.start(), in.range.length());
  hb_buffer_set_script(buffer, ICUScriptToHBScript(in.script));
  hb_buffer_set_direction(buffer,
                          in.is_rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  // TODO(ckocagil): Should we determine the actual language?
  hb_buffer_set_language(buffer, hb_language_get_default());

  // Shape the text.
  hb_shape(harfbuzz_font, buffer, NULL, 0);

  // Populate the run fields with the resulting glyph data in the buffer.
  base::span<hb_glyph_info_t> infos = [](hb_buffer_t* buffer) {
    unsigned int count;
    hb_glyph_info_t* data = hb_buffer_get_glyph_infos(buffer, &count);
    // SAFETY: harfbuzz guarantees that hb_buffer_get_glyph_infos() writes the
    // count for the returned data array into count.
    return UNSAFE_BUFFERS(base::span(data, count));
  }(buffer);

  out->glyph_count = infos.size();

  base::span<hb_glyph_position_t> positions = [](hb_buffer_t* buffer) {
    unsigned int count;
    hb_glyph_position_t* data = hb_buffer_get_glyph_positions(buffer, &count);
    // SAFETY: harfbuzz guarantees that hb_buffer_get_glyph_positions() writes
    // the count for the returned data array into count.
    return UNSAFE_BUFFERS(base::span(data, count));
  }(buffer);

  out->glyphs.resize(out->glyph_count);
  out->glyph_to_char.resize(out->glyph_count);
  out->positions.resize(out->glyph_count);
  out->width = 0.0f;

  // Font on MAC like ".SF NS Text" may have a negative x_offset. Positive
  // x_offset are also found on Windows (e.g. "Segoe UI"). It requires tests
  // relying on the behavior of |glyph_width_for_test_| to also be given a zero
  // x_offset, otherwise expectations get thrown off
  // (see: http://crbug.com/1056220).
  const bool force_zero_offset = in.glyph_width_for_test > 0;
  constexpr uint16_t kMissingGlyphId = 0;

  out->missing_glyph_count = 0;
  for (size_t i = 0; i < out->glyph_count; ++i) {
    DCHECK_LE(infos[i].codepoint, std::numeric_limits<uint16_t>::max());
    uint16_t glyph = static_cast<uint16_t>(infos[i].codepoint);
    out->glyphs[i] = glyph;
    if (glyph == kMissingGlyphId)
      out->missing_glyph_count += 1;
    DCHECK_GE(infos[i].cluster, in.range.start());
    out->glyph_to_char[i] = infos[i].cluster - in.range.start();

    SkScalar x_offset = HarfBuzzUnitsToSkiaScalar(positions[i].x_offset);

    if (in.obscured)
      // Place obscured glyphs in the middle of the allotted spacing.
      x_offset += in.obscured_glyph_spacing / 2.0f;
    if (force_zero_offset)
      x_offset = 0;
    const SkScalar y_offset = HarfBuzzUnitsToSkiaScalar(positions[i].y_offset);
    out->positions[i].set(out->width + x_offset, -y_offset);

    if (in.glyph_width_for_test == 0)
      out->width += HarfBuzzUnitsToFloat(positions[i].x_advance);
    else if (positions[i].x_advance) {  // Leave zero-width glyphs alone.
      out->width += in.glyph_width_for_test;
    }

    if (in.obscured)
      out->width += in.obscured_glyph_spacing;

    // When subpixel positioning is not enabled, glyph width is rounded to avoid
    // fractional width. Disable this conversion when a glyph width is provided
    // for testing. Using an integral glyph width has the same behavior as
    // disabling the subpixel positioning.
    const bool force_subpixel_for_test = in.glyph_width_for_test != 0;

    // Round run widths if subpixel positioning is off to match native behavior.
    if (!in.render_params.subpixel_positioning && !force_subpixel_for_test)
      out->width = std::round(out->width);
  }

  hb_buffer_destroy(buffer);
  hb_font_destroy(harfbuzz_font);
}

base::i18n::LanguageTag GetApplicationLocale() {
#if BUILDFLAG(IS_ANDROID)
  // TODO(etienneb): Android locale should work the same way than base locale.
  return base::i18n::GetAndroidDefaultLocale();
#else
  return base::i18n::GetDefaultIcuLocale();
#endif
}

}  // namespace

// Maps `TextRunFontParams` to the runs that share them. Keep this a
// `std::unordered_map`: `RenderText::ItemizeAndShapeTextImpl()` shapes the
// groups in iteration order and only the last group's result is reported to
// the `RenderTextHarfBuzz.ShapeRunsFallback` histogram, so the order must be
// deterministic. `absl::flat_hash_map` randomizes its iteration order.
struct CommonizedRunsMap {
  std::unordered_map<TextRunFontParams,
                     std::vector<TextRunHarfBuzz*>,
                     TextRunFontParams::Hash>
      runs;
};

}  // namespace internal

RenderText::RenderText() {
  // Bitmap/COLRv1 color emoji fonts on Linux (Noto Color Emoji via Skia's
  // fontations backend) and Windows (Segoe UI Emoji via DirectWrite) assert
  // that a PNG decoder is registered with Skia while building scaler
  // contexts. Production browsers register a PNG decoder early during
  // startup (e.g. via ui/base/resource), but stripped-down hosts such as
  // unit-test binaries do not. Register here so that any color emoji
  // shaping done by this RenderText (including the emoji pre-pass and the
  // fallback path for default-emoji codepoints like U+1F600) cannot fatal
  // in those hosts. `SkCodecs::Register` replaces any decoder with the
  // same id, so this is a no-op in normal browser processes. The magic
  // static ensures the registration runs at most once per process.
  [[maybe_unused]] static const bool png_decoder_registered = [] {
    skia::EnsurePNGDecoderRegistered();
    return true;
  }();
  set_truncate_length(kMaxTextLength);
}

RenderText::~RenderText() = default;

std::u16string_view RenderText::GetDisplayText() {
  // TODO(krb): Consider other elision modes for multiline.
  if ((multiline() && (max_lines() == 0 || elide_behavior() != ELIDE_TAIL)) ||
      elide_behavior() == NO_ELIDE || elide_behavior() == FADE_TAIL) {
    // Call `UpdateDisplayText()` to clear `display_text_` and `text_elided_`.
    UpdateDisplayText(0);
    update_display_text_ = false;
    display_run_list_.reset();
    return GetLayoutText();
  }

  EnsureLayoutRunList();
  DCHECK(!update_display_text_);
  return text_elided_ ? std::u16string_view(display_text_) : GetLayoutText();
}

SizeF RenderText::GetStringSizeF() {
  EnsureLayout();
  return total_size_;
}

SizeF RenderText::GetLineSizeF(const SelectionModel& caret) {
  const internal::ShapedText* shaped_text = GetShapedText();
  const auto& caret_run = GetRunContainingCaret(caret);
  for (const auto& line : shaped_text->lines()) {
    for (const internal::LineSegment& segment : line.segments) {
      if (segment.run == caret_run)
        return line.size;
    }
  }

  return shaped_text->lines().back().size;
}

std::vector<Rect> RenderText::GetSubstringBounds(const Range& range) {
  EnsureLayout();
  DCHECK(!update_display_run_list_);
  DCHECK(range.IsBoundedBy(Range(0, text().length())));
  const Range grapheme_range = ExpandRangeToGraphemeBoundary(range);
  const Range display_range(TextIndexToDisplayIndex(grapheme_range.start()),
                            TextIndexToDisplayIndex(grapheme_range.end()));
  DCHECK(IsValidDisplayRange(display_range));

  std::vector<Rect> rects;
  if (display_range.is_empty())
    return rects;

  internal::TextRunList* run_list = GetRunList();
  const internal::ShapedText* shaped_text = GetShapedText();
  const std::u16string_view display_text = GetDisplayText();
  for (size_t line_index = 0; line_index < shaped_text->lines().size();
       ++line_index) {
    const internal::Line& line = shaped_text->lines()[line_index];
    // Only the last line can be empty.
    DCHECK(!line.segments.empty() ||
           (line_index == shaped_text->lines().size() - 1));
    if (line.segments.empty()) {
      continue;
    }

    // The line start x is the x coordinate of the first grapheme in the line.
    // This is the same as the x coordinate of the first segment in the line.
    float line_start_x =
        run_list->runs()[line.segments[0].run]
            ->GetGraphemeSpanForCharRange(this, line.segments[0].char_range)
            .start();
    // If the first segment in the line is a newline segment, then the line
    // start x is the x coordinate of the first non-newline segment in the
    // line.
    if (line.segments.size() > 1 &&
        internal::IsNewlineSegment(display_text, line.segments[0])) {
      line_start_x += line.segments[0].width();
    }

    std::vector<Rect> current_line_rects;
    for (const internal::LineSegment& segment : line.segments) {
      const Range intersection = segment.char_range.Intersect(display_range);
      DCHECK(!intersection.is_reversed());
      if (!intersection.is_empty()) {
        const internal::TextRunHarfBuzz& run = *run_list->runs()[segment.run];
        RangeF selected_span =
            run.GetGraphemeSpanForCharRange(this, intersection);
        DCHECK(!selected_span.is_reversed());
        int start_x = base::ClampFloor(selected_span.start() - line_start_x);
        int end_x = base::ClampCeil(selected_span.end() - line_start_x);
        Rect rect(start_x, 0, end_x - start_x,
                  base::ClampCeil(line.size.height()));
        current_line_rects.push_back(rect + GetLineOffset(line_index));
      }
    }
    MergeIntersectingRects(current_line_rects);
    rects.insert(rects.end(), current_line_rects.begin(),
                 current_line_rects.end());
  }
  return rects;
}

RangeF RenderText::GetCursorSpan(const Range& text_range) {
  DCHECK(!text_range.is_reversed());
  EnsureLayout();
  const size_t index = text_range.start();
  size_t run_index =
      GetRunContainingCaret(SelectionModel(index, CURSOR_FORWARD));
  internal::TextRunList* run_list = GetRunList();

  // Return zero if the text is empty.
  if (run_list->size() == 0 || text().empty())
    return RangeF(0);

  // Use the last run if the index is invalid or beyond the layout text size.
  Range valid_range(text_range.start(), text_range.end());
  if (run_index >= run_list->size()) {
    valid_range = Range(text().length() - 1, text().length());
    run_index = run_list->size() - 1;
  }

  internal::TextRunHarfBuzz* run = run_list->runs()[run_index].get();

  size_t next_grapheme_start = valid_range.end();
  if (!IsValidCursorIndex(next_grapheme_start)) {
    next_grapheme_start =
        IndexOfAdjacentGrapheme(next_grapheme_start, CURSOR_FORWARD);
  }

  Range display_range(TextIndexToDisplayIndex(valid_range.start()),
                      TextIndexToDisplayIndex(next_grapheme_start));
  DCHECK(IsValidDisplayRange(display_range));

  // Although highly likely, there's no guarantee that a single text run is used
  // for the entire cursor span. For example, Unicode Variation Selectors are
  // incorrectly placed in the next run; see crbug.com/775404. (For these, the
  // variation selector has zero width, so it's safe to ignore the second run).
  // TODO(tapted): Change this to a DCHECK when crbug.com/775404 is fixed.
  display_range = display_range.Intersect(run->range);

  RangeF bounds = run->GetGraphemeSpanForCharRange(this, display_range);
  return run->font_params.is_rtl ? RangeF(bounds.end(), bounds.start())
                                 : bounds;
}

size_t RenderText::GetLineContainingCaret(const SelectionModel& caret) {
  EnsureLayout();

  if (caret.caret_pos() == 0)
    return 0;

  if (!multiline()) {
    DCHECK_EQ(1u, GetShapedText()->lines().size());
    return 0;
  }

  size_t layout_position = TextIndexToDisplayIndex(caret.caret_pos());
  LogicalCursorDirection affinity = caret.caret_affinity();
  const internal::ShapedText* shaped_text = GetShapedText();
  const std::u16string_view display_text = GetDisplayText();
  for (size_t line_index = 0; line_index < shaped_text->lines().size();
       ++line_index) {
    const internal::Line& line = shaped_text->lines()[line_index];
    for (const internal::LineSegment& segment : line.segments) {
      if (RangeContainsCaret(segment.char_range, layout_position, affinity))
        return LineIndexForNewline(line_index, display_text, segment, caret);
    }
  }

  return shaped_text->lines().size() - 1;
}

SelectionModel RenderText::AdjacentCharSelectionModel(
    const SelectionModel& selection,
    VisualCursorDirection direction) {
  DCHECK(!update_display_run_list_);

  internal::TextRunList* run_list = GetRunList();
  internal::TextRunHarfBuzz* run;

  size_t run_index = GetRunContainingCaret(selection);
  if (run_index >= run_list->size()) {
    // The cursor is not in any run: we're at the visual and logical edge.
    SelectionModel edge = EdgeSelectionModel(direction);
    if (edge.caret_pos() == selection.caret_pos())
      return edge;
    int visual_index = (direction == CURSOR_RIGHT) ? 0 : run_list->size() - 1;
    run = run_list->runs()[run_list->visual_to_logical(visual_index)].get();
  } else {
    // If the cursor is moving within the current run, just move it by one
    // grapheme in the appropriate direction.
    run = run_list->runs()[run_index].get();
    size_t caret = selection.caret_pos();
    bool forward_motion = run->font_params.is_rtl == (direction == CURSOR_LEFT);
    if (forward_motion) {
      if (caret < DisplayIndexToTextIndex(run->range.end())) {
        caret = IndexOfAdjacentGrapheme(caret, CURSOR_FORWARD);
        return SelectionModel(caret, CURSOR_BACKWARD);
      }
    } else {
      if (caret > DisplayIndexToTextIndex(run->range.start())) {
        caret = IndexOfAdjacentGrapheme(caret, CURSOR_BACKWARD);
        return SelectionModel(caret, CURSOR_FORWARD);
      }
    }
    // The cursor is at the edge of a run; move to the visually adjacent run.
    int visual_index = run_list->logical_to_visual(run_index);
    visual_index += (direction == CURSOR_LEFT) ? -1 : 1;
    if (visual_index < 0 || visual_index >= static_cast<int>(run_list->size()))
      return EdgeSelectionModel(direction);
    run = run_list->runs()[run_list->visual_to_logical(visual_index)].get();
  }
  bool forward_motion = run->font_params.is_rtl == (direction == CURSOR_LEFT);
  return forward_motion ? FirstSelectionModelInsideRun(run) :
                          LastSelectionModelInsideRun(run);
}

SelectionModel RenderText::AdjacentWordSelectionModel(
    const SelectionModel& selection,
    VisualCursorDirection direction) {
  if (obscured())
    return EdgeSelectionModel(direction);

  base::i18n::BreakIterator iter(text(), base::i18n::BreakIterator::BREAK_WORD);
  bool success = iter.Init();
  DCHECK(success);
  if (!success)
    return selection;

  internal::TextRunList* run_list = GetRunList();
  SelectionModel current(selection);
  for (;;) {
    current = AdjacentCharSelectionModel(current, direction);
    size_t run = GetRunContainingCaret(current);
    if (run == run_list->size())
      break;
    size_t cursor = current.caret_pos();
#if BUILDFLAG(IS_WIN)
    // Windows generally advances to the start of a word in either direction.
    // TODO: Break on the end of a word when the neighboring text is
    // punctuation.
    if (iter.IsStartOfWord(cursor))
      break;
#else
    const bool is_forward =
        run_list->runs()[run]->font_params.is_rtl == (direction == CURSOR_LEFT);
    if (is_forward ? iter.IsEndOfWord(cursor) : iter.IsStartOfWord(cursor))
      break;
#endif  // BUILDFLAG(IS_WIN)
  }
  return current;
}

SelectionModel RenderText::AdjacentLineSelectionModel(
    const SelectionModel& selection,
    VisualCursorDirection direction) {
  DCHECK(direction == CURSOR_UP || direction == CURSOR_DOWN);

  size_t line = GetLineContainingCaret(selection);
  if (line == 0 && direction == CURSOR_UP) {
    cached_cursor_x_.reset();
    return SelectionModel(0, CURSOR_BACKWARD);
  }
  if (line == GetShapedText()->lines().size() - 1 && direction == CURSOR_DOWN) {
    cached_cursor_x_.reset();
    return SelectionModel(text().length(), CURSOR_FORWARD);
  }

  direction == CURSOR_UP ? --line : ++line;
  Rect bounds = GetCursorBounds(selection, true);
  Point target = bounds.origin();
  if (cached_cursor_x_) {
    target.set_x(*cached_cursor_x_);
  } else {
    cached_cursor_x_ = target.x();
  }
  if (direction == CURSOR_UP)
    target.Offset(0, -bounds.size().height() / 2);
  else
    target.Offset(0, bounds.size().height() * 3 / 2);
  SelectionModel next = FindCursorPosition(target, Point());
  size_t next_line = GetLineContainingCaret(next);

  // If the |target| position is at the newline character, the caret is drawn to
  // the next line. e.g., when the caret is at the beginning of the line in RTL
  // text. Move the caret to the position of the previous character to move the
  // caret to the previous line.
  if (next_line == line + 1)
    next = SelectionModel(next.caret_pos() - 1, next.caret_affinity());

  return next;
}

void RenderText::OnDisplayTextAttributeChanged() {
  update_display_text_ = true;
  shaped_text_.reset();
}

void RenderText::EnsureLayout() {
  EnsureLayoutRunList();

  if (update_display_run_list_) {
    DCHECK(text_elided_);
    const std::u16string_view display_text = GetDisplayText();
    display_run_list_ = std::make_unique<internal::TextRunList>();

    if (!display_text.empty())
      ItemizeAndShapeText(display_text, display_run_list_.get());
    update_display_run_list_ = false;
    shaped_text_.reset();
  }

  if (!shaped_text_) {
    internal::TextRunList* run_list = GetRunList();
    const int height = std::max(font_list().GetHeight(), min_line_height());
    HarfBuzzLineBreaker line_breaker(
        display_rect().width(),
        DetermineBaselineCenteringText(height, font_list()), height,
        glyph_height_for_test_, word_wrap_behavior(), GetDisplayText(),
        *run_list);

    if (multiline())
      line_breaker.ConstructMultiLines();
    else
      line_breaker.ConstructSingleLine();
    std::vector<internal::Line> lines;
    line_breaker.FinalizeLines(&lines, &total_size_);
    // In multiline, only ELIDE_TAIL is supported. max_lines_ is not used
    // otherwise.
    if (multiline() && max_lines() && elide_behavior() == ELIDE_TAIL) {
      // TODO(crbug.com/40586307): no more than max_lines() should be rendered.
      // Remove the IsHomogeneous() condition for the following DCHECK when the
      // bug is fixed.
      if (IsHomogeneous()) {
        DCHECK_LE(lines.size(), max_lines());
      }
    }

    shaped_text_ = std::make_unique<internal::ShapedText>(std::move(lines));
  }
}

void RenderText::DrawVisualText(internal::SkiaTextRenderer* renderer,
                                const std::vector<Range>& selections) {
  DCHECK(!update_layout_run_list_);
  DCHECK(!update_display_run_list_);
  DCHECK(!update_display_text_);

  const internal::ShapedText* shaped_text = GetShapedText();
  if (shaped_text->lines().empty())
    return;

  ApplyFadeEffects(renderer);
  ApplyTextShadows(renderer);

  // Apply the selected text color to the [un-reversed] selection range.
  BreakList<SkColor> colors = layout_colors_;
  for (auto selection : selections) {
    if (!selection.is_empty()) {
      const Range grapheme_range = ExpandRangeToGraphemeBoundary(selection);
      colors.ApplyValue(
          selection_color(),
          Range(TextIndexToDisplayIndex(grapheme_range.GetMin()),
                TextIndexToDisplayIndex(grapheme_range.GetMax())));
    }
  }

  internal::TextRunList* run_list = GetRunList();
  const std::u16string_view display_text = GetDisplayText();
  for (size_t i = 0; i < shaped_text->lines().size(); ++i) {
    const internal::Line& line = shaped_text->lines()[i];
    const Vector2d origin = GetLineOffset(i) + Vector2d(0, line.baseline);
    SkScalar preceding_segment_widths = 0;
    for (const internal::LineSegment& segment : line.segments) {
      // Don't draw the newline glyph (crbug.com/680430).
      if (internal::IsNewlineSegment(display_text, segment)) {
        continue;
      }

      const internal::TextRunHarfBuzz& run = *run_list->runs()[segment.run];
      renderer->SetFillStyle(run.font_params.fill_style);
      renderer->SetStrokeWidth(run.font_params.stroke_width);
      renderer->SetTypeface(run.font_params.skia_face);
      renderer->SetTextSize(SkIntToScalar(run.font_params.font_size));
      renderer->SetFontRenderParams(run.font_params.render_params,
                                    subpixel_rendering_suppressed());
      const Range glyphs_range = run.CharRangeToGlyphRange(segment.char_range);
      std::vector<SkPoint> positions(glyphs_range.length());
      SkScalar offset_x = preceding_segment_widths -
                          ((glyphs_range.GetMin() != 0)
                               ? run.shape.positions[glyphs_range.GetMin()].x()
                               : 0);
      for (size_t j = 0; j < glyphs_range.length(); ++j) {
        positions[j] = run.shape.positions[(glyphs_range.is_reversed())
                                               ? (glyphs_range.start() - j)
                                               : (glyphs_range.start() + j)];
        positions[j].offset(
            SkIntToScalar(origin.x()) + offset_x,
            SkIntToScalar(origin.y() + run.font_params.baseline_offset));
      }
      for (auto it = colors.GetBreak(segment.char_range.start());
           it != colors.breaks().end() && it->first < segment.char_range.end();
           ++it) {
        const Range intersection =
            colors.GetRange(it).Intersect(segment.char_range);
        const Range colored_glyphs = run.CharRangeToGlyphRange(intersection);
        // The range may be empty if a portion of a multi-character grapheme is
        // selected, yielding two colors for a single glyph. For now, this just
        // paints the glyph with a single style, but it should paint it twice,
        // clipped according to selection bounds. See http://crbug.com/366786
        if (colored_glyphs.is_empty())
          continue;

        const size_t colored_pos =
            colored_glyphs.start() - glyphs_range.start();
        const int pos_size = positions.size();
        base::debug::Alias(&colored_pos);
        base::debug::Alias(&pos_size);

        renderer->SetForegroundColor(it->second);
        base::span<const SkPoint> colored_positions =
            base::span(positions).subspan(colored_pos, colored_glyphs.length());
        base::span<const uint16_t> glyphs =
            base::span(run.shape.glyphs)
                .subspan(colored_glyphs.start(), colored_glyphs.length());

        // A cluster of several graphemes (e.g. the "fi" ligature) may be split
        // between two colors, e.g. when only part of it is selected. Such a
        // cluster gets drawn once per color, so clip each drawing to the
        // bounds of the graphemes in `intersection`.
        Range first_cluster;
        Range last_cluster;
        Range unused_glyphs;
        run.GetClusterAt(intersection.start(), &first_cluster, &unused_glyphs);
        run.GetClusterAt(intersection.end() - 1, &last_cluster, &unused_glyphs);
        bool clip_left = first_cluster.start() < intersection.start();
        bool clip_right = last_cluster.end() > intersection.end();
        if (run.font_params.is_rtl) {
          std::swap(clip_left, clip_right);
        }
        const bool clip = clip_left || clip_right;
        if (clip) {
          const RangeF span =
              run.GetGraphemeSpanForCharRange(this, intersection);
          const SkScalar span_offset =
              SkIntToScalar(origin.x()) + offset_x - run.preceding_run_widths;
          renderer->SaveAndClipHorizontally(
              clip_left ? std::make_optional(span_offset + span.start())
                        : std::nullopt,
              clip_right ? std::make_optional(span_offset + span.end())
                         : std::nullopt);
        }
        renderer->DrawPosText(colored_positions, glyphs);
        int start_x = SkScalarRoundToInt(
            positions[colored_glyphs.start() - glyphs_range.start()].x());
        int end_x = SkScalarRoundToInt(
            (colored_glyphs.end() == glyphs_range.end())
                ? (SkFloatToScalar(segment.width()) + preceding_segment_widths +
                   SkIntToScalar(origin.x()))
                : positions[colored_glyphs.end() - glyphs_range.start()].x());
        if (run.font_params.heavy_underline)
          renderer->DrawUnderline(start_x, origin.y(), end_x - start_x, 2.0);
        else if (run.font_params.underline)
          renderer->DrawUnderline(start_x, origin.y(), end_x - start_x);
        if (run.font_params.strike)
          renderer->DrawStrike(start_x, origin.y(), end_x - start_x,
                               strike_thickness_factor_);
        if (clip) {
          renderer->Restore();
        }
      }
      preceding_segment_widths += SkFloatToScalar(segment.width());
    }
  }
}

size_t RenderText::GetRunContainingCaret(const SelectionModel& caret) {
  DCHECK(!update_display_run_list_);
  size_t layout_position = TextIndexToDisplayIndex(caret.caret_pos());
  LogicalCursorDirection affinity = caret.caret_affinity();
  internal::TextRunList* run_list = GetRunList();
  for (size_t i = 0; i < run_list->size(); ++i) {
    internal::TextRunHarfBuzz* run = run_list->runs()[i].get();
    if (RangeContainsCaret(run->range, layout_position, affinity))
      return i;
  }
  return run_list->size();
}

SelectionModel RenderText::FirstSelectionModelInsideRun(
    const internal::TextRunHarfBuzz* run) {
  size_t position = DisplayIndexToTextIndex(run->range.start());
  position = IndexOfAdjacentGrapheme(position, CURSOR_FORWARD);
  return SelectionModel(position, CURSOR_BACKWARD);
}

SelectionModel RenderText::LastSelectionModelInsideRun(
    const internal::TextRunHarfBuzz* run) {
  size_t position = DisplayIndexToTextIndex(run->range.end());
  position = IndexOfAdjacentGrapheme(position, CURSOR_BACKWARD);
  return SelectionModel(position, CURSOR_FORWARD);
}

bool RenderText::BuildResolvedTypefaceBreakList(
    internal::TextRunList* run_list) {
  bool modified_breaklist = false;
  const Font& primary_font = font_list().GetPrimaryFont();
  std::optional<base::i18n::LanguageTag> locale;
  for (auto& run : run_list->runs()) {
    if (run->CountMissingGlyphs() > 0) {
      for (size_t offset = 0; offset < run->shape.glyphs.size(); ++offset) {
        constexpr uint16_t kMissingGlyphId = 0;
        if (run->shape.glyphs[offset] == kMissingGlyphId) {
          // Retrieve the whole grapheme that contains the missing glyphs.
          size_t layout_text_offset = run->shape.glyph_to_char[offset];
          size_t text_offset = DisplayIndexToTextIndex(layout_text_offset);
          gfx::Range grapheme_range(ExpandRangeToGraphemeBoundary(
              gfx::Range(text_offset, text_offset + 1)));
          DCHECK(!grapheme_range.is_reversed());

          // The grapheme text is from layout_text_ after all rewriting. It is
          // the text that is used for shaping, so we need to convert our
          // indices back to display indices after expanding to the nearest
          // grapheme boundary.
          const Range display_range(
              TextIndexToDisplayIndex(grapheme_range.start()),
              TextIndexToDisplayIndex(grapheme_range.end()));

          // Determine the corresponding fallback font for the grapheme.
          const std::u16string_view grapheme_text(
              &GetLayoutText()[display_range.start()], display_range.length());

          if (!locale) {
            locale = internal::GetApplicationLocale();
          }
          Font fallback_font(primary_font);
          const bool fallback_found = GetFallbackFont(
              primary_font, *locale, grapheme_text, &fallback_font);

          // Only add to the breaklist if we found a fallback. This means that
          // adjacent tofu will not be in isolated runs.
          if (fallback_found) {
            const SkTypefaceID fallback_font_id = fallback_font.platform_font()
                                                      ->GetNativeSkTypeface()
                                                      ->uniqueID();
            if (layout_resolved_typefaces_.ApplyValue(fallback_font_id,
                                                      display_range)) {
              modified_breaklist = true;
            }
          }
        }
      }
    }
  }
  return modified_breaklist;
}

void RenderText::ItemizeAndShapeText(std::u16string_view text,
                                     internal::TextRunList* run_list) {
  internal::CommonizedRunsMap commonized_run_map;
  const bool successfully_shaped_runs =
      ItemizeAndShapeTextImpl(&commonized_run_map, text, run_list);

  // If we didn't successfully shape every run, break runs based on the resolved
  // typeface. This will ensure that missing glyphs are isolated to their own
  // runs, maximizing fallback opportunities.
  if (!successfully_shaped_runs && !ignore_missing_glyph_breaks_for_test_) {
    if (BuildResolvedTypefaceBreakList(run_list)) {
      ItemizeAndShapeTextImpl(&commonized_run_map, text, run_list);
    }
  }

  // Now that potentially two passes to ItemizeAndShapeTextImpl have occurred,
  // we can record the final type of fallback.
  EmitShapeRunsFallback();

  run_list->InitIndexMap();
  run_list->ComputePrecedingRunWidths();
}

bool RenderText::ItemizeAndShapeTextImpl(
    internal::CommonizedRunsMap* commonized_run_map,
    std::u16string_view text,
    internal::TextRunList* run_list) {
  run_list->Reset();
  commonized_run_map->runs.clear();

  ItemizeTextToRuns(text, run_list, commonized_run_map);
  bool successfully_shaped_runs = true;
  for (auto& iter : commonized_run_map->runs) {
    internal::TextRunHarfBuzz::FontParams font_params = iter.first;
    font_params.ComputeRenderParamsFontSizeAndBaselineOffset();
    successfully_shaped_runs &=
        ShapeRuns(text, font_params, std::move(iter.second));
  }
  return successfully_shaped_runs;
}

void RenderText::ItemizeTextToRuns(
    std::u16string_view text,
    internal::TextRunList* out_run_list,
    internal::CommonizedRunsMap* out_commonized_run_map) {
  TRACE_EVENT1("ui", "RenderTextHarfBuzz::ItemizeTextToRuns", "text_length",
               text.length());
  DCHECK(!text.empty());
  const Font& primary_font = font_list().GetPrimaryFont();
  const base::i18n::TextDirection text_direction =
      GetTextDirectionForGivenText(text);

  // ASCII text in a left-to-right paragraph is always a single left-to-right
  // run, so ICU BiDi analysis can be skipped.
  const bool is_ltr_ascii =
      text_direction == base::i18n::LEFT_TO_RIGHT && base::IsStringASCII(text);

  // If ICU fails to itemize the text, we create a run that spans the entire
  // text. This is needed because leaving the runs set empty causes some clients
  // to misbehave since they expect non-zero text metrics from a non-empty text.
  ui::gfx::BiDiLineIterator bidi_iterator;

  if (!is_ltr_ascii && !bidi_iterator.Open(text, text_direction)) {
    auto run = std::make_unique<internal::TextRunHarfBuzz>(
        font_list().GetPrimaryFont());
    run->range = Range(0, text.length());
    internal::TextRunHarfBuzz::FontParams font_params(primary_font);
    out_commonized_run_map->runs[font_params].push_back(run.get());
    out_run_list->Add(std::move(run));
    return;
  }

  // Iterator to split ranged styles and baselines. The color attributes don't
  // break text runs to keep ligature between graphemes (e.g. Arabic word).
  internal::StyleIterator style = GetLayoutTextStyleIterator();

  // Iterator to split runs in graphemes, shared by all the runs.
  RunGraphemeIterator grapheme_iterator(text);

  // Split the original text by logical runs, then each logical run by common
  // script and each sequence at special characters and style boundaries. This
  // invariant holds: bidi_run_start <= script_run_start <= run_range.start()
  // < run_range.end() <= script_run_end <= bidi_run_end
  for (size_t bidi_run_start = 0; bidi_run_start < text.length();) {
    // Determine the longest logical run (e.g. same bidi direction) from this
    // point.
    size_t bidi_run_end = text.length();
    UBiDiLevel bidi_level = 0;
    if (!is_ltr_ascii) {
      int32_t bidi_run_break = 0;
      bidi_iterator.GetLogicalRun(bidi_run_start, &bidi_run_break, &bidi_level);
      bidi_run_end = static_cast<size_t>(bidi_run_break);
    }
    DCHECK_LT(bidi_run_start, bidi_run_end);

    ApplyForcedDirection(&bidi_level);

    for (size_t script_run_start = bidi_run_start;
         script_run_start < bidi_run_end;) {
      // Find the longest sequence of characters that have at least one common
      // UScriptCode value.
      UScriptCode script = USCRIPT_INVALID_CODE;
      size_t script_run_end =
          ScriptInterval(text, script_run_start,
                         bidi_run_end - script_run_start, &script) +
          script_run_start;
      DCHECK_LT(script_run_start, script_run_end);

      DCHECK_EQ(grapheme_iterator.pos(), script_run_start);
      while (grapheme_iterator.pos() < script_run_end) {
        // Find the break boundary for style. The style won't break a grapheme
        // since the style of the first character is applied to the whole
        // grapheme.
        style.IncrementToPosition(grapheme_iterator.pos());
        size_t text_style_end = style.GetTextBreakingRange().end();

        // Break runs at certain characters that need to be rendered separately
        // to prevent an unusual character from forcing a fallback font on the
        // entire run. After script intersection, many codepoints end up in the
        // script COMMON but can't be rendered together.
        const Range run_range = FindRunBreakingCharacter(
            script, text_style_end, script_run_end, grapheme_iterator);

        DCHECK(!run_range.is_empty());
        DCHECK(IsValidCodePointIndex(text, run_range.end()));

        // Set the font params for the current run for the current run break.
        internal::TextRunHarfBuzz::FontParams font_params =
            CreateFontParams(primary_font, bidi_level, script, style);

        // Create the current run from |run_range|.
        auto run = std::make_unique<internal::TextRunHarfBuzz>(primary_font);
        run->range = run_range;

        // Add the created run to the set of runs.
        out_commonized_run_map->runs[font_params].push_back(run.get());
        out_run_list->Add(std::move(run));
      }

      // Move to the next script sequence.
      script_run_start = script_run_end;
    }

    // Move to the next direction sequence.
    bidi_run_start = bidi_run_end;
  }
}

bool RenderText::ShapeRuns(std::u16string_view text,
                           const internal::TextRunFontParams& font_params,
                           std::vector<internal::TextRunHarfBuzz*> runs) {
  TRACE_EVENT1("ui", "RenderTextHarfBuzz::ShapeRuns", "run_count", runs.size());

  // Runs with a single newline character should be skipped since they can't be
  // rendered (see http://crbug/680430). The following code sets the runs
  // shaping output to report report the missing glyph and removes the runs from
  // the vector of runs to shape. The newline character doesn't have a
  // glyph, which otherwise forces this function to go through the expensive
  // font fallbacks before reporting a missing glyph (see http://crbug/972090).
  std::vector<internal::TextRunHarfBuzz*> need_shaping_runs;
  for (internal::TextRunHarfBuzz*& run : runs) {
    if (internal::IsNewline(
            text.substr(run->range.start(), run->range.length()))) {
      // Newline runs can't be shaped. Shape this run as if the glyph is
      // missing.
      run->font_params = font_params;
      run->shape.missing_glyph_count = 1;
      run->shape.glyph_count = 1;
      run->shape.glyphs.resize(run->shape.glyph_count);
      run->shape.glyph_to_char.resize(run->shape.glyph_count);
      run->shape.positions.resize(run->shape.glyph_count);
      // Keep width as zero since newline character doesn't have a width.
    } else {
      // This run needs shaping.
      need_shaping_runs.push_back(run);
    }
  }
  runs.swap(need_shaping_runs);
  if (runs.empty()) {
    RecordShapeRunsFallback(internal::ShapeRunFallback::NO_FALLBACK);
    return true;
  }

  // Keep a set of fonts already tried for shaping runs.
  base::flat_set<SkTypefaceID> fallback_fonts_already_tried;
  std::vector<Font> fallback_font_candidates;

  // Helper to run an emoji presentation pass on matching runs with a platform
  // emoji font: the VS-15 text presentation and VS-16 color emoji presentation
  // pre-passes before primary shaping, and the bare text-default emoji pass
  // after it. Keeps run order stable and removes only fully shaped runs.
  auto try_emoji_prepass = [&](const char* emoji_font_name,
                               bool require_color_emoji, auto&& predicate) {
    if (!emoji_font_name) {
      return;
    }
    std::vector<internal::TextRunHarfBuzz*> matched_runs;
    for (internal::TextRunHarfBuzz* run : runs) {
      if (predicate(text.substr(run->range.start(), run->range.length()))) {
        matched_runs.push_back(run);
      }
    }
    if (matched_runs.empty()) {
      return;
    }
    // Cache the matched runs before shaping to avoid re-evaluating
    // |predicate| inside the std::erase_if below.
    const base::flat_set<internal::TextRunHarfBuzz*> matched(
        matched_runs.begin(), matched_runs.end());

    Font emoji_font(emoji_font_name, font_params.font_size);
    internal::TextRunHarfBuzz::FontParams emoji_font_params = font_params;
    if (emoji_font_params.SetRenderParamsOverrideSkiaFaceFromFont(
            emoji_font, emoji_font.GetFontRenderParams()) &&
        (!require_color_emoji ||
         TypefaceMayRenderColorEmoji(emoji_font_params.skia_face.get()))) {
      // Shape only the matched runs with the emoji font. Shaping unrelated
      // text with it is wasteful and would also be picked up by the cache.
      ShapeRunsWithFont(text, emoji_font_params, &matched_runs);
      fallback_font_candidates.push_back(emoji_font);
    }

    // Keep run order stable for index-to-glyph mapping. Only remove matched
    // runs that were fully shaped in the pre-pass.
    const base::flat_set<internal::TextRunHarfBuzz*> unresolved(
        matched_runs.begin(), matched_runs.end());
    std::erase_if(runs, [&](internal::TextRunHarfBuzz* run) {
      return matched.contains(run) && !unresolved.contains(run);
    });
  };

  // Pre-pass for text-presentation emoji runs.
  //
  // On Windows, DirectWrite fallback often returns Segoe UI Emoji for
  // emoji-default codepoints even when VS-15 explicitly requests text
  // presentation. We skip that color font below, but without first trying
  // Segoe UI Symbol the run may have no remaining monochrome candidate and
  // render as tofu. This mirrors Blink's Windows text-emoji fallback order:
  // prefer Segoe UI Symbol, then let the normal pipeline handle anything the
  // symbol font does not cover.
  try_emoji_prepass(GetPlatformTextEmojiFontName(),
                    /*require_color_emoji=*/false, RunRequestsTextPresentation);
  if (runs.empty()) {
    RecordShapeRunsFallback(internal::ShapeRunFallback::NO_FALLBACK);
    return true;
  }

  // Pre-pass for emoji-presentation runs.
  //
  // A "text-default emoji + VS-16" sequence (e.g. "♦\uFE0F", "☎\uFE0F",
  // "©\uFE0F") explicitly requests emoji presentation per Unicode UTS #51.
  // The OS-provided fallback path (GetFallbackFont, which calls
  // CTFontCreateForString / matchFamilyStyleCharacter / fontconfig) usually
  // returns the system *text* font for these sequences, because that font
  // already has a monochrome glyph for the base codepoint. As a result the
  // run shapes successfully with monochrome glyphs and never enters the
  // fallback chain, so the user sees text-style glyphs in tab titles and
  // other native UI surfaces that render literal Unicode text via
  // gfx::RenderText, even though VS-16 was provided.
  //
  // Blink already handles this in its Web text path via HarfBuzzFace +
  // ColorTableLookup. The native gfx::RenderText path has no equivalent,
  // which is why bug reports describe these characters rendering in color
  // in page content but as monochrome in the tab strip and other native
  // UI labels.
  //
  // Mitigation: try shaping such runs with the platform color emoji font
  // before the regular primary-fonts pass. If that succeeds (font available
  // and produces non-missing glyphs) the run is removed from `runs` and the
  // remaining pipeline is unchanged. If the color emoji font is unavailable
  // or doesn't provide a glyph, the run falls through to the existing
  // pipeline and we end up with the monochrome text glyph — i.e. current
  // behavior, never worse than today.
  try_emoji_prepass(GetPlatformColorEmojiFontName(),
                    /*require_color_emoji=*/true, RunRequestsEmojiPresentation);
  if (runs.empty()) {
    RecordShapeRunsFallback(internal::ShapeRunFallback::NO_FALLBACK);
    return true;
  }

  // Shaping with primary configured fonts from font_list().
  for (const Font& font : font_list().GetFonts()) {
    internal::TextRunHarfBuzz::FontParams test_font_params = font_params;
    if (test_font_params.SetRenderParamsRematchFont(
            font, font.GetFontRenderParams()) &&
        !FontWasAlreadyTried(test_font_params.skia_face,
                             fallback_fonts_already_tried)) {
      ShapeRunsWithFont(text, test_font_params, &runs);
      MarkFontAsTried(test_font_params.skia_face,
                      &fallback_fonts_already_tried);
      fallback_font_candidates.push_back(font);
    }
    if (runs.empty()) {
      RecordShapeRunsFallback(internal::ShapeRunFallback::NO_FALLBACK);
      return true;
    }
  }

  // Pass for bare text-default emoji runs that the primary fonts couldn't
  // shape.
  //
  // Codepoints with the Unicode `Emoji` property but not `Emoji_Presentation`
  // (e.g. U+2764 HEAVY BLACK HEART) default to text presentation per Unicode
  // UTS #51 when no variation selector follows. Blink honors that: it treats
  // them as FontFallbackPriority::kEmojiText during system fallback (see
  // FontCache::PlatformFallbackFontForCharacter) and prefers a monochrome
  // font, Segoe UI Symbol on Windows. DirectWrite fallback (GetFallbackFont
  // below) returns Segoe UI Emoji for many of them instead, so without this
  // pass the same string renders in color in native UI but monochrome in Web
  // content.
  //
  // Like Blink, this only runs after the primary fonts, so a primary font
  // glyph still wins. Runs that the text-emoji font can't fully shape fall
  // through to the regular fallback pipeline below. If this resolves every
  // remaining run, return early and record ShapeRunFallback::FALLBACK.
  try_emoji_prepass(GetPlatformTextEmojiFontName(),
                    /*require_color_emoji=*/false, RunHasBareTextDefaultEmoji);
  if (runs.empty()) {
    RecordShapeRunsFallback(internal::ShapeRunFallback::FALLBACK);
    return true;
  }

  const Font& primary_font = font_list().GetPrimaryFont();

  // Find fallback fonts for the remaining runs using a worklist algorithm. Try
  // to shape the first run by using GetFallbackFont(...) and then try shaping
  // other runs with the same font. If the first font can't be shaped, remove it
  // and continue with the remaining runs until the worklist is empty. The
  // fallback font returned by GetFallbackFont(...) depends on the text of the
  // run and the results may differ between runs.
  std::vector<internal::TextRunHarfBuzz*> remaining_unshaped_runs;
  const base::i18n::LanguageTag locale = internal::GetApplicationLocale();
  while (!runs.empty()) {
    Font fallback_font(primary_font);
    bool fallback_found;
    internal::TextRunHarfBuzz* current_run = *runs.begin();
    {
      SCOPED_UMA_HISTOGRAM_LONG_TIMER("RenderTextHarfBuzz.GetFallbackFontTime");
      TRACE_EVENT1("ui", "RenderTextHarfBuzz::GetFallbackFont", "script",
                   TRACE_STR_COPY(uscript_getShortName(font_params.script)));
      const std::u16string_view run_text =
          text.substr(current_run->range.start(), current_run->range.length());
      fallback_found =
          GetFallbackFont(primary_font, locale, run_text, &fallback_font);
    }

    if (fallback_found) {
      internal::TextRunHarfBuzz::FontParams test_font_params = font_params;
      if (test_font_params.SetRenderParamsOverrideSkiaFaceFromFont(
              fallback_font, fallback_font.GetFontRenderParams()) &&
          !FontWasAlreadyTried(test_font_params.skia_face,
                               fallback_fonts_already_tried)) {
        ShapeRunsWithFont(text, test_font_params, &runs);
        MarkFontAsTried(test_font_params.skia_face,
                        &fallback_fonts_already_tried);
      }
    }

    // Remove the first run if not fully shaped with its associated fallback
    // font.
    if (!runs.empty() && runs[0] == current_run) {
      remaining_unshaped_runs.push_back(current_run);
      runs.erase(runs.begin());
    }
  }
  runs.swap(remaining_unshaped_runs);
  if (runs.empty()) {
    RecordShapeRunsFallback(internal::ShapeRunFallback::FALLBACK);
    return true;
  }

  if (!IsRemoveFontLinkFallbacks()) {
    std::vector<Font> fallback_font_list;
    {
      SCOPED_UMA_HISTOGRAM_LONG_TIMER(
          "RenderTextHarfBuzz.GetFallbackFontsTime");
      TRACE_EVENT1("ui", "RenderTextHarfBuzz::GetFallbackFonts", "script",
                   TRACE_STR_COPY(uscript_getShortName(font_params.script)));
      fallback_font_list = GetFallbackFonts(primary_font);

#if BUILDFLAG(IS_WIN)
      // Append fonts in the fallback list of the fallback fonts.
      // TODO(tapted): Investigate whether there's a case that benefits from
      // this on Mac.
      for (const auto& fallback_font : fallback_font_candidates) {
        std::vector<Font> fallback_fonts = GetFallbackFonts(fallback_font);
        fallback_font_list.insert(fallback_font_list.end(),
                                  fallback_fonts.begin(), fallback_fonts.end());
      }

      // Add Segoe UI and its associated linked fonts to the fallback font list
      // to ensure that the fallback list covers the basic cases.
      // http://crbug.com/467459. On some Windows configurations the default
      // font could be a raster font like System, which would not give us a
      // reasonable fallback font list.
      Font segoe("Segoe UI", 13);
      if (!FontWasAlreadyTried(segoe.platform_font()->GetNativeSkTypeface(),
                               fallback_fonts_already_tried)) {
        std::vector<Font> default_fallback_families = GetFallbackFonts(segoe);
        fallback_font_list.insert(fallback_font_list.end(),
                                  default_fallback_families.begin(),
                                  default_fallback_families.end());
      }
#endif
    }

    // Use a set to track the fallback fonts and avoid duplicate entries.
    SCOPED_UMA_HISTOGRAM_LONG_TIMER(
        "RenderTextHarfBuzz.ShapeRunsWithFallbackFontsTime");
    TRACE_EVENT1("ui", "RenderTextHarfBuzz::ShapeRunsWithFallbackFonts",
                 "fonts_count", fallback_font_list.size());

    // Try shaping with the fallback fonts.
    for (const auto& font : fallback_font_list) {
      std::string font_name = font.GetFontName();

      FontRenderParamsQuery query;
      query.families.push_back(font_name);
      query.pixel_size = font_params.font_size;
      query.style = font_params.italic ? Font::ITALIC : 0;
      FontRenderParams fallback_render_params =
          GetFontRenderParams(query, nullptr);
      internal::TextRunHarfBuzz::FontParams test_font_params = font_params;
      if (test_font_params.SetRenderParamsOverrideSkiaFaceFromFont(
              font, fallback_render_params) &&
          !FontWasAlreadyTried(test_font_params.skia_face,
                               fallback_fonts_already_tried)) {
        ShapeRunsWithFont(text, test_font_params, &runs);
        MarkFontAsTried(test_font_params.skia_face,
                        &fallback_fonts_already_tried);
      }
      if (runs.empty()) {
        TRACE_EVENT_INSTANT("ui", "RenderTextHarfBuzz::FallbackFont",
                            "font_name", TRACE_STR_COPY(font_name.c_str()),
                            "primary_font_name", primary_font.GetFontName());
        RecordShapeRunsFallback(internal::ShapeRunFallback::FALLBACKS);
        return true;
      }
    }
  }

  for (internal::TextRunHarfBuzz*& run : runs) {
    if (run->shape.missing_glyph_count == std::numeric_limits<size_t>::max()) {
      run->shape.glyph_count = 0;
      run->shape.width = 0.0f;
    }
  }

  RecordShapeRunsFallback(internal::ShapeRunFallback::FAILED);
  return false;
}

void RenderText::ShapeRunsWithFont(
    std::u16string_view text,
    const internal::TextRunFontParams& font_params,
    std::vector<internal::TextRunHarfBuzz*>* in_out_runs) {
  // ShapeRunWithFont can be extremely slow, so use cached results if
  // possible. Only do this on the UI thread, to avoid synchronization
  // overhead (and because almost all calls are on the UI thread). Also avoid
  // caching long strings, to avoid blowing up the cache size.
  constexpr size_t kMaxRunLengthToCache = 25;
  static base::NoDestructor<internal::ShapeRunCache> cache;

  // Honor explicit text-presentation requests (VS-15) by refusing to shape
  // any run containing U+FE0E with a color-emoji typeface. The skipped runs
  // are appended back to `*in_out_runs` at the end so callers keep trying
  // other (non-color) fonts for them. This is the dual of the VS-16
  // pre-pass in ShapeRuns and is applied centrally here so every caller
  // (primary fonts, GetFallbackFont result, linked fallbacks) is covered.
  //
  // Inspecting the typeface is much more expensive than looking for U+FE0E,
  // which is rare, so only do it when a run has one.
  const auto requests_text_presentation =
      [text](const internal::TextRunHarfBuzz* run) {
        return RunRequestsTextPresentation(
            text.substr(run->range.start(), run->range.length()));
      };
  std::vector<internal::TextRunHarfBuzz*> deferred_text_presentation_runs;
  if (auto first_vs15 =
          std::ranges::find_if(*in_out_runs, requests_text_presentation);
      first_vs15 != in_out_runs->end() &&
      TypefaceMayRenderColorEmoji(font_params.skia_face.get())) {
    deferred_text_presentation_runs.push_back(*first_vs15);
    auto write = first_vs15;
    for (auto it = std::next(first_vs15); it != in_out_runs->end(); ++it) {
      if (requests_text_presentation(*it)) {
        deferred_text_presentation_runs.push_back(*it);
      } else {
        *write++ = *it;
      }
    }
    in_out_runs->erase(write, in_out_runs->end());
  }

  std::vector<internal::TextRunHarfBuzz*> runs_with_missing_glyphs;
  for (internal::TextRunHarfBuzz*& run : *in_out_runs) {
    // First do a cache lookup.
    bool can_use_cache = base::CurrentUIThread::IsSet() &&
                         run->range.length() <= kMaxRunLengthToCache;
    bool found_in_cache = false;
    const internal::ShapeRunWithFontInput cache_key(
        text, font_params, run->range, obscured(), glyph_width_for_test_,
        obscured_glyph_spacing(), subpixel_rendering_suppressed());
    if (can_use_cache) {
      auto found = cache.get()->Get(cache_key);
      if (found != cache.get()->end()) {
        run->UpdateFontParamsAndShape(font_params, found->second);
        found_in_cache = true;
      }
    }

    // If that fails, compute the shape of the run, and add the result to the
    // cache.
    // TODO(ccameron): Coalesce calls to ShapeRunsWithFont when possible.
    if (!found_in_cache) {
      internal::TextRunHarfBuzz::ShapeOutput output;
      ShapeRunWithFont(cache_key, &output);
      run->UpdateFontParamsAndShape(font_params, output);
      if (can_use_cache)
        cache.get()->Put(cache_key, output);
    }

    // Check to see if we still have missing glyphs.
    if (run->shape.missing_glyph_count) {
      runs_with_missing_glyphs.push_back(run);
    }
  }
  in_out_runs->swap(runs_with_missing_glyphs);

  // Re-add the runs we deferred above so callers continue to treat them as
  // needing shaping and try the next (non-color) candidate font.
  in_out_runs->insert(in_out_runs->end(),
                      deferred_text_presentation_runs.begin(),
                      deferred_text_presentation_runs.end());
}

// static
size_t RenderText::ComputeShapeRunHashForTesting(
    std::u16string_view text,
    const internal::TextRunFontParams& font_params,
    Range range) {
  return internal::ShapeRunWithFontInput(
             text, font_params, range,
             /*obscured=*/false,
             /*glyph_width_for_test=*/0.0f,
             /*obscured_glyph_spacing=*/0,
             /*subpixel_rendering_suppressed=*/false)
      .hash;
}

void RenderText::EnsureLayoutRunList() {
  // Update layout run list if the device scale factor has changed since the
  // layout run list was last updated, as changes in device scale factor change
  // subpixel positioning, at least on Linux and Chrome OS.
  const float device_scale_factor = GetFontRenderParamsDeviceScaleFactor();

  if (update_layout_run_list_ || device_scale_factor_ != device_scale_factor) {
    device_scale_factor_ = device_scale_factor;
    layout_run_list_.Reset();

    const std::u16string_view text = GetLayoutText();
    if (!text.empty()) {
      ItemizeAndShapeText(text, &layout_run_list_);
    }

    display_run_list_.reset();
    update_display_text_ = true;
    update_layout_run_list_ = false;
  }
  if (update_display_text_) {
    shaped_text_.reset();
    UpdateDisplayText(multiline() ? 0 : layout_run_list_.width());
    update_display_text_ = false;
    update_display_run_list_ = text_elided_;
  }
}

// Returns the current run list, |display_run_list_| if the text is elided, or
// |layout_run_list_| otherwise.
internal::TextRunList* RenderText::GetRunList() {
  DCHECK(!update_layout_run_list_);
  DCHECK(!update_display_run_list_);
  return text_elided_ ? display_run_list_.get() : &layout_run_list_;
}

bool RenderText::IsValidDisplayRange(Range display_range) {
  // The |display_text_| is an elided version of |layout_text_|. Removing
  // codepoints from the text may break the conversion for codepoint offsets
  // between text to display_text offset. For elding behaviors that truncate
  // codepoint at the end, the conversion will work just fine. But for eliding
  // behavior that truncate at the beginning of middle of the text, the offsets
  // are completely wrong and should not be used.
  // TODO(http://crbug.com/1085014): Fix eliding for the broken cases.
  switch (elide_behavior()) {
    case NO_ELIDE:
    case FADE_TAIL:
      return display_range.IsBoundedBy(Range(0, GetDisplayText().length()));
    case TRUNCATE:
    case ELIDE_TAIL:
      return display_range.IsBoundedBy(Range(0, GetLayoutText().length()));
    case ELIDE_HEAD:
    case ELIDE_MIDDLE:
    case ELIDE_EMAIL:
      return !text_elided_;
  }
}

void RenderText::RecordShapeRunsFallback(internal::ShapeRunFallback fallback) {
  last_shape_run_metric_.emplace(fallback);
}

void RenderText::EmitShapeRunsFallback() {
  if (last_shape_run_metric_.has_value()) {
    UMA_HISTOGRAM_ENUMERATION("RenderTextHarfBuzz.ShapeRunsFallback",
                              last_shape_run_metric_.value());
  }
}

void RenderText::GetDecoratedTextForRange(const Range& text_range,
                                          DecoratedText* decorated_text) {
  EnsureLayout();

  decorated_text->attributes.clear();
  decorated_text->text = GetTextFromRange(text_range);

  // The range on the runs below is in display offsets, not logical offsets.
  // This means we need to convert the text range to a display range before
  // running the intersection logic below, or else we won't get the attributes
  // for the obscured grapheme composed of multiple codepoints.
  const Range display_range(TextIndexToDisplayIndex(text_range.start()),
                            TextIndexToDisplayIndex(text_range.end()));

  const internal::TextRunList* run_list = GetRunList();
  for (size_t i = 0; i < run_list->size(); i++) {
    const internal::TextRunHarfBuzz& run = *run_list->runs()[i];

    const Range intersection = display_range.Intersect(run.range);
    DCHECK(!intersection.is_reversed());

    if (!intersection.is_empty()) {
      int style = Font::NORMAL;
      if (run.font_params.italic)
        style |= Font::ITALIC;
      if (run.font_params.underline || run.font_params.heavy_underline)
        style |= Font::UNDERLINE;
      if (run.font_params.strike) {
        style |= Font::STRIKE_THROUGH;
      }

      // Get range relative to the decorated text in logical offsets. The
      // `intersection` is in display offsets but logical text offsets are
      // expected in the range attribute of `DecoratedText::RangedAttribute`.
      Range intersection_text_range =
          Range(DisplayIndexToTextIndex(intersection.start()),
                DisplayIndexToTextIndex(intersection.end()));
      DecoratedText::RangedAttribute attribute(
          Range(intersection_text_range.start() - text_range.GetMin(),
                intersection_text_range.end() - text_range.GetMin()),
          run.font_params.font.Derive(0, style, run.font_params.weight));

      attribute.strike = run.font_params.strike;
      decorated_text->attributes.push_back(attribute);
    }
  }
}

}  // namespace gfx
