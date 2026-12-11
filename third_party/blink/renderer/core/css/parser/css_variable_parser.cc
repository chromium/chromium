// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/parser/css_variable_parser.h"

#include <algorithm>
#include <optional>

#include "base/compiler_specific.h"
#include "third_party/blink/renderer/core/css/css_attr_type.h"
#include "third_party/blink/renderer/core/css/css_syntax_component.h"
#include "third_party/blink/renderer/core/css/css_syntax_definition.h"
#include "third_party/blink/renderer/core/css/css_unparsed_declaration_value.h"
#include "third_party/blink/renderer/core/css/if_condition.h"
#include "third_party/blink/renderer/core/css/parser/css_if_parser.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_context.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_local_context.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_token.h"
#include "third_party/blink/renderer/core/css/parser/css_property_parser.h"
#include "third_party/blink/renderer/core/css/properties/css_parsing_utils.h"
#include "third_party/blink/renderer/core/css/resolver/style_cascade.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

namespace blink {

bool CSSVariableParser::IsValidVariableName(const CSSParserToken& token) {
  if (token.GetType() != kIdentToken) {
    return false;
  }

  return IsValidVariableName(token.Value());
}

bool CSSVariableParser::IsValidVariableName(StringView string) {
  // SAFETY: insufficiently long string short-circuited in &&-expression.
  return string.length() >= 3 && UNSAFE_BUFFERS(string[0]) == '-' &&
         UNSAFE_BUFFERS(string[1]) == '-';
}

bool CSSVariableParser::StartsCustomPropertyDeclaration(
    CSSParserTokenStream& stream) {
  if (!CSSVariableParser::IsValidVariableName(stream.Peek())) {
    return false;
  }
  CSSParserTokenStream::State state = stream.Save();
  stream.ConsumeIncludingWhitespace();  // <ident>
  bool result = stream.Peek().GetType() == kColonToken;
  stream.Restore(state);
  return result;
}

const CSSValue* CSSVariableParser::ParseDeclarationIncludingCSSWide(
    CSSParserTokenStream& stream,
    bool is_animation_tainted,
    const CSSParserContext& context) {
  stream.EnsureLookAhead();
  bool important_ignored;
  if (const CSSValue* css_wide = CSSPropertyParser::ConsumeCSSWideKeyword(
          stream, context, /*allow_important_annotation=*/true,
          important_ignored)) {
    return css_wide;
  }
  CSSVariableData* variable_data = ConsumeUnparsedDeclaration(
      stream,
      /*allow_important_annotation=*/true, is_animation_tainted,
      /*must_contain_variable_reference=*/false,
      /*restricted_value=*/false,
      /*comma_ends_declaration=*/false, important_ignored, context);
  if (!variable_data) {
    return nullptr;
  }
  return MakeGarbageCollected<CSSUnparsedDeclarationValue>(variable_data,
                                                           &context);
}

CSSUnparsedDeclarationValue* CSSVariableParser::ParseDeclarationValue(
    StringView text,
    bool is_animation_tainted,
    const CSSParserContext& context) {
  // Note that positioned braces are allowed in custom property declarations
  // (i.e., restricted_value=false).
  CSSParserTokenStream stream(text);
  bool important;
  CSSVariableData* variable_data = ConsumeUnparsedDeclaration(
      stream,
      /*allow_important_annotation=*/false, is_animation_tainted,
      /*must_contain_variable_reference=*/false,
      /*restricted_value=*/false,
      /* comma_ends_declaration=*/false, important, context);
  if (!variable_data) {
    return nullptr;
  }
  return MakeGarbageCollected<CSSUnparsedDeclarationValue>(variable_data,
                                                           &context);
}

static bool ConsumeUnparsedValue(CSSParserTokenStream& stream,
                                 bool restricted_value,
                                 CSSParserTokenType stop_type,
                                 VariableDataFeatures& features,
                                 const CSSParserContext& context,
                                 wtf_size_t* value_end_offset = nullptr);

// Consumes the following sequence of tokens:
// <declaration-value> <separator-token> <declaration-value>?
static bool ConsumeCommonArgumentGrammarContent(
    CSSParserTokenStream& stream,
    VariableDataFeatures& features,
    CSSParserTokenType separator_type,
    bool separator_required,
    const CSSParserContext& context) {
  stream.ConsumeWhitespace();

  wtf_size_t start_offset = stream.Offset();
  // Parse first <declaration-value>.
  if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                            /*stop_type=*/separator_type, features, context) ||
      stream.Offset() == start_offset) {
    return false;
  }

  if (stream.AtEnd() && !separator_required) {
    // Second <declaration-value> is optional.
    return true;
  }

  if (stream.Peek().GetType() != separator_type) {
    return false;
  }
  stream.ConsumeIncludingWhitespace();

  if (stream.AtEnd()) {
    // Second <declaration-value> may be empty.
    return true;
  }

  // Parse second <declaration-value>.
  if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                            /*stop_type=*/kEOFToken, features, context)) {
    return false;
  }
  return stream.AtEnd();
}

