/*
 * Copyright (C) 2004, 2005, 2008 Nikolas Zimmermann <zimmermann@kde.org>
 * Copyright (C) 2004, 2005, 2006 Rob Buis <buis@kde.org>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "third_party/blink/renderer/core/svg/svg_string_list.h"

#include "base/compiler_specific.h"
#include "base/notreached.h"
#include "third_party/blink/renderer/core/svg/svg_parser_utilities.h"
#include "third_party/blink/renderer/platform/wtf/text/character_visitor.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

SVGStringListBase::~SVGStringListBase() = default;

void SVGStringListBase::Clear() {
  values_.clear();
}

void SVGStringListBase::Insert(uint32_t index, const String& new_item) {
  values_.insert(index, new_item);
}

void SVGStringListBase::Remove(uint32_t index) {
  values_.EraseAt(index);
}

void SVGStringListBase::Append(const String& new_item) {
  values_.push_back(new_item);
}

void SVGStringListBase::Replace(uint32_t index, const String& new_item) {
  values_[index] = new_item;
}

void SVGStringListBase::ParseCommaSeparated(const StringView& data) {
  Vector<StringView> tokens = data.Split(',');
  for (const StringView& token : tokens) {
    values_.emplace_back(StripLeadingAndTrailingHtmlSpaces(token).ToString());
  }
}

void SVGStringListBase::ParseSpaceSeparated(const StringView& data) {
  VisitCharacters(data, [&](auto chars) {
    size_t position = 0;
    while (SkipOptionalSVGSpaces(chars, position)) {
      auto token = TokenUntilSvgSpaceOrDelimiter(chars, position, ' ');
      position += token.size();
      values_.emplace_back(token);
    }
  });
}

SVGParsingError SVGStringListBase::SetValueAsStringWithDelimiter(
    const String& data,
    char list_delimiter) {
  values_.clear();

  if (!data) {
    return SVGParseStatus::kNoError;
  }
  switch (list_delimiter) {
    case ',':
      ParseCommaSeparated(data);
      break;
    case ' ':
      ParseSpaceSeparated(data);
      break;
    default:
      NOTREACHED();
  }
  return SVGParseStatus::kNoError;
}

String SVGStringListBase::ValueAsStringWithDelimiter(
    char list_delimiter) const {
  if (values_.empty())
    return String();

  StringBuilder builder;
  builder.AppendRange(values_,
                      StringView(base::byte_span_from_ref(list_delimiter)));
  return builder.ReleaseString();
}

bool SVGStringListBase::Add(const SVGPropertyBase* other,
                            const SVGElement* context_element) {
  // SVGStringList is never animated.
  NOTREACHED();
}

void SVGStringListBase::CalculateAnimatedValue(
    const SMILAnimationEffectParameters&,
    float,
    wtf_size_t,
    const SVGPropertyBase*,
    const SVGPropertyBase*,
    const SVGPropertyBase*,
    const SVGElement*) {
  // SVGStringList is never animated.
  NOTREACHED();
}

float SVGStringListBase::CalculateDistance(const SVGPropertyBase*,
                                           const SVGElement*) const {
  // SVGStringList is never animated.
  NOTREACHED();
}

}  // namespace blink
