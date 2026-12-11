// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_FORM_CONTROL_DISABLED_STATE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_FORM_CONTROL_DISABLED_STATE_H_

#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

class ContainerNode;
class Element;
class HTMLFieldSetElement;
class HTMLInputElement;
class HTMLRangeGroupElement;
enum class DisabledChangedReason;

class FormControlDisabledState final {
  STATIC_ONLY(FormControlDisabledState);

 public:
  // Range inputs belong to their nearest DOM-ancestor group. Returns nullptr
  // for other input types or when no ancestor group exists.
  static HTMLRangeGroupElement* NearestRangeGroupForInput(HTMLInputElement&);
  static void InputRangeGroupMembershipChanged(
      HTMLInputElement&,
      HTMLRangeGroupElement* old_group);
  static void NotifyRangeGroupOfInputDisabledStateChange(HTMLInputElement&,
                                                         DisabledChangedReason);
  static void InvalidateRangeGroupAndDescendants(HTMLRangeGroupElement&);
  // Returns a disabled focused element if it's in descendants of `base`.
  static Element* InvalidateFieldsetDescendantsAndFindFocusedOne(
      HTMLFieldSetElement&,
      Element& base,
      DisabledChangedReason);
  static void ReconcileStatePreservingMove(Element&, ContainerNode& old_parent);
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_FORM_CONTROL_DISABLED_STATE_H_