// Argument grammar:
// ( <declaration-value>, <declaration-value>? )
// Used for var(), attr(), env(), inherit() and <if-args-branch> in if().
static bool ConsumeCommonArgumentGrammar(CSSParserTokenStream& stream,
                                         VariableDataFeatures& features,
                                         const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  return ConsumeCommonArgumentGrammarContent(
      stream, features, /*separator_type=*/kCommaToken,
      /*separator_required=*/false, context);
}

static bool ConsumeVariableReference(CSSParserTokenStream& stream,
                                     VariableDataFeatures& features,
                                     const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  stream.ConsumeWhitespace();
  if (stream.Peek().GetType() != kIdentToken ||
      !CSSVariableParser::IsValidVariableName(
          stream.ConsumeIncludingWhitespace())) {
    return false;
  }
  if (stream.AtEnd()) {
    return true;
  }

  if (stream.Peek().GetType() != kCommaToken) {
    return false;
  }
  stream.Consume();  // kCommaToken

  // Parse the fallback value.
  if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                            /*stop_type=*/kEOFToken, features, context)) {
    return false;
  }
  return stream.AtEnd();
}

static bool ConsumeEnvVariableReference(CSSParserTokenStream& stream,
                                        VariableDataFeatures& features,
                                        const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  stream.ConsumeWhitespace();
  if (stream.Peek().GetType() != kIdentToken) {
    return false;
  }
  CSSParserToken token = stream.ConsumeIncludingWhitespace();
  if (stream.AtEnd()) {
    return true;
  }

  if (RuntimeEnabledFeatures::ViewportSegmentsEnabled(
          context.GetExecutionContext())) {
    // Consume any number of integer values that indicate the indices for a
    // multi-dimensional variable.
    while (stream.Peek().GetType() == kNumberToken) {
      token = stream.ConsumeIncludingWhitespace();
      if (token.GetNumericValueType() != kIntegerValueType) {
        return false;
      }
      if (token.NumericValue() < 0.) {
        return false;
      }
    }

    // If that's all we had (either ident then integers or just the ident) then
    // the env() is valid.
    if (stream.AtEnd()) {
      return true;
    }
  }

  // Otherwise we need a comma followed by an optional fallback value.
  if (stream.Peek().GetType() != kCommaToken) {
    return false;
  }
  stream.Consume();  // kCommaToken

  // Parse the fallback value.
  if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                            /*stop_type=*/kEOFToken, features, context)) {
    return false;
  }
  return stream.AtEnd();
}

// attr() = attr( <attr-name> [ type(<syntax>) | string | <unit> ]?,
// <declaration-value>?)
// Argument grammar:
// <attr-args> = attr( <declaration-value>, <declaration-value>? )
// https://drafts.csswg.org/css-values-5/#attr-notation
static bool ConsumeAttributeReference(CSSParserTokenStream& stream,
                                      VariableDataFeatures& features,
                                      const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  stream.ConsumeWhitespace();

  // Parse <attr-name>.
  if (stream.Peek().GetType() != kIdentToken) {
    return false;
  }
  stream.ConsumeIncludingWhitespace();  // kIdentToken
  if (stream.AtEnd()) {
    // attr = attr(<attr-name>) is allowed, so return true.
    return true;
  }

  std::optional<CSSAttrType> attr_type = CSSAttrType::Consume(stream);
  if (stream.AtEnd() && attr_type.has_value()) {
    // The fallback is optional.
    return true;
  }

  if (stream.Peek().GetType() != kCommaToken) {
    return false;
  }
  stream.ConsumeIncludingWhitespace();

  if (stream.AtEnd()) {
    // The fallback may be empty.
    return true;
  }

  // Parse the fallback value.
  if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                            /*stop_type=*/kEOFToken, features, context)) {
    return false;
  }
  return stream.AtEnd();
}

