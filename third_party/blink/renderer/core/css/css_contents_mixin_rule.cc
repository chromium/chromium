// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/css_contents_mixin_rule.h"

#include "base/check.h"
#include "third_party/blink/renderer/core/css/css_style_sheet.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_context.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_rule.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

CSSContentsMixinRule::CSSContentsMixinRule(
    StyleRuleContentsStatement* contents_statement,
    CSSStyleSheet* sheet)
    : CSSRule(sheet), contents_statement_(contents_statement) {}

String CSSContentsMixinRule::cssText() const {
  StringBuilder result;
  result.Append("@contents");
  const auto& rules = contents_statement_->ChildRules();
  child_rule_cssom_wrappers_.resize(rules.size());
  bool has_contents = false;
  for (wtf_size_t i = 0; i < rules.size(); ++i) {
    if (!child_rule_cssom_wrappers_[i]) {
      child_rule_cssom_wrappers_[i] = rules[i]->CreateCSSOMWrapper(
          i, const_cast<CSSContentsMixinRule*>(this));
    }
    String child_text = child_rule_cssom_wrappers_[i]->cssText();
    if (child_text.empty()) {
      continue;
    }
    if (!has_contents) {
      result.Append(" {");
      has_contents = true;
    }
    result.Append(" ");
    result.Append(child_text);
  }
  result.Append(has_contents ? " }" : ";");
  return result.ReleaseString();
}

void CSSContentsMixinRule::Reattach(StyleRuleBase* rule) {
  DCHECK(rule);
  contents_statement_ = To<StyleRuleContentsStatement>(rule);
  for (wtf_size_t i = 0; i < child_rule_cssom_wrappers_.size(); ++i) {
    if (child_rule_cssom_wrappers_[i]) {
      child_rule_cssom_wrappers_[i]->Reattach(
          contents_statement_->ChildRules()[i]);
    }
  }
}

void CSSContentsMixinRule::Trace(Visitor* visitor) const {
  visitor->Trace(contents_statement_);
  visitor->Trace(child_rule_cssom_wrappers_);
  CSSRule::Trace(visitor);
}

}  // namespace blink
