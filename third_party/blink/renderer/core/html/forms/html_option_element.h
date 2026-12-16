/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2010, 2011 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Google Inc. All rights reserved.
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
 *
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_OPTION_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_OPTION_ELEMENT_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/events/simulated_click_options.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cancellable_task.h"

namespace blink {

class ExceptionState;
class HTMLDataListElement;
class HTMLSelectElement;
class OptionTextObserver;

class CORE_EXPORT HTMLOptionElement final : public HTMLElement {
  DEFINE_WRAPPERTYPEINFO();

 public:
  static HTMLOptionElement* CreateForJSConstructor(
      Document& document,
      const String& data,
      ExceptionState& exception_state) {
    return CreateForJSConstructor(document, data, AtomicString(), false, false,
                                  exception_state);
  }
  static HTMLOptionElement* CreateForJSConstructor(Document&,
                                                   const String& data,
                                                   const AtomicString& value,
                                                   bool default_selected,
                                                   bool selected,
                                                   ExceptionState&);

  explicit HTMLOptionElement(Document&);
  ~HTMLOptionElement() override;
  void Trace(Visitor* visitor) const override;

  ElementType GetElementType() const final {
    return ElementType::kHTMLOptionElement;
  }

  // A text to be shown to users.  The difference from |label()| is |label()|
  // returns an empty string if |label| content attribute is empty.
  // |displayLabel()| returns the value string in that case.
  String DisplayLabel() const;

  // |text| IDL attribute implementations.
  String text() const;
  void setText(const String&);

  int index() const;

  String value() const;
  void setValue(const AtomicString&);

  bool Selected() const;
  void SetSelected(bool);
  bool selectedForBinding() const;
  void setSelectedForBinding(bool);

  HTMLDataListElement* OwnerDataListElement() const;

  HTMLSelectElement* OwnerSelectElement() const {
    return nearest_ancestor_select_;
  }

  HTMLSelectElement* OwnerElementForList() const {
    return nearest_ancestor_select_;
  }

  HTMLOptGroupElement* NearestAncestorOptgroup() const {
    return nearest_ancestor_optgroup_;
  }

  String label() const;
  void setLabel(const AtomicString&);

  bool OwnElementDisabled() const;

  bool IsDisabledFormControl() const override;
  String DefaultToolTip() const override;
  void DefaultEventHandler(Event&) override;

  String TextIndentedToRespectGroupLabel() const;

  // Update 'selectedness'.
  // Setting skip_mutation_observer_update to true prevents this method from
  // calling UpdateMutationObserver.
  void SetSelectedState(bool selected,
                        bool skip_mutation_observer_update = false);
  // Update 'dirtiness'.
  void SetDirty(bool);

  HTMLElement* formForBinding() const override;
  bool SpatialNavigationFocused() const;

  bool IsDisplayNone(bool ensure_style);

  int ListIndex() const;

  void SetMultiSelectFocusedState(bool);
  bool IsMultiSelectFocused() const;

  Node::InsertionNotificationRequest InsertedInto(ContainerNode&) override;
  void DidNotifySubtreeInsertionsToDocument() override;
  void RemovedFrom(ContainerNode&) override;

  void FinishParsingChildren() override;

  // Callback for OptionTextObserver.
  void DidChangeTextContent();

  // When this option is a clone of another option which was created by a
  // selectedcontent element of a select element with the multiple attribute,
  // this returns the option it was cloned from. Otherwise, returns null.
  HTMLOptionElement* SelectedcontentSource() const {
    return selectedcontent_source_.Get();
  }
  // Creates a shallow clone of this option for a selectedcontent element of a
  // select element with the multiple attribute. The clone remembers this option
  // as its SelectedcontentSource() and has the same selectedness as this
  // option. The caller is responsible for cloning this option's children into
  // the clone, which HTMLSelectedContentElement does in order to omit scripts
  // and frames.
  HTMLOptionElement* CloneForSelectedcontent();

  bool IsRichlyEditableForAccessibility() const override { return false; }

  void UpdateMutationObserver(bool in_style_recalc);
  bool HasMutationObserver() const { return text_observer_; }

  // Returns true if this option is in a state which supports the :active-option
  // pseudo-element, meaning that this option is visible and not disabled.
  bool SupportsActiveOptionPseudo();

  // Helper to choose the option for customizable select event handling in
  // DefaultEventHandler. Depending on the state of OwnerSelectElement, it may
  // toggle selectedness and dirtiness, deselect other options, close the
  // select's picker, and set default handled on the event.
  void ChooseOption(Event&);

  // Helper to choose the option for customizable combobox event handling in
  // DefaultEventHandler. It sets the value of the input element to the value or
  // contents of this option and fires the input and change events on the input.
  void ChooseOptionForCombobox(HTMLInputElement&, HTMLDataListElement&);

  // Gets and sets whether this element matches the :filtered pseudo-class.
  bool IsFiltered() const { return is_filtered_; }
  void SetFiltered(bool);

  // Returns true if this option is currently scrolled into view in its
  // scrollable listbox container, which is the popover for dropdown select
  // elements or the select element itself for listboxes.
  bool IsVisibleInViewport();