// <if()> = if( [ <if-condition> : <declaration-value>? ; ]*
//              <if-condition> : <declaration-value>? ;? )
// <if-condition> = <boolean-expr[ <if-test> ]> | else
// <if-test> =
//   supports( [ <supports-condition> | <ident> : <declaration-value> ] ) |
//   media( <media-query> ) |
//   style( <style-query> )
// https://www.w3.org/TR/css-values-5/#if-notation
static bool ConsumeIf(CSSParserTokenStream& stream,
                      VariableDataFeatures& features,
                      const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  CSSIfParser parser(context);

  stream.ConsumeWhitespace();
  while (parser.ConsumeIfCondition(stream)) {
    if (stream.Peek().GetType() != kColonToken) {
      return false;
    }
    stream.ConsumeIncludingWhitespace();
    // Parse <declaration-value>
    if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                              /*stop_type=*/kEOFToken, features, context)) {
      return false;
    }
    if (stream.AtEnd()) {
      return true;
    }
    if (stream.Peek().GetType() != kSemicolonToken) {
      return false;
    }
    stream.ConsumeIncludingWhitespace();
    if (stream.AtEnd()) {
      return true;
    }
  }
  return false;
}

static bool ConsumeInternalAutoBase(CSSParserTokenStream& stream,
                                    VariableDataFeatures& features,
                                    const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  stream.ConsumeWhitespace();

  if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                            /*stop_type=*/kCommaToken, features, context)) {
    return false;
  }

  if (stream.Peek().GetType() != kCommaToken) {
    return false;
  }
  stream.ConsumeIncludingWhitespace();

  if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                            /*stop_type=*/kCommaToken, features, context)) {
    return false;
  }
  return stream.AtEnd();
}

// ident() = ident( <ident-arg>+ )
// Argument grammar:
// <ident-args> = ident( <declaration-value> )
// https://drafts.csswg.org/css-values-5/#ident
static bool ConsumeIdent(CSSParserTokenStream& stream,
                         VariableDataFeatures& features,
                         const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  stream.ConsumeWhitespace();
  if (stream.AtEnd()) {
    return false;
  }
  if (stream.Peek().GetType() == kLeftBraceToken) {
    // https://drafts.csswg.org/css-values-5/#component-function-commas
    CSSParserTokenStream::BlockGuard brace_guard(stream);
    stream.ConsumeWhitespace();
    if (stream.AtEnd()) {
      return false;
    }
    if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                              /*stop_type=*/kEOFToken, features, context) ||
        !stream.AtEnd()) {
      return false;
    }
  } else if (!ConsumeUnparsedValue(stream, /*restricted_value=*/true,
                                   /*stop_type=*/kCommaToken, features,
                                   context)) {
    return false;
  }
  stream.ConsumeWhitespace();
  return stream.AtEnd();
}

// <random-item-args> = random-item( <declaration-value>,
//                                   [ <declaration-value>? ]# )
// https://drafts.csswg.org/css-values-5/#funcdef-random-item
static bool ConsumeRandomItem(CSSParserTokenStream& stream,
                              VariableDataFeatures& features,
                              const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  stream.ConsumeWhitespace();

  // First argument: <random-key> as a <declaration-value>, non-empty. A {}
  // wrapper is allowed per the common free-form argument rules, same as the
  // items below.
  // https://drafts.csswg.org/css-values-5/#component-function-commas
  if (stream.Peek().GetType() == kLeftBraceToken) {
    CSSParserTokenStream::BlockGuard brace_guard(stream);
    stream.ConsumeWhitespace();
    wtf_size_t start_offset = stream.Offset();
    if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                              /*stop_type=*/kEOFToken, features, context) ||
        stream.Offset() == start_offset || !stream.AtEnd()) {
      return false;
    }
  } else {
    wtf_size_t start_offset = stream.Offset();
    if (!ConsumeUnparsedValue(stream, /*restricted_value=*/true,
                              /*stop_type=*/kCommaToken, features, context) ||
        stream.Offset() == start_offset) {
      return false;
    }
  }
  stream.ConsumeWhitespace();
  if (stream.Peek().GetType() != kCommaToken) {
    return false;
  }
  stream.ConsumeIncludingWhitespace();

  // One or more items separated by commas; each item may be empty, and a
  // comma-containing item is grouped with {}.
  // https://drafts.csswg.org/css-values-5/#component-function-commas
  while (true) {
    if (stream.Peek().GetType() == kLeftBraceToken) {
      {
        CSSParserTokenStream::BlockGuard brace_guard(stream);
        stream.ConsumeWhitespace();
        if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                                  /*stop_type=*/kEOFToken, features, context) ||
            !stream.AtEnd()) {
          return false;
        }
      }
      stream.ConsumeWhitespace();
    } else if (!ConsumeUnparsedValue(stream, /*restricted_value=*/true,
                                     /*stop_type=*/kCommaToken, features,
                                     context)) {
      return false;
    }
    if (stream.AtEnd()) {
      return true;
    }
    if (stream.Peek().GetType() != kCommaToken) {
      return false;
    }
    stream.ConsumeIncludingWhitespace();
    if (stream.AtEnd()) {
      // Trailing comma: last item is empty.
      return true;
    }
  }
}

