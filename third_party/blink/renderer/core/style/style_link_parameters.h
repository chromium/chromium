// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_STYLE_STYLE_LINK_PARAMETERS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_STYLE_STYLE_LINK_PARAMETERS_H_

#include "third_party/blink/public/mojom/frame/color_scheme.mojom-blink-forward.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

class Color;
class ComputedStyle;
class CSSParamValue;
class CSSValue;
class CSSVariableData;
class LinkParameterList;
class StyleColor;

// Immutable ComputedStyle representation of the link-parameters property,
// preserving parameter order and duplicates.
class CORE_EXPORT StyleLinkParameters final
    : public GarbageCollected<StyleLinkParameters> {
 public:
  class CORE_EXPORT Parameter : public GarbageCollected<Parameter> {
   public:
    virtual ~Parameter() = default;

    Parameter(const Parameter&) = delete;
    Parameter& operator=(const Parameter&) = delete;

    bool operator==(const Parameter& other) const;
    virtual void Trace(Visitor* visitor) const;

   protected:
    enum class Type { kUntyped, kColor, kIgnored };

    Parameter(Type type,
              const AtomicString& name,
              CSSVariableData* specified_value);

    CSSVariableData* SpecifiedValue() const { return specified_value_.Get(); }

   private:
    friend class StyleLinkParameters;

    const AtomicString& Name() const { return name_; }
    const CSSParamValue* ToCSSValue() const;
    virtual bool DependsOnCurrentColor() const { return false; }
    virtual CSSVariableData* ResolveValue(
        const Color& current_color,
        mojom::blink::ColorScheme color_scheme) const = 0;
    virtual bool IsEqualAssumingSameType(const Parameter& other) const {
      return true;
    }

    const AtomicString name_;
    const Type type_;
    // The parameter's specified value, kept for getComputedStyle() even when
    // the parameter is parsed as a color or ignored. Null when omitted, to
    // distinguish param(color) from param(color: currentcolor).
    const Member<CSSVariableData> specified_value_;
  };

  using ParameterVector = HeapVector<Member<const Parameter>>;

  static const Parameter* CreateUntypedParameter(const AtomicString& name,
                                                 CSSVariableData* value);
  static const Parameter* CreateColorParameter(
      const AtomicString& name,
      const StyleColor& color,
      CSSVariableData* specified_value);
  static const Parameter* CreateIgnoredParameter(const AtomicString& name,
                                                 CSSVariableData* value);

  explicit StyleLinkParameters(ParameterVector parameters);

  StyleLinkParameters(const StyleLinkParameters&) = delete;
  StyleLinkParameters& operator=(const StyleLinkParameters&) = delete;

  const CSSValue* ToCSSValue() const;
  bool DependsOnCurrentColor() const { return depends_on_current_color_; }
  const LinkParameterList* Resolve(const ComputedStyle& style) const;

  bool operator==(const StyleLinkParameters&) const;
  void Trace(Visitor*) const;

 private:
  struct CachedLinkParameterList;

  const ParameterVector parameters_;
  const bool depends_on_current_color_;
  mutable Member<const CachedLinkParameterList> cached_link_parameter_list_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_STYLE_STYLE_LINK_PARAMETERS_H_
