// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_RANGE_GROUP_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_RANGE_GROUP_ELEMENT_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/html/forms/html_form_control_element.h"

namespace blink {

class HTMLInputElement;
class HTMLLegendElement;

class CORE_EXPORT HTMLRangeGroupElement final : public HTMLFormControlElement {
  DEFINE_WRAPPERTYPEINFO();

 public:
  explicit HTMLRangeGroupElement(Document&);

  ElementType GetElementType() const final {
    return ElementType::kHTMLRangeGroupElement;
  }

  bool IsDisabledFormControl() const override;
  HTMLLegendElement* Legend() const;
  static void ReconcileDisabledStateAfterMove(Element& moved_subtree,
                                              ContainerNode& old_parent);

 private:
  friend class HTMLInputElement;

  // Returns the nearest DOM-ancestor rangegroup when `input` is a range input.
  // Nested rangegroups therefore own their inputs.
  static HTMLRangeGroupElement* NearestAncestorForRangeInput(HTMLInputElement&);

  bool IsEnumeratable() const override { return true; }
  bool IsSubmittableElement() override { return false; }
  bool RecalcWillValidate() const override { return false; }
  mojom::blink::FormControlType FormControlType() const override;
  const AtomicString& FormControlTypeAsString() const override;
  FocusableState SupportsFocus(UpdateBehavior) const override;
  void DisabledAttributeChanged(DisabledChangedReason) override;
  void AncestorDisabledStateWasChanged(DisabledChangedReason) override;
  void ChildrenChanged(const ChildrenChange&) override;
  bool AlwaysCreateUserAgentShadowRoot() const override { return false; }

  void NotifyDescendantsDisabledStateChanged();
  void ParticipantDisabledStateChanged(DisabledChangedReason);

  // Only range participants contribute to this aggregate.
  mutable bool all_participants_disabled_ = false;
  mutable bool participant_disabled_state_cache_valid_ = false;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_RANGE_GROUP_ELEMENT_H_