static bool IsCustomFunction(const CSSParserToken& token) {
  return RuntimeEnabledFeatures::CSSFunctionsEnabled() &&
         css_parsing_utils::IsDashedFunctionName(token);
}

// Keep in sync with ConsumeMixinArguments() below.
static bool ConsumeCustomFunction(CSSParserTokenStream& stream,
                                  VariableDataFeatures& features,
                                  const CSSParserContext& context) {
  CSSParserTokenStream::BlockGuard guard(stream);
  stream.ConsumeWhitespace();

  // Consume the arguments.
  while (!stream.AtEnd()) {
    // Commas and "{}" blocks are normally not allowed in argument values
    // (at the top level), unless the whole value is wrapped in a "{}" block.
    //
    // https://drafts.csswg.org/css-values-5/#component-function-commas
    if (stream.Peek().GetType() == kLeftBraceToken) {
      CSSParserTokenStream::BlockGuard brace_guard(stream);
      stream.ConsumeWhitespace();
      if (stream.AtEnd()) {
        // Empty values are not allowed. (The "{}" wrapper is not part
        // of the value.)
        return false;
      }
      if (!ConsumeUnparsedValue(stream, /*restricted_value=*/false,
                                /*stop_type=*/kEOFToken, features, context) ||
          !stream.AtEnd()) {
        return false;
      }
    } else {
      // Arguments that look like custom property declarations are reserved
      // for named arguments.
      //
      // https://github.com/w3c/csswg-drafts/issues/11749
      if (CSSVariableParser::StartsCustomPropertyDeclaration(stream)) {
        return false;
      }
      // Passing restricted_value=true effectively disallows "{}".
      if (!ConsumeUnparsedValue(stream, /*restricted_value=*/true,
                                /*stop_type=*/kCommaToken, features, context)) {
        return false;
      }
    }
    if (stream.Peek().GetType() == kCommaToken) {
      stream.ConsumeIncludingWhitespace();  // kCommaToken
      if (stream.AtEnd() || stream.Peek().GetType() == kCommaToken) {
        // Empty values are not allowed. (ConsumeUnparsedValue returns true
        // in that case.)
        return false;
      }
      continue;
    } else if (stream.AtEnd()) {
      // No further arguments.
      break;
    }
    // Unexpected token, e.g. '!'.
    return false;
  }
  return true;
}

// Keep in sync with ConsumeCustomFunction() above. The only real difference
// between the two is that this one calls ConsumeUnparsedDeclaration() instead
// of ConsumeUnparsedValue(), and stores the result.
bool CSSVariableParser::ConsumeMixinArguments(
    CSSParserTokenStream& stream,
    const CSSParserContext& context,
    HeapVector<Member<CSSVariableData>>& result) {
  bool important_ignored;

  CSSParserTokenStream::BlockGuard guard(stream);
  stream.ConsumeWhitespace();

  // Consume the arguments.
  while (!stream.AtEnd()) {
    // Commas and "{}" blocks are normally not allowed in argument values
    // (at the top level), unless the whole value is wrapped in a "{}" block.
    //
    // https://drafts.csswg.org/css-values-5/#component-function-commas
    if (stream.Peek().GetType() == kLeftBraceToken) {
      CSSParserTokenStream::BlockGuard brace_guard(stream);
      stream.ConsumeWhitespace();
      if (stream.AtEnd()) {
        // Empty values are not allowed. (The "{}" wrapper is not part
        // of the value.)
        return false;
      }
      CSSVariableData* variable_data = ConsumeUnparsedDeclaration(
          stream, /*allow_important_annotation=*/false,
          /*is_animation_tainted=*/false,
          /*must_contain_variable_reference=*/false,
          /*restricted_value=*/false,
          /*comma_ends_declaration=*/false, important_ignored, context);
      if (!variable_data) {
        return false;
      }
      result.push_back(variable_data);
    } else {
      // Arguments that look like custom property declarations are reserved
      // for named arguments.
      //
      // https://github.com/w3c/csswg-drafts/issues/11749
      if (CSSVariableParser::StartsCustomPropertyDeclaration(stream)) {
        return false;
      }
      // Passing restricted_value=true effectively disallows "{}".
      CSSVariableData* variable_data = ConsumeUnparsedDeclaration(
          stream, /*allow_important_annotation=*/false,
          /*is_animation_tainted=*/false,
          /*must_contain_variable_reference=*/false,
          /*restricted_value=*/true,
          /*comma_ends_declaration=*/true, important_ignored, context);
      if (!variable_data) {
        return false;
      }
      result.push_back(variable_data);
    }
    if (stream.Peek().GetType() == kCommaToken) {
      stream.ConsumeIncludingWhitespace();  // kCommaToken
      if (stream.AtEnd() || stream.Peek().GetType() == kCommaToken) {
        // Empty values are not allowed. (ConsumeUnparsedValue returns true
        // in that case.)
        return false;
      }
      continue;
    } else if (stream.AtEnd()) {
      // No further arguments.
      break;
    }
    // Unexpected token, e.g. '!'.
    return false;
  }
  return stream.AtEnd();
}

