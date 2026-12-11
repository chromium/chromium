// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/parser/css_property_parser.h"

#include "base/compiler_specific.h"
#include "third_party/blink/renderer/core/css/css_pending_substitution_value.h"
#include "third_party/blink/renderer/core/css/css_property_name.h"
#include "third_party/blink/renderer/core/css/css_unicode_range_value.h"
#include "third_party/blink/renderer/core/css/css_unparsed_declaration_value.h"
#include "third_party/blink/renderer/core/css/hash_tools.h"
#include "third_party/blink/renderer/core/css/parser/at_rule_descriptor_parser.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_impl.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_local_context.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_mode.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_save_point.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_token_stream.h"
#include "third_party/blink/renderer/core/css/parser/css_variable_parser.h"
#include "third_party/blink/renderer/core/css/properties/css_parsing_utils.h"
#include "third_party/blink/renderer/core/css/properties/css_property.h"
#include "third_party/blink/renderer/core/css/properties/shorthand.h"
#include "third_party/blink/renderer/core/css/property_bitsets.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/style_property_shorthand.h"
#include "third_party/blink/renderer/platform/wtf/text/character_visitor.h"

namespace blink {

using css_parsing_utils::ConsumeIdent;
using css_parsing_utils::IsImplicitProperty;
using css_parsing_utils::ParseLonghand;

class CSSIdentifierValue;

namespace {

bool IsPropertyAllowedInRule(const CSSProperty& property,
                             StyleRule::RuleType rule_type) {
  // This function should be called only when parsing a property. Shouldn't
  // reach here with a descriptor.
  DCHECK(property.IsProperty());
  switch (rule_type) {
    case StyleRule::kStyle:
    case StyleRule::kScope:
      return true;
    case StyleRule::kPage:
    case StyleRule::kPageMargin:
      // TODO(sesse): Limit the allowed properties here.
      // https://www.w3.org/TR/css-page-3/#page-property-list
      // https://www.w3.org/TR/css-page-3/#margin-property-list
      return true;
    case StyleRule::kKeyframe:
      return property.IsValidForKeyframe();
    case StyleRule::kPositionTry:
      return property.IsValidForPositionTry();
    default:
      NOTREACHED();
  }
}

}  // namespace

CSSPropertyParser::CSSPropertyParser(
    CSSParserTokenStream& stream,
    const CSSParserContext* context,
    HeapVector<CSSPropertyValue, 64>* parsed_properties)
    : stream_(stream),
      context_(context),
      parsed_properties_(parsed_properties) {
  // Strip initial whitespace/comments from stream_.
  stream_.ConsumeWhitespace();
}

bool CSSPropertyParser::ParseValue(
    CSSPropertyID unresolved_property,
    bool allow_important_annotation,
    CSSParserTokenStream& stream,
    const CSSParserContext* context,
    HeapVector<CSSPropertyValue, 64>& parsed_properties,
    StyleRule::RuleType rule_type) {
  CSSPropertyParser parser(stream, context, &parsed_properties);
  CSSPropertyID resolved_property = ResolveCSSPropertyID(unresolved_property);
  bool parse_success;
  if (rule_type == StyleRule::kFontFace) {
    parse_success = parser.ParseFontFaceDescriptor(resolved_property);
  } else {
    parse_success = parser.ParseValueStart(
        unresolved_property, allow_important_annotation, rule_type);
  }

  // This doesn't count UA style sheets
  if (parse_success) {
    context->Count(unresolved_property);
  }

  return parse_success;
}

// NOTE: “stream” cannot include !important; this is for setting properties
// from CSSOM or similar. |unresolved_property| may be an alias (e.g.,
// kWebkitBackgroundClip); it is resolved internally but the unresolved ID is
// preserved in the local context so that UseAliasParsing() works correctly.
const CSSValue* CSSPropertyParser::ParseSingleValue(
    CSSPropertyID unresolved_property,
    CSSParserTokenStream& stream,
    const CSSParserContext* context) {
  auto local_context = CSSParserLocalContext(
      CSSPropertyName(unresolved_property), CSSPropertyID::kInvalid);
  return ParseSingleValue(unresolved_property, stream, context, local_context);
}

const CSSValue* CSSPropertyParser::ParseSingleValue(
    CSSPropertyID unresolved_property,
    CSSParserTokenStream& stream,
    const CSSParserContext* context,
    CSSParserLocalContext& local_context) {
  DCHECK(context);
  stream.ConsumeWhitespace();

  const CSSValue* value =
      css_parsing_utils::ConsumeCSSWideKeyword(stream, *context);
  if (!value) {
    value = ParseLonghand(unresolved_property, *context, local_context, stream);
  }
  if (!value || !stream.AtEnd()) {
    return nullptr;
  }
  return value;
}

StringView StripInitialWhitespace(StringView value) {
  wtf_size_t initial_whitespace_len = 0;
  // SAFETY: index checked against length prior to use via &&-expression.
  while (initial_whitespace_len < value.length() &&
         IsHTMLSpace(UNSAFE_BUFFERS(value[initial_whitespace_len]))) {
    ++initial_whitespace_len;
  }
  return StringView(value, initial_whitespace_len);
}

bool CSSPropertyParser::ParseValueStart(CSSPropertyID unresolved_property,
                                        bool allow_important_annotation,
                                        StyleRule::RuleType rule_type) {
  if (ParseCSSWideKeyword(unresolved_property, rule_type)) {
    return true;
  }

  CSSPropertyID property_id = ResolveCSSPropertyID(unresolved_property);
  const CSSProperty& property = CSSProperty::Get(property_id);
  // If a CSSPropertyID is only a known descriptor (@fontface, @property), not a
  // style property, it will not be a valid declaration.
  if (!property.IsProperty()) {
    return false;
  }
  if (!IsPropertyAllowedInRule(property, rule_type)) {
    return false;
  }
  int parsed_properties_size = parsed_properties_->size();

  bool is_shorthand = property.IsShorthand();
  DCHECK(context_);

  // A value that starts with var() or env() never parses as a regular
  // property value (no property grammar accepts these functions); it can only
  // be handled by the unparsed-declaration path below. That is a very common
  // case ("color: var(--x)"), so skip the attempt that is certain to fail and
  // the rewind (and re-tokenization) after it.
  const CSSValueID first_function_id = stream_.Peek().FunctionId();
  const bool starts_with_substitution_function =
      first_function_id == CSSValueID::kVar ||
      first_function_id == CSSValueID::kEnv;

  if (!starts_with_substitution_function) {
    CSSParserTokenStream::State savepoint = stream_.Save();
    CSSParserLocalContext local_context(CSSPropertyName(unresolved_property),
                                        CSSPropertyID::kInvalid);

    // NOTE: The first branch of the if here uses the tokenized form,
    // and the second uses the streaming parser. This is only allowed
    // since they start from the same place and we reset both below,
    // so they cannot go out of sync.
    if (is_shorthand) {
      local_context.SetCurrentShorthand(property_id);
      // Variable references will fail to parse here and will fall out to the
      // variable ref parser below.
      //
      // NOTE: We call ParseShorthand() with important=false, since we don't
      // know yet whether we have !important or not. We'll change the flag for
      // all added properties below (ParseShorthand() makes its own calls to
      // AddProperty(), since there may be more than one of them).
      if (To<Shorthand>(property).ParseShorthand(
              /*important=*/false, stream_, *context_, local_context,
              *parsed_properties_)) {
        bool important = css_parsing_utils::MaybeConsumeImportant(
            stream_, allow_important_annotation);
        if (stream_.AtEnd()) {
          if (important) {
            for (wtf_size_t property_idx = parsed_properties_size;
                 property_idx < parsed_properties_->size(); ++property_idx) {
              (*parsed_properties_)[property_idx].SetImportant();
            }
          }
          return true;
        }
      }

      // Remove any properties that may have been added by ParseShorthand()
      // during a failing parse earlier.
      parsed_properties_->Shrink(parsed_properties_size);
    } else {
      if (const CSSValue* parsed_value = ParseLonghand(
              unresolved_property, *context_, local_context, stream_)) {
        bool important = css_parsing_utils::MaybeConsumeImportant(
            stream_, allow_important_annotation);
        if (stream_.AtEnd()) {
          AddProperty(property_id, CSSPropertyID::kInvalid, *parsed_value,
                      important, IsImplicitProperty::kNotImplicit,
                      *parsed_properties_);
          return true;
        }
      }
    }

    // We did not parse properly without variable substitution,
    // so rewind the stream, and see if parsing it as something
    // containing variables will help.
    //
    // Note that if so, this needs the original text, so we need to take
    // note of the original offsets so that we can see what we tokenized.
    stream_.EnsureLookAhead();
    stream_.Restore(savepoint);
  }

  // From here we can end up parsing arbitrary CSS properties via
  // if(supports(<property>:<value>)). CSS parsing can in some cases be unsafe
  // cross threads where we rely on static Persistent objects which are not
  // thread local.
  //
  // Some CSSParser APIS are invoked off main thread for canvas APIs, but should
  // never end up here.
  CHECK(IsMainThread());

  bool important = false;
  CSSVariableData* variable_data =
      CSSVariableParser::ConsumeUnparsedDeclaration(
          stream_,
          /*allow_important_annotation=*/true,
          /*is_animation_tainted=*/false,
          /*must_contain_variable_reference=*/true,
          /*restricted_value=*/true, /*comma_ends_declaration=*/false,
          important, *context_);
  if (!variable_data) {
    return false;
  }

  auto* variable = MakeGarbageCollected<CSSUnparsedDeclarationValue>(
      variable_data, context_);
  if (is_shorthand) {
    const cssvalue::CSSPendingSubstitutionValue& pending_value =
        *MakeGarbageCollected<cssvalue::CSSPendingSubstitutionValue>(
            property_id, variable);
    css_parsing_utils::AddExpandedPropertyForValue(
        property_id, pending_value, important, *parsed_properties_);
  } else {
    AddProperty(property_id, CSSPropertyID::kInvalid, *variable, important,
                IsImplicitProperty::kNotImplicit, *parsed_properties_);
  }
  return true;
}

static inline bool IsExposedInMode(const ExecutionContext* execution_context,
                                   const CSSUnresolvedProperty& property,
                                   CSSParserMode mode) {
  return mode == kUASheetMode ? property.IsUAExposed(execution_context)
                              : property.IsWebExposed(execution_context);
}

// Take the given string, lowercase it (with possible caveats;
// see comments on the LChar version), convert it to ASCII and store it into
// the buffer together with a zero terminator. The string and zero terminator
// is assumed to fit.
//
// Returns false if the string contains a code unit outside ASCII (>= 0x80),
// so that it could never match any CSS properties or values. (ASCII
// characters that cannot occur in a property or value name are copied like
// in the LChar version and simply fail the lookup.)
static inline bool QuasiLowercaseIntoBuffer(base::span<const UChar> chars,
                                            char* dst) {
  // This is hot even for pure-ASCII CSS, since a single non-Latin-1
  // character anywhere in a stylesheet makes the whole sheet a 16-bit
  // string. So process four code units at a time: if none has a bit above
  // 0x7F set, narrow them to bytes and use the same trick as the LChar
  // version below (see the comments there); otherwise fall through to the
  // per-character loop, which rejects them.
  const UChar* src = chars.data();
  const unsigned length = static_cast<unsigned>(chars.size());
  unsigned i;
  for (i = 0; i < (length & ~3); i += 4) {
    uint64_t x;
    UNSAFE_BUFFERS(memcpy(&x, src + i, sizeof(x)));
    if (x & 0xFF80FF80FF80FF80ULL) {
      break;  // Some code unit >= 0x80; handled (rejected) below.
    }
    uint32_t narrowed = static_cast<uint32_t>(x & 0xFF) |
                        static_cast<uint32_t>((x >> 8) & 0xFF00) |
                        static_cast<uint32_t>((x >> 16) & 0xFF0000) |
                        static_cast<uint32_t>((x >> 24) & 0xFF000000);
    narrowed |= (narrowed & 0x40404040) >> 1;
    UNSAFE_BUFFERS(memcpy(dst + i, &narrowed, sizeof(narrowed)));
  }
  for (; i < length; ++i) {
    const UChar c = UNSAFE_BUFFERS(src[i]);
    if (c & 0xFF80) {
      return false;  // Not ASCII.
    }
    UNSAFE_BUFFERS(dst[i]) = static_cast<char>(c | ((c & 0x40) >> 1));
  }
  return true;
}

// Fast-path version for LChar strings. This uses the fact that all
// CSS properties and values are restricted to [a-zA-Z0-9-]. Crucially,
// this means we can do whatever we want to the six characters @[\]^_,
// because they cannot match any known values anyway. We use this to
// get a faster lowercasing than ToAsciiLower() (which uses a table)
// can give us; we take anything in the range [0x40, 0x7f] and just
// set the 0x20 bit. This converts A-Z to a-z and messes up @[\]^_
// (so that they become `{|}~<DEL>, respectively). Things outside this
// range, such as 0-9 and -, are unchanged.
//
// This version never returns false, since the [0x80, 0xff] range
// won't match anything anyway (it is really only needed for UChar,
// since otherwise we could have e.g. U+0161 be downcasted to 0x61).
static inline bool QuasiLowercaseIntoBuffer(base::span<const LChar> chars,
                                            char* dst) {
  const LChar* src = chars.data();
  unsigned length = static_cast<unsigned>(chars.size());
  unsigned i;
  for (i = 0; i < (length & ~3); i += 4) {
    uint32_t x;
    UNSAFE_BUFFERS(memcpy(&x, src + i, sizeof(x)));
    x |= (x & 0x40404040) >> 1;
    UNSAFE_BUFFERS(memcpy(dst + i, &x, sizeof(x)));
  }
  for (; i < length; ++i) {
    LChar c = UNSAFE_BUFFERS(src[i]);
    UNSAFE_BUFFERS(dst[i]) = c | ((c & 0x40) >> 1);
  }
  return true;
}

// The "exposed" property is different from the incoming property in the
// following cases:
//
//  - The property has an alternative property [1] which is enabled. Note that
//    alternative properties also can have alternative properties.
//  - The property is not enabled. This is represented by
//    CSSPropertyID::kInvalid.
//
// [1] See documentation near "alternative_of" in css_properties.json5.
static CSSPropertyID ExposedProperty(CSSPropertyID property_id,
                                     const ExecutionContext* execution_context,
                                     CSSParserMode mode) {
  const CSSUnresolvedProperty& property =
      CSSUnresolvedProperty::Get(property_id);
  CSSPropertyID alternative_id = property.GetAlternative();
  if (alternative_id != CSSPropertyID::kInvalid) {
    if (CSSPropertyID exposed_id =
            ExposedProperty(alternative_id, execution_context, mode);
        exposed_id != CSSPropertyID::kInvalid) {
      return exposed_id;
    }
  }
  return IsExposedInMode(execution_context, property, mode)
             ? property_id
             : CSSPropertyID::kInvalid;
}

template <typename CharacterType>
static CSSPropertyID UnresolvedCSSPropertyID(
    const ExecutionContext* execution_context,
    base::span<const CharacterType> property_name,
    CSSParserMode mode) {
  unsigned length = static_cast<unsigned>(property_name.size());
  if (length == 0) {
    return CSSPropertyID::kInvalid;
  }
  if (length >= 3 && property_name[0] == '-' &&
      UNSAFE_BUFFERS(property_name[1]) == '-') {
    return CSSPropertyID::kVariable;
  }
  if (length > kMaxCSSPropertyNameLength) {
    return CSSPropertyID::kInvalid;
  }

  char buffer[kMaxCSSPropertyNameLength];
  if (!QuasiLowercaseIntoBuffer(property_name, buffer)) {
    return CSSPropertyID::kInvalid;
  }

  const char* name = buffer;
  const Property* hash_table_entry = FindProperty(name, length);
#if DCHECK_IS_ON()
  // Verify that we get the same answer with standard lowercasing.
  for (unsigned i = 0; i < length; ++i) {
    UNSAFE_BUFFERS(buffer[i] = ToAsciiLower(property_name[i]));
  }
  DCHECK_EQ(hash_table_entry, FindProperty(buffer, length));
#endif
  if (!hash_table_entry) {
    return CSSPropertyID::kInvalid;
  }

  int id_and_exposed_bit = hash_table_entry->id_and_exposed_bit;
  if (id_and_exposed_bit & kNotKnownExposedPropertyBit) {
    // The property is behind a runtime flag, so we need to go ahead
    // and actually do the resolution to see if that flag is on or not.
    // This should happen only occasionally.
    CSSPropertyID property_id = static_cast<CSSPropertyID>(
        id_and_exposed_bit & ~kNotKnownExposedPropertyBit);
    return ExposedProperty(property_id, execution_context, mode);
  } else {
    CSSPropertyID property_id = static_cast<CSSPropertyID>(id_and_exposed_bit);
    DCHECK_EQ(property_id,
              ExposedProperty(property_id, execution_context, mode));
    return property_id;
  }
}

CSSPropertyID UnresolvedCSSPropertyID(const ExecutionContext* execution_context,
                                      StringView string,
                                      CSSParserMode mode) {
  return VisitCharacters(string, [&](auto chars) {
    return UnresolvedCSSPropertyID(execution_context, chars, mode);
  });
}

template <typename CharacterType>
static CSSValueID CssValueKeywordID(
    base::span<const CharacterType> value_keyword) {
  char buffer[kMaxCSSValueKeywordLength];
  if (!QuasiLowercaseIntoBuffer(value_keyword, buffer)) {
    return CSSValueID::kInvalid;
  }

  unsigned length = static_cast<unsigned>(value_keyword.size());
  const Value* hash_table_entry = FindValue(buffer, length);
#if DCHECK_IS_ON()
  // Verify that we get the same answer with standard lowercasing.
  for (unsigned i = 0; i < length; ++i) {
    UNSAFE_BUFFERS(buffer[i] = ToAsciiLower(value_keyword[i]));
  }
  DCHECK_EQ(hash_table_entry, FindValue(buffer, length));
#endif
  return hash_table_entry ? static_cast<CSSValueID>(hash_table_entry->id)
                          : CSSValueID::kInvalid;
}

CSSValueID CssValueKeywordID(StringView string) {
  unsigned length = string.length();
  if (!length) {
    return CSSValueID::kInvalid;
  }
  if (length > kMaxCSSValueKeywordLength) {
    return CSSValueID::kInvalid;
  }

  return string.Is8Bit() ? CssValueKeywordID(string.Span8())
                         : CssValueKeywordID(string.Span16());
}

const CSSValue* CSSPropertyParser::ConsumeCSSWideKeyword(
    CSSParserTokenStream& stream,
    const CSSParserContext& context,
    bool allow_important_annotation,
    bool& important) {
  CSSParserTokenStream::State savepoint = stream.Save();

  const CSSValue* value =
      css_parsing_utils::ConsumeCSSWideKeyword(stream, context);
  if (!value) {
    // No need to Restore(), we are at the right spot anyway.
    // (We do this instead of relying on CSSParserTokenStream's
    // Restore() optimization, as this path is so hot.)
    return nullptr;
  }

  important = css_parsing_utils::MaybeConsumeImportant(
      stream, allow_important_annotation);
  if (!stream.AtEnd()) {
    stream.Restore(savepoint);
    return nullptr;
  }

  return value;
}

bool CSSPropertyParser::ParseCSSWideKeyword(CSSPropertyID unresolved_property,
                                            bool allow_important_annotation) {
  bool important;
  const CSSValue* value = ConsumeCSSWideKeyword(
      stream_, *context_, allow_important_annotation, important);
  if (!value) {
    return false;
  }

  CSSPropertyID property = ResolveCSSPropertyID(unresolved_property);
  const StylePropertyShorthand& shorthand = shorthandForProperty(property);
  if (!shorthand.length()) {
    if (!CSSProperty::Get(property).IsProperty()) {
      return false;
    }
    AddProperty(property, CSSPropertyID::kInvalid, *value, important,
                IsImplicitProperty::kNotImplicit, *parsed_properties_);
  } else {
    css_parsing_utils::AddExpandedPropertyForValue(property, *value, important,
                                                   *parsed_properties_);
  }
  return true;
}

bool CSSPropertyParser::ParseFontFaceDescriptor(
    CSSPropertyID resolved_property) {
  // TODO(meade): This function should eventually take an AtRuleDescriptorID.
  const AtRuleDescriptorID id =
      CSSPropertyIDAsAtRuleDescriptor(resolved_property);
  if (id == AtRuleDescriptorID::Invalid) {
    return false;
  }

  CSSValue* parsed_value =
      AtRuleDescriptorParser::ParseFontFaceDescriptor(id, stream_, *context_);
  if (!parsed_value) {
    return false;
  }

  AddProperty(resolved_property,
              CSSPropertyID::kInvalid /* current_shorthand */, *parsed_value,
              false /* important */, IsImplicitProperty::kNotImplicit,
              *parsed_properties_);
  return true;
}

}  // namespace blink
