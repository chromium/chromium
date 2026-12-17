// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/css_param_value.h"

#include "base/check.h"
#include "base/memory/values_equivalent.h"
#include "third_party/blink/renderer/core/css/css_markup.h"
#include "third_party/blink/renderer/core/css/css_unparsed_declaration_value.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

CSSParamValue::CSSParamValue(const AtomicString& name,
                             const CSSUnparsedDeclarationValue* value)
    : CSSValue(kParamClass), name_(name), value_(value) {
  CHECK(!name_.empty());
}

String CSSParamValue::CustomCSSText() const {
  StringBuilder result;
  result.Append("param(");
  SerializeIdentifier(name_, result);
  if (value_) {
    result.Append(": ");
    result.Append(value_->CssText());
  }
  result.Append(')');
  return result.ReleaseString();
}

bool CSSParamValue::Equals(const CSSParamValue& other) const {
  return name_ == other.name_ && base::ValuesEquivalent(value_, other.value_);
}

bool CSSParamValue::HasRandomFunctions() const {
  return value_ && value_->HasRandomFunctions();
}

void CSSParamValue::TraceAfterDispatch(blink::Visitor* visitor) const {
  visitor->Trace(value_);
  CSSValue::TraceAfterDispatch(visitor);
}

}  // namespace blink