// Utility function for ConsumeUnparsedDeclaration().
// Checks if a token sequence is a valid <declaration-value> [1],
// with the additional restriction that any var()/env() functions (if present)
// must follow their respective grammars as well.
//
// Parses until it detects some error (such as a stray top-level right-paren;
// if so, returns false) or something that should end a declaration,
// such as a top-level exclamation semicolon (returns true). AtEnd() must
// be checked by the caller even if this returns success, although on
// top-level, it may need to strip !important first.
//
// Called recursively for parsing fallback values.
//
// If this function returns true, then it outputs some additional details about
// the token sequence that can be used to determine if it's valid in a given
// situation, e.g. if "var()" is present (has_references=true), then the
// sequence is valid for any property [2].
//
//
// Braces (i.e. {}) are considered to be "positioned" when they appear
// top-level with non-whitespace tokens to the left or the right.
//
// For example:
//
//   foo {}    =>  Positioned
//   {} foo    =>  Positioned
//   { foo }   =>  Not positioned (the {} covers the whole value).
//   foo [{}]  =>  Not positioned (the {} appears within another block).
//
// Token sequences with "positioned" braces are not valid in standard
// properties (restricted_value=true), even if var()/env() is present
// in the value [3].
//
// [1] https://drafts.csswg.org/css-syntax-3/#typedef-declaration-value
// [2] https://drafts.csswg.org/css-variables/#using-variables
// [3] https://github.com/w3c/csswg-drafts/issues/9317
// If `value_end_offset` is non-null, it receives the offset just past the
// last consumed token that is not whitespace (or is left untouched if there
// is no such token). This lets the caller cut off trailing whitespace and
// comments without having to rescan the text.
static bool ConsumeUnparsedValue(CSSParserTokenStream& stream,
                                 bool restricted_value,
                                 CSSParserTokenType stop_type,
                                 VariableDataFeatures& features,
                                 const CSSParserContext& context,
                                 wtf_size_t* value_end_offset) {
  size_t block_stack_size = 0;

  // https://drafts.csswg.org/css-syntax/#component-value
  size_t top_level_component_values = 0;
  bool has_top_level_brace = false;
  bool error = false;

  while (true) {
    const CSSParserToken& token = stream.Peek();
    if (token.IsEOF()) {
      break;
    }

    features |= CSSVariableData::ExtractFeatures(token);

    // Save this, since we'll change it below.
    const bool at_top_level = block_stack_size == 0;

    // First check if this is a valid substitution function (e.g. var(),
    // then handle the next token accordingly.
    if (token.GetBlockType() == CSSParserToken::kBlockStart) {
      // A block may have both var and env references. They can also be nested
      // and used as fallbacks.
      switch (token.FunctionId()) {
        case CSSValueID::kInvalid:
          // Not a built-in function, but it might be an author-defined
          // CSS function (e.g. --foo()).
          if (!IsCustomFunction(token)) {
            break;
          }
          if (!ConsumeCustomFunction(stream, features, context)) {
            error = true;
          }
          features |= static_cast<VariableDataFeatures>(
              VariableDataFeature::kHasReferences);
          if (value_end_offset) {
            *value_end_offset = stream.Offset();
          }
          continue;
        case CSSValueID::kInherit:
          if (!RuntimeEnabledFeatures::CSSInheritFunctionEnabled()) {
            break;
          }
          [[fallthrough]];
        case CSSValueID::kVar:
          if (!ConsumeVariableReference(stream, features, context)) {
            error = true;
          }
          features |= static_cast<VariableDataFeatures>(
              VariableDataFeature::kHasReferences);
          if (value_end_offset) {
            *value_end_offset = stream.Offset();
          }
          continue;
        case CSSValueID::kEnv:
          if (!ConsumeEnvVariableReference(stream, features, context)) {
            error = true;
          }
          features |= static_cast<VariableDataFeatures>(
              VariableDataFeature::kHasReferences);
          if (value_end_offset) {
            *value_end_offset = stream.Offset();
          }
          continue;
        case CSSValueID::kAttr:
          if (RuntimeEnabledFeatures::CSSArgumentGrammarEnabled()) {
            if (!ConsumeCommonArgumentGrammar(stream, features, context)) {
              error = true;
            }
          } else if (!ConsumeAttributeReference(stream, features, context)) {
            error = true;
          }
          features |= static_cast<VariableDataFeatures>(
              VariableDataFeature::kHasReferences);
          if (value_end_offset) {
            *value_end_offset = stream.Offset();
          }
          continue;
        case CSSValueID::kInternalAutoBase:
          if (context.GetMode() != kUASheetMode) {
            break;
          }
          if (!ConsumeInternalAutoBase(stream, features, context)) {
            error = true;
          }
          features |= static_cast<VariableDataFeatures>(
              VariableDataFeature::kHasReferences);
          if (value_end_offset) {
            *value_end_offset = stream.Offset();
          }
          continue;
        case CSSValueID::kIf:
          if (!ConsumeIf(stream, features, context)) {
            error = true;
          }
          if (!error) {
            context.Count(WebDXFeature::kIf);
          }
          features |= static_cast<VariableDataFeatures>(
              VariableDataFeature::kHasReferences);
          if (value_end_offset) {
            *value_end_offset = stream.Offset();
          }
          continue;
        case CSSValueID::kIdent:
          if (!RuntimeEnabledFeatures::CSSIdentFunctionEnabled()) {
            break;
          }
          if (!ConsumeIdent(stream, features, context)) {
            error = true;
          }
          features |= static_cast<VariableDataFeatures>(
              VariableDataFeature::kHasReferences);
          if (value_end_offset) {
            *value_end_offset = stream.Offset();
          }
          continue;
        case CSSValueID::kRandomItem:
          if (!RuntimeEnabledFeatures::CSSRandomItemFunctionEnabled()) {
            break;
          }
          if (!ConsumeRandomItem(stream, features, context)) {
            error = true;
          }
          features |= static_cast<VariableDataFeatures>(
                          VariableDataFeature::kHasReferences) |
                      static_cast<VariableDataFeatures>(
                          VariableDataFeature::kHasRandomFunctions);
          if (value_end_offset) {
            *value_end_offset = stream.Offset();
          }
          continue;
        default:
          break;
      }
    }

    if (token.GetBlockType() == CSSParserToken::kBlockStart) {
      ++block_stack_size;
    } else if (token.GetBlockType() == CSSParserToken::kBlockEnd) {
      if (block_stack_size == 0) {
        break;
      }
      --block_stack_size;
    } else if (token.GetType() == stop_type && block_stack_size == 0) {
      return !error;
    } else {
      switch (token.GetType()) {
        case kDelimiterToken: {
          if (token.Delimiter() == '!' && block_stack_size == 0) {
            return !error;
          }
          break;
        }
        case kRightParenthesisToken:
        case kRightBraceToken:
        case kRightBracketToken:
        case kBadStringToken:
        case kBadUrlToken:
          error = true;
          break;
        case kSemicolonToken:
          if (block_stack_size == 0) {
            return !error;
          }
          break;
        default:
          break;
      }
    }

    if (error && at_top_level) {
      // We cannot safely exit until we are at the top level; this is a waste,
      // but it's not a big problem since we need to fast-forward through error
      // recovery in nearly all cases anyway (the only exception would be when
      // we retry as a nested rule, but nested rules that look like custom
      // property declarations are illegal and cannot happen in legal CSS).
      return false;
    }

    // Now that we know this token wasn't an end-of-value marker,
    // check whether we are violating the rules for restricted values.
    if (restricted_value && at_top_level) {
      ++top_level_component_values;
      if (token.GetType() == kLeftBraceToken) {
        has_top_level_brace = true;
      }
      if (has_top_level_brace && top_level_component_values > 1) {
        return false;
      }
    }

    const bool is_whitespace = token.GetType() == kWhitespaceToken;
    stream.ConsumeRaw();
    if (value_end_offset && !is_whitespace) {
      *value_end_offset = stream.Offset();
    }
  }

  return !error;
}

