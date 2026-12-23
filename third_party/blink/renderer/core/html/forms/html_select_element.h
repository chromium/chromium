/*
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies).
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2009, 2010, 2011 Apple Inc. All rights
 * reserved.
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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_SELECT_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_SELECT_ELEMENT_H_

#include "third_party/blink/public/mojom/input/focus_type.mojom-blink-forward.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/events/simulated_click_options.h"
#include "third_party/blink/renderer/core/dom/tree_ordered_list.h"
#include "third_party/blink/renderer/core/html/forms/html_form_control_element_with_state.h"
#include "third_party/blink/renderer/core/html/forms/html_selected_content_element.h"
#include "third_party/blink/renderer/core/html/forms/option_list.h"
#include "third_party/blink/renderer/core/html/forms/type_ahead.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class AXObject;
class AutoscrollController;
class ExceptionState;
class HTMLHRElement;
class HTMLOptGroupElement;
class HTMLOptionElement;
class HTMLOptionsCollection;
class PopupMenu;
class SelectType;
class V8UnionHTMLElementOrLong;
class V8UnionHTMLOptGroupElementOrHTMLOptionElement;
class HTMLSelectedContentElement;
class SelectMutationObserver;
class UIEvent;

enum class SelectPopupHideBehavior {
  kNormal,
  kNoEventsOrFocusing,
};

class CORE_EXPORT HTMLSelectElement final
    : public HTMLFormControlElementWithState,
      private TypeAheadDataSource {
  DEFINE_WRAPPERTYPEINFO();

 public:
  class SelectAutofillPreviewElement : public HTMLDivElement {
   public:
    SelectAutofillPreviewElement(Document& document, HTMLSelectElement* select);

    const ComputedStyle* CustomStyleForLayoutObject(
        const StyleRecalcContext& style_recalc_context) override;

    void Trace(Visitor*) const override;

   private:
    Member<HTMLSelectElement> select_;
  };

  explicit HTMLSelectElement(Document&);
  ~HTMLSelectElement() override;

  ElementType GetElementType() const final {
    return ElementType::kHTMLSelectElement;
  }

  int selectedIndex() const;
  void setSelectedIndex(int);
  // `listIndex' version of |selectedIndex|.
  int SelectedListIndex() const;

  // For ValidityState
  String validationMessage() const override;
  bool ValueMissing() const override;

  String DefaultToolTip() const override;
  void ResetImpl() override;

  unsigned length() const;
  void setLength(unsigned, ExceptionState&);

  // TODO(tkent): Rename |size| to |Size|. This is not an implementation of
  // |size| IDL attribute.
  unsigned size() const { return size_; }
  // The number of items to be shown in the LisBox mode.
  // Do not call this in the MenuList mode.
  unsigned ListBoxSize() const;
  bool IsMultiple() const { return is_multiple_; }

  void showPicker(ExceptionState&);

  bool UsesMenuList() const { return uses_menu_list_; }

  void add(const V8UnionHTMLOptGroupElementOrHTMLOptionElement* element,
           const V8UnionHTMLElementOrLong* before,
           ExceptionState& exception_state);

  using Node::remove;
  void remove(int index);

  String Value() const;
  void SelectOptionByValue(const String&,
                           bool send_events = false,
                           WebAutofillState = WebAutofillState::kNotFilled);
  String valueForBinding() const { return Value(); }
  void setValueForBinding(const String&);

  void SelectOptionByElement(HTMLOptionElement* option,
                             bool send_events,
                             WebAutofillState autofill_state);

  // It is possible to pass WebAutofillState::kNotFilled here in case we need
  // to simulate a reset of a <select> element.
  void SetAutofillState(
      WebAutofillState = WebAutofillState::kAutofilled) override;
  void SetAutofillValue(
      const String& value,
      WebAutofillState,
      IsSensitiveAutofillValue is_sensitive = IsSensitiveAutofillValue(false));
  void SetAutofillOption(
      HTMLOptionElement* option,
      WebAutofillState,
      IsSensitiveAutofillValue is_sensitive = IsSensitiveAutofillValue(false));

  String SuggestedValue() const;
  // Sets the suggested value and puts the element into
  // WebAutofillState::kPreviewed state if the value exists, or
  // WebAutofillState::kNotFilled otherwise.
  void SetSuggestedValue(const String&);
  void SetSuggestedOption(HTMLOptionElement*);

  // |options| and |selectedOptions| are not safe to be used in in
  // HTMLOptionElement::removedFrom() and insertedInto() because their cache
  // is inconsistent in these functions.
  HTMLOptionsCollection* options();
  HTMLCollection* selectedOptions();

  // Returns the first selected OPTION, or nullptr.
  HTMLOptionElement* SelectedOption() const;

  // Returns true if any of the <select>'s descendants are disallowed
  // interactive elements.
  bool IsInDialogMode() const;
  void IncreaseContentModelViolationCount();
  void DecreaseContentModelViolationCount();

  // This is similar to |options| HTMLCollection.  But this is safe in
  // HTMLOptionElement::removedFrom() and insertedInto().
  // OptionList supports only forward iteration.
  OptionList GetOptionList() const { return OptionList(*this); }

  void OptionElementChildrenChanged(const HTMLOptionElement&);

  void InvalidateSelectedItems();

  using ListItems = HeapVector<Member<HTMLElement>>;
  // We prefer |optionList()| to |listItems()|.
  const ListItems& GetListItems() const;

  // NearestAncestorSelectNoNesting is called with <hr>, <option>, and
  // <optgroup> elements to determine if they have an ancestor <select> or
  // <datalist> which they are associated with. An ancestor <select> will not be
  // returned in some cases, such as nested <option>s, in order to match the
  // logic in RecalcListItems and OptionList. This method also returns an
  // <optgroup> if there is an <optgroup> in between the provided element and
  // the returned <select>.
  struct SelectOptgroupDatalist {
    STACK_ALLOCATED();

   public:
    HTMLSelectElement* select = nullptr;
    HTMLOptGroupElement* optgroup = nullptr;
    HTMLDataListElement* datalist = nullptr;
    ContainerNode* select_child = nullptr;
  };
  static SelectOptgroupDatalist WalkAncestorsForRelatedParts(const Element&);

  // InputInserted is called when an input element is inserted as a descendant
  // of this element element, during HTMLInputElement::InsertedInto.
  void InputInserted(HTMLInputElement*, Node* nearest_ancestor_select_child);
  // InputRemoved is called when an input element which was a descendant of this
  // input element was removed, during HTMLInputElement::RemovedFrom.
  void InputRemoved(HTMLInputElement*, Node* nearest_ancestor_select_child);
  // CountedElementInserted is called by OptionInserted and InputInserted to
  // handle shared logic between those two elements.
  void CountedElementInserted(HTMLElement*,
                              Node* nearest_ancestor_select_child);
  // CountedElementRemoved is called by OptionRemoved and InputRemoved to
  // handle shared logic between those two elements.
  void CountedElementRemoved(HTMLElement*, Node* nearest_ancestor_select_child);

  void AccessKeyAction(SimulatedClickCreationScope creation_scope) override;
  void SelectOptionByAccessKey(HTMLOptionElement*);

  void SetOption(unsigned index, HTMLOptionElement*, ExceptionState&);

  HTMLOptionElement* namedItem(const AtomicString& name);
  HTMLOptionElement* item(unsigned index);

  bool CanSelectAll() const;
  void SelectAll();
  int ActiveSelectionEndListIndex() const;
  HTMLOptionElement* ActiveSelectionEnd() const;

  // For use in the implementation of HTMLOptionElement.
  void OptionSelectionStateChanged(HTMLOptionElement*, bool option_is_selected);
  void OptionInserted(HTMLOptionElement&,
                      Node* nearest_ancestor_select_child,
                      bool option_is_selected);
  void OptionRemoved(HTMLOptionElement&, Node* nearest_ancestor_select_child);
  IndexedPropertySetterResult AnonymousIndexedSetter(unsigned,
                                                     HTMLOptionElement*,
                                                     ExceptionState&);

  bool WasOptionInserted() const { return was_option_inserted_; }

  void OptGroupInsertedOrRemoved(HTMLOptGroupElement&);
  void HrInsertedOrRemoved(HTMLHRElement&);
  // ResetSelectedness calls ResetToDefaultSelection, but will also update all
  // descendant selectedcontent elements if the selected option was changed.
  void ResetSelectedness();

  HTMLOptionElement* SpatialNavigationFocusedOption();

  int ListIndexForOption(const HTMLOptionElement&);

  // Helper functions for popup menu implementations.
  String ItemText(const Element&) const;
  bool ItemIsDisplayNone(Element&, bool ensure_style) const;
  // ItemComputedStyle() may return nullptr if the element is not rendered.
  const ComputedStyle* ItemComputedStyle(Element&) const;
  // Text starting offset in LTR.
  LayoutUnit ClientPaddingLeft() const;
  // Text starting offset in RTL.
  LayoutUnit ClientPaddingRight() const;
  void SelectOptionByPopup(int list_index);
  void SelectOptionByPopup(HTMLOptionElement* option);
  void SelectMultipleOptions(const Vector<int>& list_indices);
  // SelectOptionFromPopoverPickerOrListbox is called when an option element
  // is clicked in the following modes:
  // - When UsesPopoverPickerElement() returns true
  // - When ListBoxSelectType is being used and appearance:base-select is
  //   applied
  // - When this element is a listbox and is being controlled by a filtering
  //   input for the FilterableSelect feature.
  // TODO(crbug.com/357649033): This method has a lot of duplicated logic with
  // HTMLSelectElement::SelectOption. These two methods should probably be
  // merged.
  void SelectOptionFromPopoverPickerOrListbox(HTMLOptionElement* option);
  // A popup is canceled when the popup was hidden without selecting an item.
  void PopupDidCancel();
  // Provisional selection is a selection made using arrow keys or type ahead.
  void ProvisionalSelectionChanged(unsigned);
  void PopupDidHide();
  bool PopupIsVisible() const;
  // Returns the active option. Only available in menulist mode.
  HTMLOptionElement* OptionToBeShown() const;
  // Style of the selected OPTION. This is nullable, and only for
  // the menulist mode.
  const ComputedStyle* OptionStyle() const;
  void ShowPopup();
  void HidePopup(SelectPopupHideBehavior);
  PopupMenu* PopupForTesting() const;

  void ResetTypeAheadSessionForTesting();

  bool HasNonInBodyInsertionMode() const override { return true; }

  void Trace(Visitor*) const override;
  void CloneNonAttributePropertiesFrom(const Element&,
                                       NodeCloningData&) override;

  // InnerElement and PopupRootAXObject should be called only if UsesMenuList().
  // InnerElement is the in-page <div> element in the UA shadowroot for MenuList
  // rendering. It is excluded from the layout tree if the author sets
  // appearance:base-select on this <select> and provides their own child
  // <button>.
  Element& InnerElement() const;
  AXObject* PopupRootAXObject() const;

  bool IsRichlyEditableForAccessibility() const override { return false; }

  bool IsValidBuiltinCommand(HTMLElement& invoker,
                             CommandEventType command) override;
  bool HandleCommandInternal(HTMLElement& invoker,
                             CommandEventType command,
                             UIEvent* activate_event) override;

  // SlottedButton returns the first child <button> in the light dom tree. If
  // this select is in a state where the <button> can't be rendered, such as a
  // <select multiple>, then nullptr will be returned. Since this method is
  // called during style calculation to compute internal pseudo-classes, the
  // value of the appearance property is not checked.
  HTMLButtonElement* SlottedButton() const;

  // Returns true if the provided node is some select element's SlottedButton.
  static bool IsSlottedButton(const Node*);

  // This method returns the UA popover element which is used to render the
  // picker of options when PickerIsPopover() returns true. If
  // PickerIsPopover() returns false, then this method will return null.
  HTMLElement* PopoverPickerElement() const;

  // Returns true if the provided element is some select element's
  // PopoverPickerElement. There are overrides for Node and Element because some
  // callers already have an Element instead of a Node, and if we only had the
  // Node version then there would be an extra call to DynamicTo<Element> every
  // time.
  static bool IsPopoverPickerElement(const Node*);
  static bool IsPopoverPickerElement(const Element*);

  // Returns true if this select element supports being rendered with base
  // appearance. Otherwise, applying appearance:base-select to this element
  // should not enable base appearance or do anything different from
  // appearance:auto.
  bool SupportsBaseAppearanceInternal(BaseAppearanceValue) const override;

  // <select> supports appearance:base-select on both the main element and
  // ::picker(select). Element::IsAppearanceBase returns true if the main
  // element has base appearance, and IsAppearanceBasePicker returns true if
  // ::picker(select) has base appearance.
  //
  // If this select is rendered as an in-page list of options, where
  // ListBoxSelectType is used and UsesMenuList() returns false,
  // IsAppearanceBasePicker will always return false because there is no picker.
  // Element::IsAppearanceBase is used to control all base appearance behavior
  // in this case.
  //
  // If this select is rendered as a button with a popup, where
  // MenuListSelectType is used and UsesMenuList() returns true,
  // IsAppearanceBasePicker will only return true if both the select element and
  // its ::picker(select) have appearance:base-select. Element::IsAppearanceBase
  // should be used for code which is concerned with the in-page button part,
  // and IsAppearanceBasePicker should be used for code which is concerned with
  // the popup that shows options.
  bool IsAppearanceBasePicker() const;

  // Depending on the HTML and CSS set on this element, as well as the
  // platform, a popover in the UA shadowroot of this element will be used to
  // render the picker. If a popover is going to be used, then this method
  // returns true, otherwise false.
  bool PickerIsPopover() const;

  // SetIsAppearanceBasePickerForDisplayNone is called during style recalc for
  // the case where the picker is closed and is therefore display:none and
  // doesn't have a computed style to look at inside IsAppearanceBasePicker.
  // This should only be called when UsesMenuList() returns true.
  void SetIsAppearanceBasePickerForDisplayNone(bool);

  void SelectedContentElementInserted(
      HTMLSelectedContentElement* selectedcontent);
  void SelectedContentElementRemoved(
      HTMLSelectedContentElement* selectedcontent);
  bool HasDescendantSelectedcontentElements() const;

  // This will only return an element if IsAppearanceBase(). The element
  // is a popover inside the UA shadowroot which is used to show the user a
  // preview of what is going to be autofilled. This should only be called if
  SelectAutofillPreviewElement* GetAutofillPreviewElement() const;

  // Getter and setter for the selectedcontentelement attribute
  HTMLSelectedContentElement* selectedContentElement() const;
  void setSelectedContentElement(HTMLSelectedContentElement*);

  void DefaultEventHandler(Event&) override;
  bool HasActivationBehavior() const override;
  void RunActivationBehavior(Event&, EventDispatchHandlingState*) override;
  void ChildrenChanged(const ChildrenChange&) override;

  // There are three ways that the descendant selectedcontent elements get
  // updated:
  //
  // - CloneSelectedOptionIntoSelectedcontents is for single-selects. It
  //   replaces the contents of every selectedcontent with a clone of the
  //   contents of the given option, which must be the selected option. The
  //   caller passes the option in because finding it can be slow.
  // - CloneAllOptionsIntoSelectedcontents is for multi-selects. It replaces
  //   the contents of every selectedcontent with a clone of every option. This
  //   is only called when the list of options may have changed or when this
  //   element starts being a multi-select: from
  //   PerformPendingSelectedcontentUpdate(), FinishParsingChildren(), and
  //   ParseMultipleAttribute(). It does nothing while this element is being
  //   parsed, because FinishParsingChildren() clones the options instead.
  // - UpdateSelectednessOfClonedOptions is for multi-selects. It copies the
  //   selectedness of each option onto its existing clones without replacing
  //   them, and is called when the selectedness of options changes.
  //
  // UpdateSelectedcontentsAfterSelectionChange is for callers which changed
  // the selectedness of options and don't know whether this is a multi-select
  // or which option is selected. It calls
  // CloneSelectedOptionIntoSelectedcontents for a single-select and
  // UpdateSelectednessOfClonedOptions for a multi-select. It never calls
  // CloneAllOptionsIntoSelectedcontents.
  void CloneSelectedOptionIntoSelectedcontents(HTMLOptionElement*);
  void CloneAllOptionsIntoSelectedcontents();
  void UpdateSelectednessOfClonedOptions();
  void UpdateSelectedcontentsAfterSelectionChange();
  // Updates the given selectedcontent element, which just started being
  // associated with this select, instead of updating all of them. This is
  // called when the selectedcontentelement attribute starts referring to the
  // given selectedcontent, and, when SelectedcontentSpec3 is disabled, when the
  // given selectedcontent is inserted into or moved within this select.
  //
  // For a single-select, this clones the selected option into the given
  // selectedcontent. For a multi-select, this clones every option into it,
  // unless it is a descendant of this select, in which case this calls
  // QueueSelectedcontentUpdate() to update all of the descendant
  // selectedcontent elements instead.
  void UpdateNewlyAssociatedSelectedcontent(HTMLSelectedContentElement&);
  // Queues a microtask which will run PerformPendingSelectedcontentUpdate(),
  // unless an update is already pending. For a multi-select, whose
  // selectedcontent elements hold a clone of every option, this does nothing
  // while this element is being parsed, because FinishParsingChildren() clones
  // the options instead.
  void QueueSelectedcontentUpdate();
  // Runs the update which was queued by QueueSelectedcontentUpdate(), if it is
  // still pending. This calls CloneSelectedOptionIntoSelectedcontents for a
  // single-select and CloneAllOptionsIntoSelectedcontents for a multi-select.
  // This is the queued microtask, and is also called to run the update right
  // away from the post-insertion steps of selectedcontent elements and, for a
  // single-select only, from the post-insertion steps of option elements.
  void PerformPendingSelectedcontentUpdate();

  // Returns the localized "X selected" text used for MenuList multiple select
  // elements.
  String MultipleOptionsSelectedText(unsigned selected_count) const;

  // Returns true if the provided element's descendants should be skipped during
  // traversals which look for option elements inside of a select, such as <hr>
  // and <datalist> elements.
  bool ShouldIgnoreDescendantsForElementTraversals(Element* element) const;

  HTMLOptionElement* ActiveOption() const { return active_option_.Get(); }
  // Makes no option match :active-option, which also stops exposing an option
  // as the active descendant of the filtering input. Called when an input
  // element targeting this select for filtering is focused or blurred, and
  // when the user interacts with the text in that input, e.g. by typing or
  // moving the caret, so that assistive technology returns to the text field.
  // `filtering_input` is the input whose accessibility node should be updated.
  // If it is null, the focused element is used.
  void ClearActiveOption(HTMLInputElement* filtering_input = nullptr);
  // Called when the user presses the down arrow in the input element while
  // filtering a select element to move the :active-option forwards in the list
  // of options. If no option matches :active-option, the first option starts
  // matching it.
  void MoveActiveOptionForwards();
  // Called when the user presses the up arrow in the input element while
  // filtering a select element to move the :active-option backwards in the list
  // of options. If no option matches :active-option, the first option starts
  // matching it.
  void MoveActiveOptionBackwards();
  // Called when the user presses the enter key in the input element while
  // filtering a select element to toggle the selectedness of the active option.
  void ToggleActiveOption(Event&);

  struct DescendantCounts {
    unsigned num_inputs = 0;
    unsigned num_options = 0;
  };
  const HeapHashMap<Member<Node>, DescendantCounts>& ChildrenDescendantCounts()
      const {
    return children_descendant_counts_map_;
  }
  unsigned NumDescendantInputs() const;
  HTMLElement* ListBoxForFilter() const;

 private:
  mojom::blink::FormControlType FormControlType() const override;
  const AtomicString& FormControlTypeAsString() const override;

  bool MayTriggerVirtualKeyboard() const override;

  bool ShouldHaveFocusAppearance() const final;

  bool DispatchFocusEvent(
      Element* old_focused_element,
      mojom::blink::FocusType,
      InputDeviceCapabilities* source_capabilities) override;
  void DispatchBlurEvent(Element* new_focused_element,
                         mojom::blink::FocusType,
                         InputDeviceCapabilities* source_capabilities) override;
  FocusableState SupportsFocus(UpdateBehavior update_behavior) const override;

  bool CanStartSelection() const override { return false; }

  bool IsEnumeratable() const override { return true; }
  bool IsInteractiveContent() const override;
  bool IsLabelable() const override { return true; }
  FocusgroupFlags NativeArrowKeyAxes() const final;

  FormControlState SaveFormControlState() const override;
  void RestoreFormControlState(const FormControlState&) override;

  bool ChildrenChangedAllChildrenRemovedNeedsList() const override;
  void ParseAttribute(const AttributeModificationParams&) override;
  void DisabledAttributeChanged(DisabledChangedReason) override;
  bool IsPresentationAttribute(const QualifiedName&) const override;

  LayoutObject* CreateLayoutObject(const ComputedStyle&) override;
  void DidRecalcStyle(const StyleRecalcChange) override;
  void AttachLayoutTree(AttachContext&) override;
  void DetachLayoutTree(DetachReason reason) override;
  void RemovedFrom(ContainerNode&) override;
  void AppendToFormData(FormData&) override;
  void DidAddUserAgentShadowRoot(ShadowRoot&) override;
  void ManuallyAssignSlots() override;

  void SetRecalcListItems();
  void RecalcListItems() const;
  enum ResetReason {
    kResetReasonSelectedOptionRemoved,
    kResetReasonOptionInsertedOrRemoved,
    kResetReasonOthers
  };
  // Returns true if the selectedness of any option was changed.
  bool ResetToDefaultSelection(ResetReason = kResetReasonOthers);
  void TypeAheadFind(const KeyboardEvent&);

  bool IsOptionalFormControl() const override {
    return !IsRequiredFormControl();
  }
  bool IsRequiredFormControl() const override;
  bool SupportsRequired() const override { return true; }

  bool HasPlaceholderLabelOption() const;

  enum SelectOptionFlag {
    kDeselectOtherOptionsFlag = 1 << 0,
    kDispatchInputAndChangeEventFlag = 1 << 1,
    kMakeOptionDirtyFlag = 1 << 2,
    // The kDontUpdateSelectedcontentFlag was added in order to defer the DOM of
    // selectedcontent elements from being updated in the case that options are
    // inserted or removed because we shouldn't be updating the DOM during
    // insertion or removal steps.
    kDontUpdateSelectedcontentFlag = 1 << 3,
  };
  typedef unsigned SelectOptionFlags;
  void SelectOption(HTMLOptionElement*,
                    SelectOptionFlags,
                    WebAutofillState = WebAutofillState::kNotFilled);
  bool DeselectItemsWithoutValidation(
      HTMLOptionElement* element_to_exclude = nullptr);
  void ParseMultipleAttribute(const AtomicString&);
  HTMLOptionElement* LastSelectedOption() const;
  wtf_size_t SearchOptionsForValue(const String&,
                                   wtf_size_t list_index_start,
                                   wtf_size_t list_index_end) const;
  void SetIndexToSelectOnCancel(int list_index);

  // Returns nullptr if listIndex is out of bounds, or it doesn't point an
  // HTMLOptionElement.
  HTMLOptionElement* OptionAtListIndex(int list_index) const;

  AutoscrollController* GetAutoscrollController() const;
  LayoutBox* AutoscrollBox() override;
  void StopAutoscroll() override;

  void FinishParsingChildren() override;

  // TypeAheadDataSource functions.
  int IndexOfSelectedOption() const override;
  int OptionCount() const override;
  String OptionAtIndex(int index) const override;

  void UpdateUsesMenuList();
  // Apply changes to rendering as a result of attribute changes (multiple,
  // size).
  void ChangeRendering();
  void UpdateUserAgentShadowTree(ShadowRoot& root);

  // Helper to update the select descendants' mutation observer.
  void UpdateMutationObserver();

  bool HasSuggestedValueForCanvas() const final;
  void ClearSuggestedValueForCanvas() final;

  // last_on_change_option_ is the currently selected option. It provides faster
  // access to the currently selected option than iterating through each option
  // element to see which one is selected. When this element has the multiple
  // attribute, last_on_change_option_ is not used.
  Member<HTMLOptionElement> last_on_change_option_;

  // Option to display in the select element without actually changing its
  // `last_on_change_option_`. This is introduced to be able to display
  // information on an element without leaking it to JavaScript. Reasons for
  // that could be previewing a value to be filled before getting explicit user
  // consent for going ahead and filling.
  Member<HTMLOptionElement> suggested_option_;

  Member<SelectType> select_type_;
  Member<SelectMutationObserver> descendants_observer_;
  Member<HTMLOptionElement> active_option_;

  // children_descendant_counts_map_ is a map from children of this select
  // element to the number of input and option elements which descend from that
  // child element. This is used in order to change the structure of the DOM in
  // the shadow root and to determine which slot each child node is slotted
  // into. The number of descendant inputs and options is used instead of just a
  // flag so that we know if there are any descendants of each type or not when
  // multiple are inserted or removed. As an optimization, children which
  // themselves are option or input elements are not included in this map.
  HeapHashMap<Member<Node>, DescendantCounts> children_descendant_counts_map_;

  TreeOrderedList<HTMLSelectedContentElement> descendant_selectedcontents_;
  TypeAhead type_ahead_;
  // list_items_ contains HTMLOptionElement, HTMLOptGroupElement, and
  // HTMLHRElement objects.
  mutable ListItems list_items_;
  // size_ is the display size of the select element which is generated from the
  // size attribute on this element.
  unsigned size_ = 0;
  // content_model_violations_count_ is incremented every time a descendant node
  // is added which violates the content model, and decremented every time such
  // a node is removed. It is only used when descendants_observer_ is
  // initialized.
  unsigned content_model_violations_count_ = 0U;
  // num_descendant_inputs_ is redundant with the sum of num_inputs in each
  // entry of children_descendant_counts_map_, and provides a way to quickly
  // determine whether there are any descendant input elements or not.
  unsigned num_descendant_inputs_ = 0;
  int index_to_select_on_cancel_ = -1;
  bool uses_menu_list_ = true;
  bool is_multiple_ = false;
  mutable bool should_recalc_list_items_ = false;
  // was_option_inserted_ is set to true the first time that OptionInserted is
  // called, and never gets set back to false again. It is used for parsing
  // <input> in <select>.
  bool was_option_inserted_ = false;
  // Tracks whether an update to all descendant <selectedcontent> elements has
  // been queued (when <option> or <selectedcontent> elements are inserted,
  // removed, or moved), so that multiple mutations coalesce into a single
  // update of all descendant <selectedcontent> elements.
  bool has_pending_selectedcontent_update_ = false;

  // Makes `option` match :active-option, scrolls it into view, and updates the
  // active descendant of the filtering input. Does nothing if `option` is null.
  void MoveActiveOptionTo(HTMLOptionElement* option);
  void NotifyAXActiveOptionChanged(HTMLInputElement* filtering_input = nullptr);

  friend class ListBoxSelectType;
  friend class MenuListSelectType;
  friend class SelectType;
  friend class HTMLSelectElementTest;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_FORMS_HTML_SELECT_ELEMENT_H_
