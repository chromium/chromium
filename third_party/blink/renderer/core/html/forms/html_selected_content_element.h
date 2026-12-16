// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_SELECTED_CONTENT_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_SELECTED_CONTENT_ELEMENT_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/html/html_element.h"

namespace blink {

class HTMLOptionElement;

class CORE_EXPORT HTMLSelectedContentElement : public HTMLElement {
  DEFINE_WRAPPERTYPEINFO();

 public:
  explicit HTMLSelectedContentElement(Document&);

  bool IsDisabled() const { return disabled_; }

  ElementType GetElementType() const final {
    return ElementType::kHTMLSelectedContentElement;
  }

  // CloneContentsFromOptionElement clones the contents of a single option
  // element into this selectedcontent element, which is used for select
  // elements without the multiple attribute.
  void CloneContentsFromOptionElement(HTMLOptionElement*);
  // CloneMultipleOptionsFromSelectElement clones every option element of the
  // select element into this selectedcontent element, which is used for select
  // elements with the multiple attribute. Each clone has the same selectedness
  // as the option it was cloned from, and the UA stylesheet hides the clones
  // which aren't selected. This always replaces the existing clones.
  void CloneMultipleOptionsFromSelectElement(HTMLSelectElement&);
  // UpdateClonedOptionSelectedStates copies the selectedness of each option
  // onto its clone in this element without replacing the clones. This is used
  // when the selectedness of the options of a select element with the multiple
  // attribute changes.
  void UpdateClonedOptionSelectedStates();

  Node::InsertionNotificationRequest InsertedInto(ContainerNode&) override;
  void DidNotifySubtreeInsertionsToDocument() override;
  void RemovedFrom(ContainerNode&) override;
  void MovedFrom(ContainerNode&) override;

  void Trace(Visitor*) const override;

 private:
  void UpdateFromAncestorSelect();
  void UpdateDisabledFlagAndNearestAncestorSelect();

  // When this is true, cloning is disabled.
  bool disabled_ = false;

  Member<HTMLSelectElement> nearest_ancestor_select_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_SELECTED_CONTENT_ELEMENT_H_
