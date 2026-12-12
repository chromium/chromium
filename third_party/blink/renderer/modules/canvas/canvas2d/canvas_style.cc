/*
 * Copyright (C) 2006, 2008 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2010 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2007 Alp Toker <alp@atoker.com>
 * Copyright (C) 2008 Eric Seidel <eric@webkit.org>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_style.h"

#include "base/notreached.h"
#include "cc/paint/paint_flags.h"
#include "third_party/blink/public/mojom/frame/color_scheme.mojom-blink.h"
#include "third_party/blink/renderer/core/css/css_alpha_color_value.h"
#include "third_party/blink/renderer/core/css/css_color_mix_value.h"
#include "third_party/blink/renderer/core/css/css_contrast_color_value.h"
#include "third_party/blink/renderer/core/css/css_identifier_value.h"
#include "third_party/blink/renderer/core/css/css_light_dark_value_pair.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css/css_relative_color_value.h"
#include "third_party/blink/renderer/core/css/parser/css_parser.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_context.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_token_stream.h"
#include "third_party/blink/renderer/core/css/parser/css_property_parser.h"
#include "third_party/blink/renderer/core/css/properties/css_parsing_utils.h"
#include "third_party/blink/renderer/core/css/resolver/style_builder_converter.h"
#include "third_party/blink/renderer/core/css/style_color.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/text_link_colors.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_gradient.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_pattern.h"
#include "third_party/blink/renderer/platform/graphics/gradient.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/graphics/pattern.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkMatrix.h"

namespace blink {

namespace {

// Canvas must see keywords in inactive branches. Pending style changes can
// select a different branch before the color is resolved for assignment.
bool ContainsAccentColor(const CSSValue& value) {
  if (const auto* identifier = DynamicTo<CSSIdentifierValue>(value)) {
    return identifier->GetValueID() == CSSValueID::kAccentcolor ||
           identifier->GetValueID() == CSSValueID::kAccentcolortext;
  }
  if (const auto* pair = DynamicTo<CSSLightDarkValuePair>(value)) {
    return ContainsAccentColor(pair->First()) ||
           ContainsAccentColor(pair->Second());
  }
  if (const auto* mix = DynamicTo<cssvalue::CSSColorMixValue>(value)) {
    for (const auto& item : mix->Items()) {
      if (ContainsAccentColor(*item.color)) {
        return true;
      }
    }
    return false;
  }
  if (const auto* relative =
          DynamicTo<cssvalue::CSSRelativeColorValue>(value)) {
    return ContainsAccentColor(relative->OriginColor());
  }
  if (const auto* contrast =
          DynamicTo<cssvalue::CSSContrastColorValue>(value)) {
    return ContainsAccentColor(contrast->Color());
  }
  if (const auto* alpha = DynamicTo<cssvalue::CSSAlphaColorValue>(value)) {
    return ContainsAccentColor(alpha->OriginColor());
  }
  return false;
}

}  // namespace

static ColorParseResult ParseColor(Color& parsed_color,
                                   const String& color_string,
                                   const ColorThemeInfo& theme_info,
                                   bool has_style_context) {
  if (EqualIgnoringAsciiCase(color_string, "currentcolor")) {
    return ColorParseResult::kCurrentColor;
  }
  if (CSSParser::ParseColor(parsed_color, color_string)) {
    return ColorParseResult::kColor;
  }
  if (CSSParser::ParseSystemColor(parsed_color, color_string, theme_info)) {
    const CSSValueID keyword = CssValueKeywordID(color_string);
    if (keyword == CSSValueID::kAccentcolor ||
        keyword == CSSValueID::kAccentcolortext) {
      return ColorParseResult::kAccentColor;
    }
    return ColorParseResult::kColor;
  }
  CSSParserTokenStream stream(color_string);
  CSSParserLocalContext local_context =
      CSSParserLocalContext::CreateWithoutPropertyForCanvas();
  const CSSValue* parsed_value =
      css_parsing_utils::ConsumeColorWithoutElementAndPropertyContext(
          stream, *StrictCSSParserContext(SecureContextMode::kInsecureContext),
          local_context);
  if (parsed_value && !has_style_context &&
      !parsed_value->IsComputationallyIndependent()) {
    return ColorParseResult::kParseFailed;
  }
  if (parsed_value && stream.AtEnd() && parsed_value->IsColorFunctionValue()) {
    static const TextLinkColors kDefaultTextLinkColors{};
    // TODO(40946458): Don't use default length resolver here!
    const ResolveColorValueContext context{
        .length_resolver = CSSToLengthConversionData(/*element=*/nullptr),
        .text_link_colors = kDefaultTextLinkColors,
        .theme_info = theme_info};
    const StyleColor style_color = ResolveColorValue(*parsed_value, context);
    parsed_color = style_color.Resolve(Color::kBlack, theme_info.color_scheme);
    return ContainsAccentColor(*parsed_value)
               ? ColorParseResult::kAccentColor
               : ColorParseResult::kColorFunction;
  }
  return ColorParseResult::kParseFailed;
}

ColorParseResult ParseCanvasColorString(const String& color_string,
                                        Color& parsed_color,
                                        const ColorThemeInfo& theme_info,
                                        bool has_style_context) {
  return ParseColor(parsed_color,
                    color_string.StripWhiteSpace(IsHTMLSpace<UChar>),
                    theme_info, has_style_context);
}

bool ParseCanvasColorString(const String& color_string, Color& parsed_color) {
  const ColorParseResult parse_result =
      ParseCanvasColorString(color_string, parsed_color, ColorThemeInfo{},
                             /*has_style_context=*/false);
  switch (parse_result) {
    case ColorParseResult::kColor:
    case ColorParseResult::kColorFunction:
    case ColorParseResult::kAccentColor:
      return true;
    case ColorParseResult::kCurrentColor:
      parsed_color = Color::kBlack;
      return true;
    case ColorParseResult::kParseFailed:
      return false;
  }
}

void CanvasStyle::ApplyToFlags(cc::PaintFlags& flags,
                               float global_alpha) const {
  switch (type_) {
    case kColor:
      ApplyColorToFlags(flags, global_alpha);
      break;
    case kGradient:
      GetCanvasGradient()->GetGradient()->ApplyToFlags(flags, SkMatrix::I(),
                                                       ImageDrawOptions());
      flags.setColor(SkColor4f(0.0f, 0.0f, 0.0f, global_alpha));
      break;
    case kImagePattern:
      GetCanvasPattern()->GetPattern()->ApplyToFlags(
          flags, GetCanvasPattern()->GetTransform().ToSkMatrix());
      flags.setColor(SkColor4f(0.0f, 0.0f, 0.0f, global_alpha));
      break;
    default:
      NOTREACHED();
  }
}

void CanvasStyle::Trace(Visitor* visitor) const {
  visitor->Trace(gradient_);
  visitor->Trace(pattern_);
}

}  // namespace blink
