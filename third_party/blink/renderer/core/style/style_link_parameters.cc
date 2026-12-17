// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/style/style_link_parameters.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/memory/values_equivalent.h"
#include "third_party/blink/renderer/core/css/css_param_value.h"
#include "third_party/blink/renderer/core/css/css_unparsed_declaration_value.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/css_variable_data.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_color.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/link_parameter_list.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"

namespace blink {

namespace {

class UntypedParameter final : public StyleLinkParameters::Parameter {
 public:
  UntypedParameter(const AtomicString& name, CSSVariableData* value)
      : Parameter(Type::kUntyped, name, value) {
    CHECK(value);
  }

 private:
  CSSVariableData* ResolveValue(const Color&,
                                mojom::blink::ColorScheme) const override {
    return SpecifiedValue();
  }
};

class ColorParameter final : public StyleLinkParameters::Parameter {
 public:
  ColorParameter(const AtomicString& name,
                 const StyleColor& color,
                 CSSVariableData* specified_value)
      : Parameter(Type::kColor, name, specified_value), color_(color) {}

  void Trace(Visitor* visitor) const override {
    visitor->Trace(color_);
    Parameter::Trace(visitor);
  }

 private:
  bool DependsOnCurrentColor() const override {
    return color_.DependsOnCurrentColor();
  }

  CSSVariableData* ResolveValue(
      const Color& current_color,
      mojom::blink::ColorScheme color_scheme) const override {
    const Color color = color_.Resolve(current_color, color_scheme);
    // Only attr() tainting propagates to linked resources.
    // https://drafts.csswg.org/css-link-params/#tainting
    const bool is_attr_tainted =
        SpecifiedValue() && SpecifiedValue()->IsAttrTainted();
    return CSSVariableData::Create(
        color.SerializeAsCSSColor(),
        /*is_animation_tainted=*/false, is_attr_tainted,
        static_cast<VariableDataFeatures>(VariableDataFeature::kNone));
  }

  bool IsEqualAssumingSameType(const Parameter& other) const override {
    return color_ == static_cast<const ColorParameter&>(other).color_;
  }

  const StyleColor color_;
};

class IgnoredParameter final : public StyleLinkParameters::Parameter {
 public:
  IgnoredParameter(const AtomicString& name, CSSVariableData* value)
      : Parameter(Type::kIgnored, name, value) {
    CHECK(value);
  }

 private:
  CSSVariableData* ResolveValue(const Color&,
                                mojom::blink::ColorScheme) const override {
    return nullptr;
  }
};

}  // namespace

struct StyleLinkParameters::CachedLinkParameterList final
    : public GarbageCollected<CachedLinkParameterList> {
  CachedLinkParameterList(const LinkParameterList& parameters,
                          const Color& current_color)
      : parameters(&parameters), current_color(current_color) {}

  void Trace(Visitor* visitor) const { visitor->Trace(parameters); }

  const Member<const LinkParameterList> parameters;
  // A StyleLinkParameters object can be reused across ComputedStyles with
  // different `color` values. For currentcolor-dependent lists, `Resolve()`
  // only reuses these cached `parameters` when the incoming style has the same
  // color.
  const Color current_color;
};

bool StyleLinkParameters::Parameter::operator==(const Parameter& other) const {
  if (type_ != other.type_ || name_ != other.name_ ||
      !base::ValuesEquivalent(specified_value_, other.specified_value_)) {
    return false;
  }
  return IsEqualAssumingSameType(other);
}

void StyleLinkParameters::Parameter::Trace(Visitor* visitor) const {
  visitor->Trace(specified_value_);
}

StyleLinkParameters::Parameter::Parameter(Type type,
                                          const AtomicString& name,
                                          CSSVariableData* specified_value)
    : name_(name), type_(type), specified_value_(specified_value) {}

const CSSParamValue* StyleLinkParameters::Parameter::ToCSSValue() const {
  if (!specified_value_) {
    return MakeGarbageCollected<CSSParamValue>(name_);
  }
  auto* value =
      MakeGarbageCollected<CSSUnparsedDeclarationValue>(specified_value_.Get());
  return MakeGarbageCollected<CSSParamValue>(name_, value);
}

const StyleLinkParameters::Parameter*
StyleLinkParameters::CreateUntypedParameter(const AtomicString& name,
                                            CSSVariableData* value) {
  return MakeGarbageCollected<UntypedParameter>(name, value);
}

const StyleLinkParameters::Parameter* StyleLinkParameters::CreateColorParameter(
    const AtomicString& name,
    const StyleColor& color,
    CSSVariableData* specified_value) {
  return MakeGarbageCollected<ColorParameter>(name, color, specified_value);
}

const StyleLinkParameters::Parameter*
StyleLinkParameters::CreateIgnoredParameter(const AtomicString& name,
                                            CSSVariableData* value) {
  return MakeGarbageCollected<IgnoredParameter>(name, value);
}

StyleLinkParameters::StyleLinkParameters(ParameterVector parameters)
    : parameters_(std::move(parameters)),
      depends_on_current_color_(
          std::ranges::any_of(parameters_,
                              [](const Member<const Parameter>& parameter) {
                                return parameter->DependsOnCurrentColor();
                              })) {
  // `none` is represented by a null StyleLinkParameters.
  CHECK(!parameters_.empty());
}

const CSSValue* StyleLinkParameters::ToCSSValue() const {
  CSSValueList* list = CSSValueList::CreateCommaSeparated();
  for (const Member<const Parameter>& parameter : parameters_) {
    list->Append(*parameter->ToCSSValue());
  }
  return list;
}

const LinkParameterList* StyleLinkParameters::Resolve(
    const ComputedStyle& style) const {
  if (!depends_on_current_color_ && cached_link_parameter_list_) {
    return cached_link_parameter_list_->parameters.Get();
  }

  Color current_color;
  if (depends_on_current_color_) {
    current_color = GetCSSPropertyColor().ColorIncludingFallback(
        /*visited_link=*/false, style);
    if (cached_link_parameter_list_ &&
        cached_link_parameter_list_->current_color == current_color) {
      return cached_link_parameter_list_->parameters.Get();
    }
  }

  const mojom::blink::ColorScheme color_scheme = style.UsedColorScheme();
  LinkParameterList::ParameterVector parameters;
  parameters.ReserveInitialCapacity(parameters_.size());
  for (const Member<const Parameter>& parameter : parameters_) {
    if (CSSVariableData* resolved =
            parameter->ResolveValue(current_color, color_scheme)) {
      parameters.emplace_back(parameter->Name(), resolved);
    }
  }
  cached_link_parameter_list_ = MakeGarbageCollected<CachedLinkParameterList>(
      *MakeGarbageCollected<LinkParameterList>(std::move(parameters)),
      current_color);
  return cached_link_parameter_list_->parameters.Get();
}

bool StyleLinkParameters::operator==(const StyleLinkParameters& other) const {
  return std::ranges::equal(
      parameters_, other.parameters_,
      [](const Member<const Parameter>& a, const Member<const Parameter>& b) {
        return *a == *b;
      });
}

void StyleLinkParameters::Trace(Visitor* visitor) const {
  visitor->Trace(parameters_);
  visitor->Trace(cached_link_parameter_list_);
}

}  // namespace blink
