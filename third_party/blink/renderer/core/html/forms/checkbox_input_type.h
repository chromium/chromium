/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_CHECKBOX_INPUT_TYPE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_CHECKBOX_INPUT_TYPE_H_

#include "third_party/blink/renderer/core/html/forms/base_checkable_input_type.h"

namespace blink {

class CheckboxInputType final : public BaseCheckableInputType {
 public:
  CheckboxInputType(HTMLInputElement& element)
      : BaseCheckableInputType(Type::kCheckbox, element) {}
  bool ValueMissing(const String&) const;

  bool SupportsBaseAppearance(Element::BaseAppearanceValue) const override;

 private:
  bool IsSwitch() const;
  bool NeedsShadowSubtree() const override;
  void CreateShadowSubtree() override;
  void CountUsage() override;
  void AdjustStyle(ComputedStyleBuilder&) override;
  AppearanceValue AutoAppearance() const override;
  String ValueMissingText() const override;
  void HandleKeyupEvent(KeyboardEvent&) override;
  // https://html.spec.whatwg.org/#the-input-element:legacy-pre-activation-behavior.
  ClickHandlingState* LegacyPreActivationBehavior() override;
  // https://html.spec.whatwg.org/C#checkbox-state-(type=checkbox):input-activation-behavior.
  void RunInputActivationBehavior(Event&, const ClickHandlingState&) override;
  bool ShouldAppearIndeterminate() const override;
};

template <>
struct DowncastTraits<CheckboxInputType> {
  static bool AllowFrom(const InputType& type) {
    return type.IsCheckboxInputType();
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_CHECKBOX_INPUT_TYPE_H_