  // This constant is a distance in pixels (post zoom, page-relative). It is
  // used in multiple cases (select popups, submenu popups) where we support
  // mousedown -> popup opens -> drag into popup -> mouseup on item in popup
  // as an interaction pattern for selecting an item in a popup. If the mouse
  // *movement* is less than this distance, we don't want to treat the mouseup
  // as selecting the item in the menu; instead we want to treat the gesture
  // as a "click" that opened the menu but didn't select an item in it. This
  // is important because the popup might open at a position that overlaps the
  // current mouse pointer position.
  static constexpr float kPopupMenuDragEpsilon = 5;

 private:
  FocusableState SupportsFocus(UpdateBehavior update_behavior) const override;
  bool IsKeyboardFocusableSlow(UpdateBehavior update_behavior) const override;
  bool MatchesDefaultPseudoClass() const override;
  bool MatchesEnabledPseudoClass() const override;
  bool MatchesDisabledPseudoClass() const override;
  void ParseAttribute(const AttributeModificationParams&) override;
  void AccessKeyAction(SimulatedClickCreationScope) override;
  void ChildrenChanged(const ChildrenChange&) override;

  void DidAddUserAgentShadowRoot(ShadowRoot&) override;

  String CollectOptionInnerText() const;

  void UpdateLabel();
  void WalkAncestorsAndUpdate();

  void DefaultEventHandlerInternal(Event&);

  enum Direction {
    kNext,
    kPrevious,
  };
  // This is called when the left, right, up, or down arrow keys are pressed on
  // an option in a select element which is a customizable select or is a
  // desktop <select multiple size=1>. If kNext is returned, then the next
  // focusable option should be focused. If kPrevious is returned, then the
  // previous focusable option should be focused. If nullopt is returned, then
  // focus should not change and this event should not be handled.
  std::optional<Direction> GetFocusDirectionFromKeyboardEvent(
      const AtomicString& key);

  bool NeedsMutationObserver();

  Member<OptionTextObserver> text_observer_;

  // The closest ancestor <select> in the DOM tree, without crossing any shadow
  // boundaries. This is cached as a performance optimization for
  // OwnerSelectElement(), and is kept up to date in InsertedInto() and
  // RemovedFrom(). Because it is only updated in InsertedInto and RemovedFrom,
  // there may be times where it isn't up to date with the actual nearest
  // ancestor select in the DOM, such as in HTMLOptionElement::ChildrenChanged
  // before InsertedInto gets called.
  // TODO(crbug.com/1511354): Consider using a flat tree traversal here
  // instead of a node traversal. That would probably also require changing
  // HTMLOptionsCollection to support flat tree traversals as well.
  Member<HTMLSelectElement> nearest_ancestor_select_;

  // The child of nearest_ancestor_select_ which is in the ancestor chain in
  // between this element and nearest_ancestor_select_. We need to store it in
  // order to call OptionRemoved on nearest_ancestor_select_ in RemovedFrom,
  // where we can't figure out which child of the select element this option was
  // inside of anymore.
  Member<ContainerNode> nearest_ancestor_select_child_;

  // The closest ancestor <optgroup> in the DOM tree. This is created and
  // maintained just like nearest_ancestor_select_, but doesn't account for any
  // <optgroup> element ancestor above nearest_ancestor_select_.
  Member<HTMLOptGroupElement> nearest_ancestor_optgroup_;

  // Just like nearest_ancestor_select_ and nearest_ancestor_optgroup_, but for
  // an ancestor <datalist> if present. Only one of nearest_ancestor_select_ and
  // nearest_ancestor_datalist_ can be non-null.
  Member<HTMLDataListElement> nearest_ancestor_datalist_;

  // label_container_ contains the text content of DisplayLabel(). Based on UA
  // style rules, it is rendered when this option is not inside of a select
  // element with appearance:base-select.
  Member<HTMLElement> label_container_;

  // The option which this option was cloned from by CloneForSelectedcontent().
  WeakMember<HTMLOptionElement> selectedcontent_source_;

  // DidChangeTextContent and UpdateLabel may update copies of the text content
  // of this element into the UA ShadowRoot of this element and the nearest
  // ancestor select element. This may be triggered as the result of the
  // appearance of the nearest ancestor select element switching from base
  // appearance to auto appearance, in which case we can't update the DOM yet
  // because we are in style recalc. In this case, update_label_task_ holds a
  // task to call DidChangeTextContent after style recalc is done.
  TaskHandle update_label_task_;

  // Represents 'selectedness'.
  // https://html.spec.whatwg.org/C/#concept-option-selectedness
  bool is_selected_;
  // Represents 'dirtiness'.
  // https://html.spec.whatwg.org/C/#concept-option-dirtiness
  bool is_dirty_ = false;
  // Represents the option being focused on in a multi-select non-contiguous
  // traversal via the keyboard.
  bool is_multi_select_focused_ = false;
  // Gets set to true when a child element is inserted into this option
  // element. Never gets set back to false once set to true.
  bool was_element_inserted_ = false;
  // is_filtered_ corresponds to the :filtered pseudo-class. If this is true,
  // then this element will match :filtered. Otherwise, it won't. Only used for
  // customizable combobox and filterable select.
  bool is_filtered_ = false;

  friend class HTMLOptionElementTest;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_OPTION_ELEMENT_H_