CSSVariableData* CSSVariableParser::ConsumeUnparsedDeclaration(
    CSSParserTokenStream& stream,
    bool allow_important_annotation,
    bool is_animation_tainted,
    bool must_contain_variable_reference,
    bool restricted_value,
    bool comma_ends_declaration,
    bool& important,
    const CSSParserContext& context) {
  // ConsumeUnparsedValue() may parse arbitrary CSS properties or selectors via
  // if(supports(...)), which relies on main-thread-only state.
  CHECK(IsMainThread());

  // Consume leading whitespace and comments, as required by the spec.
  stream.ConsumeWhitespace();
  stream.EnsureLookAhead();
  wtf_size_t value_start_offset = stream.LookAheadOffset();

  VariableDataFeatures features =
      static_cast<VariableDataFeatures>(VariableDataFeature::kNone);
  CSSParserTokenType stop_type =
      comma_ends_declaration ? kCommaToken : kEOFToken;
  // Ends just past the last non-whitespace token of the value, so that
  // trailing whitespace and comments are excluded without needing to
  // rescan the text afterwards.
  wtf_size_t value_end_offset = value_start_offset;
  if (!ConsumeUnparsedValue(stream, restricted_value, stop_type, features,
                            context, &value_end_offset)) {
    return nullptr;
  }

  if (must_contain_variable_reference &&
      !(features & static_cast<VariableDataFeatures>(
                       VariableDataFeature::kHasReferences))) {
    return nullptr;
  }

  important = css_parsing_utils::MaybeConsumeImportant(
      stream, allow_important_annotation);
  if (!stream.AtEnd() &&
      !(comma_ends_declaration && stream.Peek().GetType() == kCommaToken)) {
    return nullptr;
  }

  DCHECK_GE(value_end_offset, value_start_offset);
  // The end offset excludes trailing whitespace tokens and comments, but the
  // last real token may itself span whitespace: an unterminated string, url()
  // or block that runs into EOF ("url(foo  ", "var(--y  "), or an identifier
  // ending in an escaped whitespace character ("a\ "). Strip the former (as
  // the text-based stripping we replaced did) but keep escaped whitespace,
  // which is part of the token.
  {
    const StringView value_text = stream.StringRangeAt(
        value_start_offset, value_end_offset - value_start_offset);
    wtf_size_t length = value_text.length();
    // SAFETY: indices are checked against `length` before every access.
    UNSAFE_BUFFERS({
      while (length > 0 && IsHTMLSpace(value_text[length - 1])) {
        // Escaped whitespace, i.e. preceded by an odd number of backslashes?
        wtf_size_t num_backslashes = 0;
        while (num_backslashes + 1 < length &&
               value_text[length - 2 - num_backslashes] == '\\') {
          ++num_backslashes;
        }
        if (num_backslashes % 2 == 1) {
          break;
        }
        --length;
      }
    });
    value_end_offset = value_start_offset + length;
  }
  StringView original_text = stream.StringRangeAt(
      value_start_offset, value_end_offset - value_start_offset);

  if (original_text.length() > CSSVariableData::kMaxVariableBytes) {
    return nullptr;
  }

  // We consumed the leading whitespace before taking `value_start_offset`, and
  // just stripped the trailing one. (The test needs to be after the trailing
  // strip, or we could look at trailing space believing it was leading.)
  DCHECK(original_text.empty() ||
         original_text.Find(IsNotHTMLSpace<UChar>) == 0u);

  return CSSVariableData::Create(original_text, is_animation_tainted, false,
                                 features);
}

