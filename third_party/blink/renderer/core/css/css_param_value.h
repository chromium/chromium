// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CSS_PARAM_VALUE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CSS_PARAM_VALUE_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/css/css_value.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

class CSSUnparsedDeclarationValue;

// Represents a single param() value for the link-parameters property.
//
// Spec: https://drafts.csswg.org/css-link-params/
class CORE_EXPORT CSSParamValue final : public CSSValue {
 public:
  explicit CSSParamValue(const AtomicString& name,
                         const CSSUnparsedDeclarationValue* value = nullptr);

  const AtomicString& Name() const { return name_; }
  const CSSUnparsedDeclarationValue* Value() const { return value_.Get(); }

  String CustomCSSText() const;
  bool Equals(const CSSParamValue& other) const;
  bool HasRandomFunctions() const;
  void TraceAfterDispatch(blink::Visitor* visitor) const;

 private:
  const AtomicString name_;
  // Null when the value is omitted, e.g. param(color).
  const Member<const CSSUnparsedDeclarationValue> value_;
};

template <>
struct DowncastTraits<CSSParamValue> {
  static bool AllowFrom(const CSSValue& value) { return value.IsParamValue(); }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CSS_PARAM_VALUE_H_
