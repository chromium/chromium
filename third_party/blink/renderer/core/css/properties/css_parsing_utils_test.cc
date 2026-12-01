// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/properties/css_parsing_utils.h"

#include <cmath>
#include <limits>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/css/css_math_function_value.h"
#include "third_party/blink/renderer/core/css/css_progress_value.h"
#include "third_party/blink/renderer/core/css/css_revert_rule_value.h"
#include "third_party/blink/renderer/core/css/css_scroll_value.h"
#include "third_party/blink/renderer/core/css/css_timing_function_value.h"
#include "third_party/blink/renderer/core/css/css_to_length_conversion_data.h"
#include "third_party/blink/renderer/core/css/css_url_pattern_value.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/css_view_value.h"
#include "third_party/blink/renderer/core/css/parser/css_parser.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_context.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_local_context.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_token_stream.h"
#include "third_party/blink/renderer/core/css/parser/css_tokenizer.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {
namespace {

using css_parsing_utils::AtDelimiter;
using css_parsing_utils::AtIdent;
using css_parsing_utils::ConsumeAbsoluteColor;
using css_parsing_utils::ConsumeAngle;
using css_parsing_utils::ConsumeIfDelimiter;
using css_parsing_utils::ConsumeIfIdent;

CSSParserContext* MakeContext(CSSParserMode mode = kHTMLStandardMode) {
  return MakeGarbageCollected<CSSParserContext>(
      mode, SecureContextMode::kInsecureContext);
}

TEST(CSSParsingUtilsTest, BasicShapeUseCount) {
  test::TaskEnvironment task_environment;
  auto dummy_page_holder =
      std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Page::InsertOrdinaryPageForTesting(&dummy_page_holder->GetPage());
  Document& document = dummy_page_holder->GetDocument();
  WebFeature feature = WebFeature::kCSSBasicShape;
  EXPECT_FALSE(document.IsUseCounted(feature));
  document.documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<style>span { shape-outside: circle(); }</style>");
  EXPECT_TRUE(document.IsUseCounted(feature));
}

TEST(CSSParsingUtilsTest, OverflowClipUseCount) {
  test::TaskEnvironment task_environment;
  auto dummy_page_holder =
      std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Page::InsertOrdinaryPageForTesting(&dummy_page_holder->GetPage());
  Document& document = dummy_page_holder->GetDocument();
  WebDXFeature feature = WebDXFeature::kOverflowClip;
  EXPECT_FALSE(document.IsWebDXFeatureCounted(feature));
  document.documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<style>span { overflow: clip; }</style>");
  EXPECT_TRUE(document.IsWebDXFeatureCounted(feature));
}

TEST(CSSParsingUtilsTest, FontFamilyMathUseCount) {
  test::TaskEnvironment task_environment;
  auto dummy_page_holder =
      std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Page::InsertOrdinaryPageForTesting(&dummy_page_holder->GetPage());
  Document& document = dummy_page_holder->GetDocument();
  WebDXFeature feature = WebDXFeature::kFontFamilyMath;
  EXPECT_FALSE(document.IsWebDXFeatureCounted(feature));
  document.documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<style>.equation { font-family: math; }</style>");
  EXPECT_TRUE(document.IsWebDXFeatureCounted(feature));
}

TEST(CSSParsingUtilsTest, ContrastColorUseCount) {
  test::TaskEnvironment task_environment;
  auto dummy_page_holder =
      std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Page::InsertOrdinaryPageForTesting(&dummy_page_holder->GetPage());
  Document& document = dummy_page_holder->GetDocument();
  WebDXFeature feature = WebDXFeature::kContrastColor;
  EXPECT_FALSE(document.IsWebDXFeatureCounted(feature));
  document.documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<style>span { background-color: contrast-color(blue); }</style>");
  EXPECT_TRUE(document.IsWebDXFeatureCounted(feature));
}

TEST(CSSParsingUtilsTest, Revert) {
  EXPECT_TRUE(css_parsing_utils::IsCSSWideKeyword(CSSValueID::kRevert));
  EXPECT_TRUE(css_parsing_utils::IsCSSWideKeyword("revert"));
}

double ConsumeAngleValue(String target) {
  CSSParserTokenStream stream(target);
  // This function only works on calc() expressions that can be resolved at
  // parse time.
  CSSToLengthConversionData conversion_data(/*element=*/nullptr);
  CSSParserLocalContext local_context =
      CSSParserLocalContext::CreateWithoutPropertyForTest();
  return ConsumeAngle(stream, *MakeContext(), local_context, std::nullopt)
      ->ComputeDegrees(conversion_data);
}

TEST(CSSParsingUtilsTest, ConsumeAngles) {
  const double kMaxDegreeValue = 2867080569122160;

  EXPECT_EQ(10.0, ConsumeAngleValue("10deg"));
  EXPECT_EQ(-kMaxDegreeValue, ConsumeAngleValue("-3.40282e+38deg"));
  EXPECT_EQ(kMaxDegreeValue, ConsumeAngleValue("3.40282e+38deg"));

  EXPECT_EQ(kMaxDegreeValue, ConsumeAngleValue("calc(infinity * 1deg)"));
  EXPECT_EQ(-kMaxDegreeValue, ConsumeAngleValue("calc(-infinity * 1deg)"));
  EXPECT_EQ(0, ConsumeAngleValue("calc(NaN * 1deg)"));
}

TEST(CSSParsingUtilsTest, AtIdent) {
  String text = "foo,bar,10px";
  CSSParserTokenStream stream(text);
  EXPECT_FALSE(AtIdent(stream.Peek(), "bar"));  // foo
  stream.Consume();
  EXPECT_FALSE(AtIdent(stream.Peek(), "bar"));  // ,
  stream.Consume();
  EXPECT_TRUE(AtIdent(stream.Peek(), "bar"));  // bar
  stream.Consume();
  EXPECT_FALSE(AtIdent(stream.Peek(), "bar"));  // ,
  stream.Consume();
  EXPECT_FALSE(AtIdent(stream.Peek(), "bar"));  // 10px
  stream.Consume();
  EXPECT_FALSE(AtIdent(stream.Peek(), "bar"));  // EOF
  stream.Consume();
}

TEST(CSSParsingUtilsTest, ConsumeIfIdent) {
  String text = "foo,bar,10px";
  CSSParserTokenStream stream(text);
  EXPECT_TRUE(AtIdent(stream.Peek(), "foo"));
  EXPECT_FALSE(ConsumeIfIdent(stream, "bar"));
  EXPECT_TRUE(AtIdent(stream.Peek(), "foo"));
  EXPECT_TRUE(ConsumeIfIdent(stream, "foo"));
  EXPECT_EQ(kCommaToken, stream.Peek().GetType());
}

TEST(CSSParsingUtilsTest, AtDelimiter) {
  String text = "foo,<,10px";
  CSSParserTokenStream stream(text);
  EXPECT_FALSE(AtDelimiter(stream.Peek(), '<'));  // foo
  stream.Consume();
  EXPECT_FALSE(AtDelimiter(stream.Peek(), '<'));  // ,
  stream.Consume();
  EXPECT_TRUE(AtDelimiter(stream.Peek(), '<'));  // <
  stream.Consume();
  EXPECT_FALSE(AtDelimiter(stream.Peek(), '<'));  // ,
  stream.Consume();
  EXPECT_FALSE(AtDelimiter(stream.Peek(), '<'));  // 10px
  stream.Consume();
  EXPECT_FALSE(AtDelimiter(stream.Peek(), '<'));  // EOF
  stream.Consume();
}

TEST(CSSParsingUtilsTest, ConsumeIfDelimiter) {
  String text = "<,=,10px";
  CSSParserTokenStream stream(text);
  EXPECT_TRUE(AtDelimiter(stream.Peek(), '<'));
  EXPECT_FALSE(ConsumeIfDelimiter(stream, '='));
  EXPECT_TRUE(AtDelimiter(stream.Peek(), '<'));
  EXPECT_TRUE(ConsumeIfDelimiter(stream, '<'));
  EXPECT_EQ(kCommaToken, stream.Peek().GetType());
}

TEST(CSSParsingUtilsTest, ConsumeAnyValue_Stream) {
  struct {
    // The input string to parse as <any-value>.
    const char* input;
    // The serialization of the tokens remaining in the stream.
    const char* remainder;
  } tests[] = {
      {"1", ""},
      {"1px", ""},
      {"1px ", ""},
      {"ident", ""},
      {"(([ident]))", ""},
      {" ( ( 1 ) ) ", ""},
      {"rgb(1, 2, 3)", ""},
      {"rgb(1, 2, 3", ""},
      {"!!!;;;", ""},
      {"asdf)", ")"},
      {")asdf", ")asdf"},
      {"(ab)cd) e", ") e"},
      {"(as]df) e", "(as]df) e"},
      {"(a b [ c { d ) e } f ] g h) i", "(a b [ c { d ) e } f ] g h) i"},
      {"a url(() b", "url(() b"},
  };

  for (const auto& test : tests) {
    String input(test.input);
    SCOPED_TRACE(input);
    CSSParserTokenStream stream(input);
    css_parsing_utils::ConsumeAnyValue(stream);
    EXPECT_EQ(String(test.remainder), stream.RemainingText().ToString());
  }
}

TEST(CSSParsingUtilsTest, DashedIdent) {
  struct Expectations {
    String css_text;
    bool is_dashed_indent;
  } expectations[] = {
      {"--grogu", true}, {"--1234", true}, {"--\U0001F37A", true},
      {"--", true},      {"-", false},     {"blue", false},
      {"body", false},   {"0", false},     {"#FFAA00", false},
  };
  for (auto& expectation : expectations) {
    CSSParserTokenStream stream(expectation.css_text);
    EXPECT_EQ(css_parsing_utils::IsDashedIdent(stream.Peek()),
              expectation.is_dashed_indent);
  }
}

TEST(CSSParsingUtilsTest, ConsumeAbsoluteColor) {
  auto ConsumeColorForTest = [](String css_text) {
    CSSParserTokenStream stream(css_text);
    CSSParserContext* context = MakeContext();
    CSSParserLocalContext local_context =
        CSSParserLocalContext::CreateWithoutPropertyForTest();
    return ConsumeColor(stream, *context, local_context,
                        css_parsing_utils::ColorParserContext());
  };
  auto ConsumeAbsoluteColorForTest = [](String css_text) {
    CSSParserTokenStream stream(css_text);
    CSSParserContext* context = MakeContext();
    CSSParserLocalContext local_context =
        CSSParserLocalContext::CreateWithoutPropertyForTest();
    return ConsumeAbsoluteColor(stream, *context, local_context);
  };

  struct {
    STACK_ALLOCATED();

   public:
    String css_text;
    CSSIdentifierValue* consume_color_expectation;
    CSSIdentifierValue* consume_absolute_color_expectation;
  } expectations[]{
      {"Canvas", CSSIdentifierValue::Create(CSSValueID::kCanvas), nullptr},
      {"HighlightText", CSSIdentifierValue::Create(CSSValueID::kHighlighttext),
       nullptr},
      {"GrayText", CSSIdentifierValue::Create(CSSValueID::kGraytext), nullptr},
      {"blue", CSSIdentifierValue::Create(CSSValueID::kBlue),
       CSSIdentifierValue::Create(CSSValueID::kBlue)},
      // Deprecated system colors are not allowed either.
      {"ActiveBorder", CSSIdentifierValue::Create(CSSValueID::kActiveborder),
       nullptr},
      {"WindowText", CSSIdentifierValue::Create(CSSValueID::kWindowtext),
       nullptr},
      {"currentcolor", CSSIdentifierValue::Create(CSSValueID::kCurrentcolor),
       nullptr},
  };
  for (auto& expectation : expectations) {
    EXPECT_EQ(ConsumeColorForTest(expectation.css_text),
              expectation.consume_color_expectation);
    EXPECT_EQ(ConsumeAbsoluteColorForTest(expectation.css_text),
              expectation.consume_absolute_color_expectation);
  }
}

TEST(CSSParsingUtilsTest, InternalColorsOnlyAllowedInUaMode) {
  auto ConsumeColorForTest = [](String css_text, CSSParserMode mode) {
    CSSParserTokenStream stream(css_text);
    CSSParserLocalContext local_context =
        CSSParserLocalContext::CreateWithoutPropertyForTest();
    return css_parsing_utils::ConsumeColor(stream, *MakeContext(mode),
                                           local_context);
  };

  struct {
    STACK_ALLOCATED();

   public:
    String css_text;
    CSSIdentifierValue* ua_expectation;
    CSSIdentifierValue* other_expectation;
  } expectations[]{
      {"blue", CSSIdentifierValue::Create(CSSValueID::kBlue),
       CSSIdentifierValue::Create(CSSValueID::kBlue)},
      {"-internal-spelling-error-color",
       CSSIdentifierValue::Create(CSSValueID::kInternalSpellingErrorColor),
       nullptr},
      {"-internal-grammar-error-color",
       CSSIdentifierValue::Create(CSSValueID::kInternalGrammarErrorColor),
       nullptr},
      {"-internal-search-color",
       CSSIdentifierValue::Create(CSSValueID::kInternalSearchColor), nullptr},
      {"-internal-search-text-color",
       CSSIdentifierValue::Create(CSSValueID::kInternalSearchTextColor),
       nullptr},
      {"-internal-current-search-color",
       CSSIdentifierValue::Create(CSSValueID::kInternalCurrentSearchColor),
       nullptr},
      {"-internal-current-search-text-color",
       CSSIdentifierValue::Create(CSSValueID::kInternalCurrentSearchTextColor),
       nullptr},
  };
  for (auto& expectation : expectations) {
    EXPECT_EQ(ConsumeColorForTest(expectation.css_text, kHTMLStandardMode),
              expectation.other_expectation);
    EXPECT_EQ(ConsumeColorForTest(expectation.css_text, kHTMLQuirksMode),
              expectation.other_expectation);
    EXPECT_EQ(ConsumeColorForTest(expectation.css_text, kUASheetMode),
              expectation.ua_expectation);
  }
}

// Verify that the state of CSSParserTokenStream is preserved
// for failing <color> values.
TEST(CSSParsingUtilsTest, ConsumeColorRangePreservation) {
  const char* tests[] = {
      "color-mix(42deg)",
      "color-mix(in srgb, red,)",
      "color-mix(red, blue, 42deg)",
      "contrast-color(42deg)",
  };
  for (const char*& test : tests) {
    String input(test);
    SCOPED_TRACE(input);
    CSSParserTokenStream stream(input);
    CSSParserLocalContext local_context =
        CSSParserLocalContext::CreateWithoutPropertyForTest();
    EXPECT_EQ(nullptr, css_parsing_utils::ConsumeColor(stream, *MakeContext(),
                                                       local_context));
    EXPECT_EQ(test, stream.RemainingText());
  }
}

TEST(CSSParsingUtilsTest, InternalPositionTryFallbacksInUAMode) {
  auto ConsumePositionTryFallbackForTest = [](String css_text,
                                              CSSParserMode mode) {
    CSSParserTokenStream stream(css_text);
    CSSParserLocalContext local_context =
        CSSParserLocalContext::CreateWithoutPropertyForTest();
    return css_parsing_utils::ConsumeSinglePositionTryFallback(
        stream, *MakeContext(mode), local_context);
  };

  struct {
    STACK_ALLOCATED();

   public:
    String css_text;
    bool allow_ua;
    bool allow_other;
  } expectations[]{
      {.css_text = "--foo", .allow_ua = true, .allow_other = true},
      {.css_text = "-foo", .allow_ua = false, .allow_other = false},
      {.css_text = "-internal-foo", .allow_ua = true, .allow_other = false},
  };
  for (auto& expectation : expectations) {
    EXPECT_EQ(ConsumePositionTryFallbackForTest(expectation.css_text,
                                                kHTMLStandardMode) != nullptr,
              expectation.allow_other);
    EXPECT_EQ(ConsumePositionTryFallbackForTest(expectation.css_text,
                                                kHTMLQuirksMode) != nullptr,
              expectation.allow_other);
    EXPECT_EQ(ConsumePositionTryFallbackForTest(expectation.css_text,
                                                kUASheetMode) != nullptr,
              expectation.allow_ua);
  }
}

// crbug.com/364340016
TEST(CSSParsingUtilsTest, ConsumePositionTryFallbacksInUAMode) {
  String css_text = "block-start span-inline-end";
  CSSParserTokenStream stream(css_text);
  CSSParserLocalContext local_context =
      CSSParserLocalContext::CreateWithoutPropertyForTest();
  CSSValue* value = css_parsing_utils::ConsumePositionTryFallbacks(
      stream, *MakeContext(kUASheetMode), local_context);
  ASSERT_TRUE(value);
  EXPECT_EQ("block-start span-inline-end", value->CssText());
}

namespace {

cssvalue::CSSProgressValue* MakeProgressTypeValue(
    const CSSValue& progress,
    const CSSValue* easing_function = nullptr) {
  return MakeGarbageCollected<cssvalue::CSSProgressValue>(progress,
                                                          easing_function);
}

}  // namespace

TEST(CSSParsingUtilsTest, ConsumeProgressType) {
  CSSValue* number_0_3 = MakeGarbageCollected<CSSNumericLiteralValue>(
      0.3, CSSPrimitiveValue::UnitType::kNumber);
  CSSValue* function_number_0_3 =
      CSSMathFunctionValue::Create(CSSMathExpressionNumericLiteral::Create(
          0.3, CSSPrimitiveValue::UnitType::kNumber));
  CSSValue* linear =
      MakeGarbageCollected<CSSIdentifierValue>(CSSValueID::kLinear);
  CSSValue* view =
      MakeGarbageCollected<cssvalue::CSSViewValue>(nullptr, nullptr);
  CSSValue* scroll =
      MakeGarbageCollected<cssvalue::CSSScrollValue>(nullptr, nullptr);
  CSSValue* custom_ident =
      MakeGarbageCollected<CSSCustomIdentValue>(AtomicString("--test"));
  struct {
    STACK_ALLOCATED();

   public:
    String input;
    CSSValue* output;
  } expectations[]{
      /* number and percent */
      {"30%", MakeProgressTypeValue(*number_0_3)},
      {"calc(30%)", nullptr},
      {"0.3", MakeProgressTypeValue(*number_0_3)},
      {"calc(0.3)", MakeProgressTypeValue(*function_number_0_3)},
      {"30% by linear", MakeProgressTypeValue(*number_0_3, linear)},
      {"calc(30% by linear)", nullptr},
      {"0.3 by linear", MakeProgressTypeValue(*number_0_3, linear)},
      {"calc(0.3) by linear",
       MakeProgressTypeValue(*function_number_0_3, linear)},
      /* animation timeline */
      {"auto", nullptr},
      {"auto by linear", nullptr},
      {"none by linear", nullptr},
      {"none by linear", nullptr},
      {"scroll()", MakeProgressTypeValue(*scroll)},
      {"scroll() by linear", MakeProgressTypeValue(*scroll, linear)},
      {"view()", MakeProgressTypeValue(*view)},
      {"view() by linear", MakeProgressTypeValue(*view, linear)},
      {"--test", MakeProgressTypeValue(*custom_ident)},
      {"--test by linear", MakeProgressTypeValue(*custom_ident, linear)},
      /* rejected cases */
      {"calc(30 * 1%)", nullptr},
      {"30px", nullptr},
      {"test", nullptr},
  };
  for (auto& expectation : expectations) {
    CSSParserTokenStream stream(expectation.input);
    CSSParserLocalContext local_context =
        CSSParserLocalContext::CreateWithoutPropertyForTest();
    CSSValue* progress = css_parsing_utils::ConsumeProgressType(
        stream, *MakeContext(), local_context);
    if (!expectation.output) {
      EXPECT_FALSE(progress);
    } else {
      EXPECT_TRUE(*progress == *expectation.output);
    }
  }
}


TEST(CSSParsingUtilsTest, ConsumeRevertRuleUnderFlags) {
  test::TaskEnvironment task_environment;

  // Disabled feature, kHTMLStandardMode.
  {
    ScopedCSSRevertRuleForTest scoped_feature(false);
    const CSSParserContext* context = MakeContext(kHTMLStandardMode);
    String text = "revert-rule";
    CSSParserTokenStream stream(text);
    EXPECT_FALSE(css_parsing_utils::ConsumeCSSWideKeyword(stream, *context));
  }

  // Disabled feature, kUASheetMode.
  {
    ScopedCSSRevertRuleForTest scoped_feature(false);
    const CSSParserContext* context = MakeContext(kUASheetMode);
    String text = "revert-rule";
    CSSParserTokenStream stream(text);
    EXPECT_TRUE(IsA<cssvalue::CSSRevertRuleValue>(
        css_parsing_utils::ConsumeCSSWideKeyword(stream, *context)));
  }

  // Enabled feature, kHTMLStandardMode.
  {
    ScopedCSSRevertRuleForTest scoped_feature(true);
    const CSSParserContext* context = MakeContext(kHTMLStandardMode);
    String text = "revert-rule";
    CSSParserTokenStream stream(text);
    EXPECT_TRUE(IsA<cssvalue::CSSRevertRuleValue>(
        css_parsing_utils::ConsumeCSSWideKeyword(stream, *context)));
  }

  // Enabled feature, kUASheetMode.
  {
    ScopedCSSRevertRuleForTest scoped_feature(true);
    const CSSParserContext* context = MakeContext(kUASheetMode);
    String text = "revert-rule";
    CSSParserTokenStream stream(text);
    EXPECT_TRUE(IsA<cssvalue::CSSRevertRuleValue>(
        css_parsing_utils::ConsumeCSSWideKeyword(stream, *context)));
  }
}

TEST(CSSParsingUtilsTest, ConsumeUrlPattern) {
  using css_parsing_utils::ConsumeUrlPattern;

  const CSSParserContext* context = MakeContext(kHTMLStandardMode);

  // Basic valid case.
  {
    String text = "url-pattern(\"foo\")";
    CSSParserTokenStream stream(text);
    CSSURLPatternValue* value = ConsumeUrlPattern(stream, *context);
    ASSERT_TRUE(value);
    EXPECT_EQ("url-pattern(\"foo\")", value->CssText());
    EXPECT_TRUE(stream.AtEnd());
  }

  // Whitespace around argument.
  {
    String text = "url-pattern( \"foo\" )";
    CSSParserTokenStream stream(text);
    CSSURLPatternValue* value = ConsumeUrlPattern(stream, *context);
    ASSERT_TRUE(value);
    EXPECT_EQ("url-pattern(\"foo\")", value->CssText());
    EXPECT_TRUE(stream.AtEnd());
  }

  // Clean up whitespace after block.
  {
    String text = "url-pattern(\"foo\")   ";
    CSSParserTokenStream stream(text);
    CSSURLPatternValue* value = ConsumeUrlPattern(stream, *context);
    ASSERT_TRUE(value);
    EXPECT_EQ("url-pattern(\"foo\")", value->CssText());
    EXPECT_TRUE(stream.AtEnd());
  }

  // Invalid cases:

  {
    String text = "url-pattern()";
    CSSParserTokenStream stream(text);
    EXPECT_FALSE(ConsumeUrlPattern(stream, *context));
  }

  {
    String text = "url-pattern(0)";  // As seen in crbug.com/485056787.
    CSSParserTokenStream stream(text);
    EXPECT_FALSE(ConsumeUrlPattern(stream, *context));
  }

  {
    String text = "url-pattern(ident)";
    CSSParserTokenStream stream(text);
    EXPECT_FALSE(ConsumeUrlPattern(stream, *context));
  }

  {
    String text = "url-pattern(!)";
    CSSParserTokenStream stream(text);
    EXPECT_FALSE(ConsumeUrlPattern(stream, *context));
  }

  {
    String text = "url-pattern(ident())";
    CSSParserTokenStream stream(text);
    EXPECT_FALSE(ConsumeUrlPattern(stream, *context));
  }

  {
    String text = "url-pattern(\"foo\" junk)";
    CSSParserTokenStream stream(text);
    EXPECT_FALSE(ConsumeUrlPattern(stream, *context));
    // On failure, ConsumeUrlPattern should return the stream
    // in its origin state:
    EXPECT_EQ(CSSValueID::kUrlPattern, stream.Peek().FunctionId());
  }
}

TEST(CSSParsingUtilsTest, ConsumeAnimationTimingFunctionClampsExtremeValues) {
  test::TaskEnvironment task_environment;
  constexpr double kFloatMax = std::numeric_limits<float>::max();
  auto* context = MakeContext();
  auto parse_timing_function = [&](const String& text) -> const CSSValue* {
    const CSSValue* parsed = CSSParser::ParseSingleValue(
        CSSPropertyID::kAnimationTimingFunction, text, context);
    const auto* list = DynamicTo<CSSValueList>(parsed);
    return (list && list->length() == 1u) ? &list->Item(0) : nullptr;
  };

  // Omitted stop inputs interpolated between extreme percentages must remain
  // finite and monotonically non-decreasing.
  {
    const CSSValue* value = parse_timing_function(
        "linear(0 calc(-infinity * 1%), 0.25, 0.75, 1 calc(infinity * 1%))");
    ASSERT_TRUE(value);
    const auto& linear = To<cssvalue::CSSLinearTimingFunctionValue>(*value);
    ASSERT_EQ(linear.Points().size(), 4u);
    EXPECT_EQ(linear.Points()[0].input, -kFloatMax);
    EXPECT_EQ(linear.Points()[3].input, kFloatMax);
    for (wtf_size_t i = 0; i < linear.Points().size(); ++i) {
      EXPECT_TRUE(std::isfinite(linear.Points()[i].input));
      EXPECT_TRUE(std::isfinite(linear.Points()[i].output));
      if (i > 0) {
        EXPECT_LE(linear.Points()[i - 1].input, linear.Points()[i].input);
      }
    }
  }

  // Output values from calc(±infinity) are clamped to float range.
  {
    const CSSValue* value = parse_timing_function(
        "linear(calc(-infinity), calc(infinity) 1%, 0.5 50%, 1)");
    ASSERT_TRUE(value);
    const auto& linear = To<cssvalue::CSSLinearTimingFunctionValue>(*value);
    ASSERT_EQ(linear.Points().size(), 4u);
    EXPECT_EQ(linear.Points()[0].output, -kFloatMax);
    EXPECT_EQ(linear.Points()[1].output, kFloatMax);
  }

  // cubic-bezier() y-coordinates from calc(±infinity) are clamped to float
  // range.
  {
    const CSSValue* value = parse_timing_function(
        "cubic-bezier(0, calc(-infinity), 1, calc(infinity))");
    ASSERT_TRUE(value);
    const auto& cubic = To<cssvalue::CSSCubicBezierTimingFunctionValue>(*value);
    EXPECT_EQ(cubic.Y1(), -kFloatMax);
    EXPECT_EQ(cubic.Y2(), kFloatMax);
  }
}

}  // namespace
}  // namespace blink