CSSUnparsedDeclarationValue* CSSVariableParser::ParseUniversalSyntaxValue(
    StringView text,
    const CSSParserContext& context,
    bool is_animation_tainted) {
  CSSParserTokenStream stream(text);
  stream.EnsureLookAhead();

  bool important;
  if (CSSPropertyParser::ConsumeCSSWideKeyword(
          stream, context, /*allow_important_annotation=*/false, important)) {
    return nullptr;
  }

  CSSVariableData* variable_data =
      CSSVariableParser::ConsumeUnparsedDeclaration(
          stream, /*allow_important_annotation=*/false, is_animation_tainted,
          /*must_contain_variable_reference=*/false,
          /*restricted_value=*/false, /*comma_ends_declaration=*/false,
          important, context);
  if (!variable_data) {
    return nullptr;
  }
  return MakeGarbageCollected<CSSUnparsedDeclarationValue>(variable_data,
                                                           &context);
}

StringView CSSVariableParser::StripTrailingWhitespaceAndComments(
    StringView text) {
  // Comments may (unfortunately!) be unfinished, so we can't rely on
  // looking for */; if there's /* anywhere, we'll need to scan through
  // the string from the start. We do a very quick heuristic first
  // to get rid of the most common cases.
  //
  // TODO(sesse): In the cases where we've tokenized the string before
  // (i.e. not CSSOM, where we just get a string), we know we can't
  // have unfinished comments, so consider piping that knowledge all
  // the way through here.
  const bool may_contain_comments =
      text.Is8Bit() ? std::ranges::contains(text.Span8(), '/')
                    : std::ranges::contains(text.Span16(), '/');
  if (!may_contain_comments) {
    // No comments, so we can strip whitespace only.
    // SAFETY: empty strings short-circuited in &&-expression means that
    // the last character is valid.
    while (!text.empty() &&
           IsHTMLSpace(UNSAFE_BUFFERS(text[text.length() - 1]))) {
      text = StringView(text, 0, text.length() - 1);
    }
    return text;
  }

  wtf_size_t string_len = 0;
  enum {
    kDefault,
    kInSingleQuote,
    kInDoubleQuote,
    kInComment
  } state = kDefault;
  for (wtf_size_t i = 0; i < text.length(); ++i) {
    // SAFETY: `i` checked in loop body.
    UChar ch = UNSAFE_BUFFERS(text[i]);
    if (state == kInComment) {
      // See if we can end this comment.
      // SAFETY: `i + 1` checked in &&-expression before use.
      if (ch == '*' && i + 1 < text.length() &&
          UNSAFE_BUFFERS(text[i + 1]) == '/') {
        ++i;
        state = kDefault;
      }
      continue;
    }
    if (state == kDefault && IsHTMLSpace(ch)) {
      continue;
    }
    if (ch == '\\' && i + 1 < text.length()) {
      // Ignore the next character for purposes of changing states.
      ++i;
      if (state == kDefault) {
        string_len = i + 1;
      }
      continue;
    }

    // See if we must start a comment.
    // SAFETY: `i + 1` checked in &&-expression before use.
    if (state == kDefault && ch == '/' && i + 1 < text.length() &&
        UNSAFE_BUFFERS(text[i + 1]) == '*') {
      ++i;
      state = kInComment;
      continue;
    }

    // A non-space outside a comment, so the string
    // must go at least to here.
    string_len = i + 1;

    // See if we are entering or leaving quotes.
    if (state == kDefault) {
      if (ch == '\'') {
        state = kInSingleQuote;
      } else if (ch == '"') {
        state = kInDoubleQuote;
      }
    } else if (state == kInSingleQuote) {
      if (ch == '\'') {
        state = kDefault;
      }
    } else if (state == kInDoubleQuote) {
      if (ch == '"') {
        state = kDefault;
      }
    }
  }

  return StringView(text, 0, string_len);
}

void CSSVariableParser::CollectDashedFunctions(CSSParserTokenStream& stream,
                                               HashSet<AtomicString>& result) {
  // Look for "--foo(", also within blocks.
  while (!stream.AtEnd()) {
    stream.SkipUntilPeekedTypeIs<kFunctionToken, kLeftParenthesisToken,
                                 kLeftBraceToken, kLeftBracketToken>();
    const CSSParserToken& token = stream.Peek();
    switch (token.GetType()) {
      case kFunctionToken:
        if (css_parsing_utils::IsDashedFunctionName(token)) {
          result.insert(AtomicString(token.Value()));
        }
        [[fallthrough]];
      case kLeftParenthesisToken:
      case kLeftBraceToken:
      case kLeftBracketToken: {
        CSSParserTokenStream::BlockGuard guard(stream);
        CollectDashedFunctions(stream, result);
      }
        continue;
      default:
        DCHECK(stream.AtEnd());
        return;
    }
  }
}

template <CSSParserTokenType... Types>
StringView ConsumeUntilPeekedTypeIs(CSSParserTokenStream& stream) {
  wtf_size_t value_start_offset = stream.LookAheadOffset();
  stream.SkipUntilPeekedTypeIs<Types...>();
  wtf_size_t value_end_offset = stream.LookAheadOffset();
  return stream.StringRangeAt(value_start_offset,
                              value_end_offset - value_start_offset);
}

HeapVector<String> CSSVariableParser::ConsumeFunctionArguments(
    CSSParserTokenStream& stream,
    unsigned max_arguments) {
  HeapVector<String> arguments;

  while (arguments.size() < max_arguments) {
    stream.ConsumeWhitespace();

    if (!stream.AtEnd() &&
        (arguments.empty() || stream.Peek().GetType() == kCommaToken)) {
      if (stream.Peek().GetType() == kCommaToken) {
        stream.ConsumeIncludingWhitespace();
      }
      StringView argument_string;
      // Handle {}-wrapper.
      // https://drafts.csswg.org/css-values-5/#component-function-commas
      if (stream.Peek().GetType() == kLeftBraceToken) {
        CSSParserTokenStream::BlockGuard guard(stream);
        stream.ConsumeWhitespace();
        DCHECK(!stream.AtEnd());
        argument_string = ConsumeUntilPeekedTypeIs<>(stream);
      } else {
        argument_string = ConsumeUntilPeekedTypeIs<kCommaToken>(stream);
      }
      DCHECK(!argument_string.empty());  // Handled parse-time.
      arguments.push_back(argument_string.ToString());
    } else {
      break;
    }
  }

  return arguments;
}

}  // namespace blink
