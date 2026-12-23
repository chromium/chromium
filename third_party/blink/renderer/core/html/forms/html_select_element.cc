/*
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies).
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2009, 2010, 2011 Apple Inc. All rights
 * reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved.
 * (http://www.torchmobile.com/)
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

#include "third_party/blink/renderer/core/html/forms/html_select_element.h"

#include "base/no_destructor.h"
#include "build/build_config.h"
#include "third_party/blink/public/mojom/input/focus_type.mojom-blink.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/strings/grit/blink_strings.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_htmlelement_long.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_htmloptgroupelement_htmloptionelement.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/attribute.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatch_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/events/scoped_event_queue.h"
#include "third_party/blink/renderer/core/dom/events/simulated_click_options.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/dom/node_lists_node_data.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/events/mouse_event.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/forms/form_controller.h"
#include "third_party/blink/renderer/core/html/forms/form_data.h"
#include "third_party/blink/renderer/core/html/forms/html_button_element.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_opt_group_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/forms/html_options_collection.h"
#include "third_party/blink/renderer/core/html/forms/html_selected_content_element.h"
#include "third_party/blink/renderer/core/html/forms/select_mutation_observer.h"
#include "third_party/blink/renderer/core/html/forms/select_type.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_hr_element.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/layout/flex/layout_flexible_box.h"
#include "third_party/blink/renderer/core/layout/hit_test_request.h"
#include "third_party/blink/renderer/core/layout/hit_test_result.h"
#include "third_party/blink/renderer/core/layout/layout_block_flow.h"
#include "third_party/blink/renderer/core/layout/layout_theme.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/spatial_navigation.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/text/platform_locale.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_to_number.h"
#include "ui/base/ui_base_features.h"

namespace blink {

using mojom::blink::FormControlType;

// https://html.spec.whatwg.org/#dom-htmloptionscollection-length
static const unsigned kMaxListItems = 100000;

// Default size when the multiple attribute is present but size attribute is
// absent.
const int kDefaultListBoxSize = 4;

HTMLSelectElement::HTMLSelectElement(Document& document)
    : HTMLFormControlElementWithState(html_names::kSelectTag, document),
      type_ahead_(this) {
  // Make sure SelectType is created after initializing |uses_menu_list_|.
  select_type_ = SelectType::Create(*this);
  SetHasCustomStyleCallbacks();
  EnsureUserAgentShadowRoot(SlotAssignmentMode::kManual);
}

HTMLSelectElement::~HTMLSelectElement() = default;

FormControlType HTMLSelectElement::FormControlType() const {
  return is_multiple_ ? FormControlType::kSelectMultiple
                      : FormControlType::kSelectOne;
}

const AtomicString& HTMLSelectElement::FormControlTypeAsString() const {
  static const base::NoDestructor<AtomicString> select_multiple(
      AtomicString::FromLiteral<"select-multiple">());
  static const base::NoDestructor<AtomicString> select_one(
      AtomicString::FromLiteral<"select-one">());
  return is_multiple_ ? *select_multiple : *select_one;
}

bool HTMLSelectElement::HasPlaceholderLabelOption() const {
  // The select element has no placeholder label option if it has an attribute
  // "multiple" specified or a display size of non-1.
  //
  // The condition "size() > 1" is not compliant with the HTML5 spec as of Dec
  // 3, 2010. "size() != 1" is correct.  Using "size() > 1" here because
  // size() may be 0 in WebKit.  See the discussion at
  // https://bugs.webkit.org/show_bug.cgi?id=43887
  //
  // "0 size()" happens when an attribute "size" is absent or an invalid size
  // attribute is specified.  In this case, the display size should be assumed
  // as the default.  The default display size is 1 for non-multiple select
  // elements, and 4 for multiple select elements.
  //
  // Finally, if size() == 0 and non-multiple, the display size can be assumed
  // as 1.
  if (IsMultiple() || size() > 1)
    return false;

  // TODO(tkent): This function is called in CSS selector matching. Using
  // listItems() might have performance impact.
  if (GetListItems().size() == 0)
    return false;

  auto* option_element = DynamicTo<HTMLOptionElement>(GetListItems()[0].Get());
  if (!option_element)
    return false;

  return option_element->value().empty();
}

String HTMLSelectElement::validationMessage() const {
  if (!willValidate())
    return String();
  if (CustomError())
    return CustomValidationMessage();
  if (ValueMissing()) {
    return GetLocale().QueryString(IDS_FORM_VALIDATION_VALUE_MISSING_SELECT);
  }
  return String();
}

bool HTMLSelectElement::ValueMissing() const {
  if (!IsRequired())
    return false;

  int first_selection_index = selectedIndex();

  // If a non-placeholder label option is selected (firstSelectionIndex > 0),
  // it's not value-missing.
  return first_selection_index < 0 ||
         (!first_selection_index && HasPlaceholderLabelOption());
}

String HTMLSelectElement::DefaultToolTip() const {
  if (Form() && Form()->NoValidate())
    return String();
  return validationMessage();
}

void HTMLSelectElement::SelectMultipleOptions(const Vector<int>& list_indices) {
  DCHECK(IsMultiple());

  HeapHashSet<Member<HTMLOptionElement>> old_selection;
  for (auto& option : GetOptionList()) {
    if (option.Selected()) {
      old_selection.insert(&option);
      option.SetSelectedState(false);
    }
  }

  bool has_new_selection = false;
  for (int list_index : list_indices) {
    if (auto* option = OptionAtListIndex(list_index)) {
      option->SetSelectedState(true);
      option->SetDirty(true);
      auto iter = old_selection.find(option);
      if (iter != old_selection.end())
        old_selection.erase(iter);
      else
        has_new_selection = true;
    }
  }

  select_type_->UpdateTextStyleAndContent();
  SetNeedsValidityCheck();
  if (has_new_selection || !old_selection.empty()) {
    UpdateSelectednessOfClonedOptions();
    DispatchInputEvent();
    DispatchChangeEvent();
  }
}

unsigned HTMLSelectElement::ListBoxSize() const {
  DCHECK(!UsesMenuList());
  const unsigned specified_size = size();
  if (specified_size >= 1)
    return specified_size;
  return kDefaultListBoxSize;
}

void HTMLSelectElement::UpdateUsesMenuList() {
  // Choose MenuList or ListBox the same regardless of the platform:
  // <select>                  MenuList (popup)
  // <select size=1>           MenuList (popup)
  // <select multiple size=1>  MenuList (popup)
  // <select multiple>         ListBox  (in-page)
  // <select size=4>           ListBox  (in-page)
  // <select multiple size=4>  ListBox  (in-page)
  if (is_multiple_) {
    // <select multiple> does not use MenuList by default. The author must
    // specify <select multiple size=1> to get MenuList.
    uses_menu_list_ =
        FastHasAttribute(html_names::kSizeAttr) ? size_ == 1 : false;
  } else {
    uses_menu_list_ = size_ <= 1;
  }
}

int HTMLSelectElement::ActiveSelectionEndListIndex() const {
  HTMLOptionElement* option = ActiveSelectionEnd();
  return option ? option->ListIndex() : -1;
}

HTMLOptionElement* HTMLSelectElement::ActiveSelectionEnd() const {
  return select_type_->ActiveSelectionEnd();
}

void HTMLSelectElement::add(
    const V8UnionHTMLOptGroupElementOrHTMLOptionElement* element,
    const V8UnionHTMLElementOrLong* before,
    ExceptionState& exception_state) {
  DCHECK(element);

  HTMLElement* element_to_insert = nullptr;
  switch (element->GetContentType()) {
    case V8UnionHTMLOptGroupElementOrHTMLOptionElement::ContentType::
        kHTMLOptGroupElement:
      element_to_insert = element->GetAsHTMLOptGroupElement();
      break;
    case V8UnionHTMLOptGroupElementOrHTMLOptionElement::ContentType::
        kHTMLOptionElement:
      element_to_insert = element->GetAsHTMLOptionElement();
      break;
  }

  HTMLElement* before_element = nullptr;
  ContainerNode* target_container = this;
  if (before) {
    switch (before->GetContentType()) {
      case V8UnionHTMLElementOrLong::ContentType::kHTMLElement:
        before_element = before->GetAsHTMLElement();
        break;
      case V8UnionHTMLElementOrLong::ContentType::kLong:
        before_element = options()->item(before->GetAsLong());
        if (before_element && before_element->parentNode()) {
          target_container = before_element->parentNode();
        }
        break;
    }
  }

  target_container->InsertBefore(element_to_insert, before_element,
                                 exception_state);
  SetNeedsValidityCheck();
}

void HTMLSelectElement::remove(int option_index) {
  if (HTMLOptionElement* option = item(option_index))
    option->remove(IGNORE_EXCEPTION_FOR_TESTING);
}

String HTMLSelectElement::Value() const {
  if (HTMLOptionElement* option = SelectedOption())
    return option->value();
  return "";
}

void HTMLSelectElement::setValueForBinding(const String& value) {
  String old_value = this->Value();
  bool was_autofilled = IsAutofilled();
  bool value_changed = old_value != value;
  SelectOptionByValue(value, false,
                      was_autofilled && !value_changed
                          ? WebAutofillState::kAutofilled
                          : WebAutofillState::kNotFilled);
  if (Page* page = GetDocument().GetPage(); page) {
    page->GetChromeClient().JavaScriptSetValue(*this, old_value, was_autofilled,
                                               value_changed);
  }
}

void HTMLSelectElement::SelectOptionByValue(const String& value,
                                            bool send_events,
                                            WebAutofillState autofill_state) {
  HTMLOptionElement* option = nullptr;
  // Find the option with value() matching the given parameter and make it the
  // current selection.
  for (auto& item : GetOptionList()) {
    if (item.value() == value) {
      option = &item;
      break;
    }
  }

  SelectOptionByElement(option, send_events, autofill_state);
}

void HTMLSelectElement::SelectOptionByElement(HTMLOptionElement* option,
                                              bool send_events,
                                              WebAutofillState autofill_state) {
  // Callers from outside of blink, such as autofill, may pass in an option
  // which script has since removed from this select. Selecting it would
  // corrupt this select's selection state, e.g. by marking a detached option
  // as selected while SelectedOption() returns nullptr. See
  // crbug.com/535975677.
  if (option && option->OwnerSelectElement() != this) {
    return;
  }
  HTMLOptionElement* previous_selected_option = SelectedOption();
  SetSuggestedOption(nullptr);
  SelectOptionFlags flags = kDeselectOtherOptionsFlag | kMakeOptionDirtyFlag;
  if (send_events)
    flags |= kDispatchInputAndChangeEventFlag;
  SelectOption(option, flags, autofill_state);

  if (send_events && previous_selected_option != option)
    select_type_->ListBoxOnChange();
}

void HTMLSelectElement::SetAutofillValue(
    const String& value,
    WebAutofillState autofill_state,
    IsSensitiveAutofillValue is_sensitive) {
  HTMLOptionElement* option = nullptr;
  for (auto& item : GetOptionList()) {
    if (item.value() == value) {
      option = &item;
      break;
    }
  }
  SetAutofillOption(option, autofill_state, is_sensitive);
}

void HTMLSelectElement::SetAutofillOption(
    HTMLOptionElement* option,
    WebAutofillState autofill_state,
    IsSensitiveAutofillValue is_sensitive) {
  if (option && option->OwnerSelectElement() != this) {
    return;
  }
  auto interacted_state = interacted_state_;
  // Set before dispatching input/change events so handlers (e.g., cloneNode)
  // observe the sensitive state, then re-assert after events in case a
  // listener reset or cleared the selection.
  SetSensitiveValueFilled(is_sensitive && option != nullptr);
  SelectOptionByElement(option, true, autofill_state);
  SetSensitiveValueFilled(is_sensitive && SelectedOption() != nullptr);
  interacted_state_ = interacted_state;
}

void HTMLSelectElement::SetAutofillState(WebAutofillState autofill_state) {
  if (autofill_state != WebAutofillState::kPreviewed) {
    SetSuggestedOption(nullptr);
  }
  HTMLFormControlElementWithState::SetAutofillState(autofill_state);
}

String HTMLSelectElement::SuggestedValue() const {
  return suggested_option_ ? suggested_option_->value() : "";
}

void HTMLSelectElement::SetSuggestedValue(const String& value) {
  if (value.IsNull()) {
    SetSuggestedOption(nullptr);
    return;
  }

  for (auto& option : GetOptionList()) {
    if (option.value() == value) {
      SetSuggestedOption(&option);
      return;
    }
  }

  SetSuggestedOption(nullptr);
}

void HTMLSelectElement::SetSuggestedOption(HTMLOptionElement* option) {
  // See the equivalent check in SelectOptionByElement().
  if (option && option->OwnerSelectElement() != this) {
    return;
  }
  if (suggested_option_ == option) {
    return;
  }
  suggested_option_ = option;
  SetAutofillState(option ? WebAutofillState::kPreviewed
                          : WebAutofillState::kNotFilled);

  select_type_->DidSetSuggestedOption(option);
  SetNeedsStyleRecalc(
      kLocalStyleChange,
      StyleChangeReasonForTracing::Create(style_change_reason::kControlValue));
}

bool HTMLSelectElement::IsPresentationAttribute(
    const QualifiedName& name) const {
  if (name == html_names::kAlignAttr) {
    // Don't map 'align' attribute. This matches what Firefox, Opera and IE do.
    // See http://bugs.webkit.org/show_bug.cgi?id=12072
    return false;
  }

  return HTMLFormControlElementWithState::IsPresentationAttribute(name);
}

namespace {

void MaybeUseCountMultipleSizeOne(HTMLSelectElement& select) {
  if (select.IsMultiple() && select.FastHasAttribute(html_names::kSizeAttr) &&
      select.size() == 1) {
    UseCounter::Count(select.GetDocument(), WebFeature::kSelectMultipleSizeOne);
  }
}

void LogOptionAndInputWarning(Node& node) {
  // TODO(crbug.com/402429384): Make this a DevTools issue in order to add a red
  // underline on the node in the elements panel.
  node.AddConsoleMessage(
      mojom::ConsoleMessageSource::kJavaScript,
      mojom::ConsoleMessageLevel::kWarning,
      "An <option> and an <input> were put inside the same child of a <select> "
      "element. In order to ensure accessibility, the <option> and <input> "
      "must be placed inside separate children of the <select> element.");
}

}  // namespace

void HTMLSelectElement::ParseAttribute(
    const AttributeModificationParams& params) {
  if (params.name == html_names::kSizeAttr) {
    unsigned old_size = size_;
    if (!ParseHTMLNonNegativeInteger(params.new_value, size_)) {
      size_ = 0;
    }
    SetNeedsValidityCheck();
    if (size_ != old_size) {
      ChangeRendering();
      UpdateUserAgentShadowTree(*UserAgentShadowRoot());
      UpdateMutationObserver();
      // The selection can't change if there are no children; this is a
      // common case during parsing.
      if (hasChildren()) {
        if (RuntimeEnabledFeatures::SelectedcontentSpec2Enabled()) {
          ResetSelectedness();
        } else {
          ResetToDefaultSelection();
        }
      }
      select_type_->UpdateTextStyleAndContent();
      select_type_->SaveListboxActiveSelection();
    }
    MaybeUseCountMultipleSizeOne(*this);
  } else if (params.name == html_names::kMultipleAttr) {
    ParseMultipleAttribute(params.new_value);
    MaybeUseCountMultipleSizeOne(*this);
  } else if (params.name == html_names::kAccesskeyAttr) {
    // FIXME: ignore for the moment.
    //
  } else if (params.name == html_names::kSelectedcontentelementAttr) {
    if (RuntimeEnabledFeatures::SelectedcontentelementAttributeEnabled()) {
      HTMLSelectedContentElement* old_selectedcontent =
          DynamicTo<HTMLSelectedContentElement>(
              getElementByIdIncludingDisconnected(*this, params.old_value));
      HTMLSelectedContentElement* new_selectedcontent =
          DynamicTo<HTMLSelectedContentElement>(
              getElementByIdIncludingDisconnected(*this, params.new_value));
      if (old_selectedcontent != new_selectedcontent && new_selectedcontent) {
        UpdateNewlyAssociatedSelectedcontent(*new_selectedcontent);
      }
    }
  } else {
    HTMLFormControlElementWithState::ParseAttribute(params);
  }
}

void HTMLSelectElement::DisabledAttributeChanged(DisabledChangedReason reason) {
  HTMLFormControlElementWithState::DisabledAttributeChanged(reason);
  for (auto& item : GetListItems()) {
    // This will unnecessarily call PseudoStateChanged on <hr> elements, but
    // that is preferable to checking whether the item is an option or
    // optgroup.
    item->PseudoStateChanged(CSSSelector::kPseudoDisabled);
    item->PseudoStateChanged(CSSSelector::kPseudoEnabled);
  }
}

bool HTMLSelectElement::MayTriggerVirtualKeyboard() const {
  return !IsAppearanceBase();
}

bool HTMLSelectElement::ShouldHaveFocusAppearance() const {
  // Don't draw focus ring for a select that has its popup open.
  if (PopupIsVisible())
    return false;

  return HTMLFormControlElementWithState::ShouldHaveFocusAppearance();
}

bool HTMLSelectElement::CanSelectAll() const {
  return !UsesMenuList();
}

// This method returns hard-coded layout object types in order to enforce flex
// layout despite the standardized inline-block display property.
LayoutObject* HTMLSelectElement::CreateLayoutObject(
    const ComputedStyle& style) {
  if (style.IsVerticalWritingMode()) {
    UseCounter::Count(GetDocument(), WebFeature::kVerticalFormControls);
  }

  if (SupportsBaseAppearance(style.EffectiveAppearance())) {
    // Don't hard code the layout object type for customizable select. The UA
    // stylesheet has flex or block in it and authors should be able to change
    // it if they want.
    return HTMLFormControlElementWithState::CreateLayoutObject(style);
  }

  if (UsesMenuList()) {
    return MakeGarbageCollected<LayoutFlexibleBox>(this);
  }
  return MakeGarbageCollected<LayoutBlockFlow>(this);
}

HTMLCollection* HTMLSelectElement::selectedOptions() {
  return EnsureCachedCollection<HTMLCollection>(kSelectedOptions);
}

HTMLOptionsCollection* HTMLSelectElement::options() {
  return EnsureCachedCollection<HTMLOptionsCollection>(kSelectOptions);
}

void HTMLSelectElement::OptionElementChildrenChanged(
    const HTMLOptionElement& option) {
  SetNeedsValidityCheck();

  if (option.Selected())
    select_type_->UpdateTextStyleAndContent();
  if (GetLayoutObject()) {
    if (AXObjectCache* cache =
            GetLayoutObject()->GetDocument().ExistingAXObjectCache())
      cache->ChildrenChanged(this);
  }
}

void HTMLSelectElement::AccessKeyAction(
    SimulatedClickCreationScope creation_scope) {
  Focus(FocusParams(FocusTrigger::kUserGesture));
  DispatchSimulatedClick(nullptr, creation_scope);
}

HTMLOptionElement* HTMLSelectElement::namedItem(const AtomicString& name) {
  return To<HTMLOptionElement>(options()->namedItem(name));
}

HTMLOptionElement* HTMLSelectElement::item(unsigned index) {
  return options()->item(index);
}

void HTMLSelectElement::SetOption(unsigned index,
                                  HTMLOptionElement* option,
                                  ExceptionState& exception_state) {
  int diff = index - length();
  // If we are adding options, we should check |index > maxListItems| first to
  // avoid integer overflow.
  if (index > length() && (index >= kMaxListItems ||
                           GetListItems().size() + diff + 1 > kMaxListItems)) {
    GetDocument().AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        ConsoleMessage::Source::kJavaScript, ConsoleMessage::Level::kWarning,
        Format(
            "Unable to expand the option list and set an option at index={}. "
            "The maximum allowed list length is {}.",
            index, kMaxListItems)));
    return;
  }
  auto* element =
      MakeGarbageCollected<V8UnionHTMLOptGroupElementOrHTMLOptionElement>(
          option);
  V8UnionHTMLElementOrLong* before = nullptr;
  // Out of array bounds? First insert empty dummies.
  if (diff > 0) {
    setLength(index, exception_state);
    if (exception_state.HadException())
      return;
    // Replace an existing entry?
  } else if (diff < 0) {
    if (auto* before_element = options()->item(index + 1))
      before = MakeGarbageCollected<V8UnionHTMLElementOrLong>(before_element);
    remove(index);
  }
  // Finally add the new element.
  EventQueueScope scope;
  add(element, before, exception_state);
  if (exception_state.HadException())
    return;
  if (diff >= 0 && option->Selected())
    OptionSelectionStateChanged(option, true);
}

void HTMLSelectElement::setLength(unsigned new_len,
                                  ExceptionState& exception_state) {
  // If we are adding options, we should check |index > maxListItems| first to
  // avoid integer overflow.
  if (new_len > length() &&
      (new_len > kMaxListItems ||
       GetListItems().size() + new_len - length() > kMaxListItems)) {
    GetDocument().AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        ConsoleMessage::Source::kJavaScript, ConsoleMessage::Level::kWarning,
        Format("Unable to expand the option list to length {}. "
               "The maximum allowed list length is {}.",
               new_len, kMaxListItems)));
    return;
  }
  int diff = length() - new_len;

  if (diff < 0) {  // Add dummy elements.
    do {
      AppendChild(MakeGarbageCollected<HTMLOptionElement>(GetDocument()),
                  exception_state);
      if (exception_state.HadException())
        break;
    } while (++diff);
  } else {
    // Removing children fires synchronous events, which might mutate the DOM
    // further, so we first copy out a list of elements that we intend to
    // remove then attempt to remove them one at a time.
    HeapVector<Member<HTMLOptionElement>> items_to_remove;
    size_t option_index = 0;
    for (auto& option : GetOptionList()) {
      if (option_index++ >= new_len) {
        DCHECK(option.parentNode());
        items_to_remove.push_back(&option);
      }
    }

    for (auto& item : items_to_remove) {
      if (item->parentNode())
        item->parentNode()->RemoveChild(item.Get(), exception_state);
    }
  }
  SetNeedsValidityCheck();
}

bool HTMLSelectElement::IsRequiredFormControl() const {
  return IsRequired();
}

HTMLOptionElement* HTMLSelectElement::OptionAtListIndex(int list_index) const {
  if (list_index < 0)
    return nullptr;
  const ListItems& items = GetListItems();
  if (static_cast<wtf_size_t>(list_index) >= items.size())
    return nullptr;
  return DynamicTo<HTMLOptionElement>(items[list_index].Get());
}

void HTMLSelectElement::SelectAll() {
  select_type_->SelectAll();
}

const HTMLSelectElement::ListItems& HTMLSelectElement::GetListItems() const {
  if (should_recalc_list_items_) {
    RecalcListItems();
  } else {
#if DCHECK_IS_ON()
    HeapVector<Member<HTMLElement>> items = list_items_;
    RecalcListItems();
    DCHECK(items == list_items_);
#endif
  }

  return list_items_;
}

void HTMLSelectElement::InvalidateSelectedItems() {
  if (HTMLCollection* collection =
          CachedCollection<HTMLCollection>(kSelectedOptions))
    collection->InvalidateCache();
}

void HTMLSelectElement::SetRecalcListItems() {
  // FIXME: This function does a bunch of confusing things depending on if it
  // is in the document or not.

  should_recalc_list_items_ = true;

  select_type_->MaximumOptionWidthMightBeChanged();
  if (!isConnected()) {
    if (HTMLOptionsCollection* collection =
            CachedCollection<HTMLOptionsCollection>(kSelectOptions))
      collection->InvalidateCache();
    InvalidateSelectedItems();
  }

  if (GetLayoutObject()) {
    if (AXObjectCache* cache =
            GetLayoutObject()->GetDocument().ExistingAXObjectCache())
      cache->ChildrenChanged(this);
  }
}

void HTMLSelectElement::RecalcListItems() const {
  TRACE_EVENT0("blink", "HTMLSelectElement::recalcListItems");
  list_items_.resize(0);

  should_recalc_list_items_ = false;

  HTMLOptGroupElement* current_ancestor_optgroup = nullptr;

  for (Element* current_element = ElementTraversal::FirstWithin(*this);
       current_element && list_items_.size() < kMaxListItems;) {
    auto* current_html_element = DynamicTo<HTMLElement>(current_element);
    bool skip_children = false;
    // Every element must go through the traversal below so that
    // current_ancestor_optgroup is cleared once its end is reached.
    if (!current_html_element) {
      // Not a list item, but HTML descendants can still be.
    } else if (IsA<HTMLSelectElement>(current_html_element)) {
      // If there is a nested <select>, then its descendant <option>s belong to
      // it, not this.
      skip_children = true;
    } else {
      // If the parser is allowed to have more than just <option>s and
      // <optgroup>s, then we need to iterate over all descendants.
      if (auto* current_optgroup =
              DynamicTo<HTMLOptGroupElement>(*current_html_element)) {
        if (current_ancestor_optgroup) {
          // For compat, don't look at descendants of a nested <optgroup>.
          skip_children = true;
        } else {
          current_ancestor_optgroup = current_optgroup;
          list_items_.push_back(current_html_element);
        }
      } else if (ShouldIgnoreDescendantsForElementTraversals(
                     current_html_element)) {
        skip_children = true;
      }

      if (IsA<HTMLHRElement>(current_html_element) ||
          IsA<HTMLOptionElement>(current_html_element)) {
        list_items_.push_back(current_html_element);
      }
    }

    Element* (*next_element_fn)(const Node&, const Node*) =
        &ElementTraversal::Next;
    if (skip_children) {
      next_element_fn = &ElementTraversal::NextSkippingChildren;
    }
    if (current_ancestor_optgroup) {
      // In order to keep current_ancestor_optgroup up to date, try traversing
      // to the next element within it. If we can't, then we have reached the
      // end of the optgroup and should set it to nullptr.
      auto* next_within_optgroup =
          next_element_fn(*current_element, current_ancestor_optgroup);
      if (!next_within_optgroup) {
        current_ancestor_optgroup = nullptr;
        current_element = next_element_fn(*current_element, this);
      } else {
        current_element = next_within_optgroup;
      }
    } else {
      current_element = next_element_fn(*current_element, this);
    }
  }
}

bool HTMLSelectElement::ResetToDefaultSelection(ResetReason reason) {
  // https://html.spec.whatwg.org/C/#ask-for-a-reset
  if (IsMultiple()) {
    return false;
  }
  HTMLOptionElement* first_enabled_option = nullptr;
  HTMLOptionElement* last_selected_option = nullptr;
  bool did_change = false;
  // We can't use HTMLSelectElement::options here because this function is
  // called in Node::insertedInto and Node::removedFrom before invalidating
  // node collections.
  for (auto& option : GetOptionList()) {
    if (option.Selected()) {
      if (last_selected_option) {
        last_selected_option->SetSelectedState(false);
        did_change = true;
      }
      last_selected_option = &option;
    }
    if (!first_enabled_option && !option.IsDisabledFormControl()) {
      first_enabled_option = &option;
      if (reason == kResetReasonSelectedOptionRemoved) {
        // There must be no selected OPTIONs.
        break;
      }
    }
  }
  if (!last_selected_option && size_ <= 1 &&
      (!first_enabled_option ||
       (first_enabled_option && !first_enabled_option->Selected()))) {
    SelectOptionFlags flags = 0;
    if (RuntimeEnabledFeatures::SelectedcontentSpec2Enabled()) {
      flags = kDontUpdateSelectedcontentFlag;
      if (reason != kResetReasonSelectedOptionRemoved) {
        flags |= kDeselectOtherOptionsFlag;
      }
    } else {
      if (reason == kResetReasonSelectedOptionRemoved) {
        flags = kDontUpdateSelectedcontentFlag;
      } else if (reason == kResetReasonOptionInsertedOrRemoved) {
        flags = kDeselectOtherOptionsFlag | kDontUpdateSelectedcontentFlag;
      } else {
        flags = kDeselectOtherOptionsFlag;
      }
    }
    SelectOption(first_enabled_option, flags);
    last_selected_option = first_enabled_option;
    // If first_enabled_option is null, that means we are going from no selected
    // option to no selected option, so did_change should stay false.
    if (!RuntimeEnabledFeatures::SelectedcontentSpec2Enabled() ||
        first_enabled_option) {
      did_change = true;
    }
  }
  if (did_change)
    SetNeedsValidityCheck();
  last_on_change_option_ = last_selected_option;
  return did_change;
}

void HTMLSelectElement::ResetSelectedness() {
  CHECK(RuntimeEnabledFeatures::SelectedcontentSpec2Enabled());
  if (ResetToDefaultSelection()) {
    UpdateSelectedcontentsAfterSelectionChange();
  }
}

HTMLOptionElement* HTMLSelectElement::SelectedOption() const {
  for (auto& option : GetOptionList()) {
    if (option.Selected()) {
      return &option;
    }
  }
  return nullptr;
}

bool HTMLSelectElement::IsInDialogMode() const {
  if (!IsAppearanceBase()) {
    return false;
  }

  if (RuntimeEnabledFeatures::FilterableSelectEnabled() &&
      num_descendant_inputs_) {
    // When there is an <input> inside of this select, the picker should be
    // mapped as a dialog and there will be a separate element in the
    // ShadowRoot which is mapped as a listbox which holds the options.
    return true;
  }

  return content_model_violations_count_;
}

void HTMLSelectElement::IncreaseContentModelViolationCount() {
  DCHECK(IsAppearanceBase());
  bool dialog_mode_changed = !content_model_violations_count_;
  ++content_model_violations_count_;
  if (dialog_mode_changed) {
    UseCounter::Count(GetDocument(),
                      WebFeature::kCustomizableSelectBadContentModel);
    if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
      cache->MarkElementDirty(this);
    }
  }
}

void HTMLSelectElement::DecreaseContentModelViolationCount() {
  DCHECK(IsAppearanceBase());
  bool dialog_mode_changed = content_model_violations_count_ == 1;
  if (content_model_violations_count_ > 0U) {
    --content_model_violations_count_;
  }
  if (dialog_mode_changed) {
    if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
      cache->MarkElementDirty(this);
    }
  }
}

int HTMLSelectElement::selectedIndex() const {
  unsigned index = 0;

  // Return the number of the first option selected.
  for (auto& option : GetOptionList()) {
    if (option.Selected()) {
      return index;
    }
    ++index;
  }

  return -1;
}

void HTMLSelectElement::setSelectedIndex(int index) {
  SelectOption(item(index), kDeselectOtherOptionsFlag | kMakeOptionDirtyFlag);
}

int HTMLSelectElement::SelectedListIndex() const {
  int index = 0;
  for (const auto& item : GetListItems()) {
    auto* option_element = DynamicTo<HTMLOptionElement>(item.Get());
    if (option_element && option_element->Selected())
      return index;
    ++index;
  }
  return -1;
}

bool HTMLSelectElement::HasSuggestedValueForCanvas() const {
  return suggested_option_ || IsPreviewed();
}

void HTMLSelectElement::ClearSuggestedValueForCanvas() {
  SetSuggestedOption(nullptr);
  // The element may be previewed without a suggested option, e.g. if the
  // previewed value matches none of the options. End that preview too, so that
  // whether `:autofill` stops matching doesn't reveal whether the previewed
  // value is one of the options.
  if (IsPreviewed()) {
    SetAutofillState(WebAutofillState::kNotFilled);
  }
}

void HTMLSelectElement::OptionSelectionStateChanged(HTMLOptionElement* option,
                                                    bool option_is_selected) {
  DCHECK_EQ(option->OwnerSelectElement(), this);
  if (option_is_selected) {
    SelectOption(option, IsMultiple() ? 0 : kDeselectOtherOptionsFlag);
  } else if (!UsesMenuList() || IsMultiple()) {
    HTMLOptionElement* option_to_select = nullptr;
    if (RuntimeEnabledFeatures::SelectedcontentSpec2Enabled() &&
        !IsMultiple()) {
      option_to_select = SelectedOption();
    }
    SelectOption(option_to_select,
                 IsMultiple() ? 0 : kDeselectOtherOptionsFlag);
  } else {
    ResetToDefaultSelection();
    if (RuntimeEnabledFeatures::SelectedcontentSpec2Enabled()) {
      UpdateSelectedcontentsAfterSelectionChange();
    }
  }
}

bool HTMLSelectElement::ChildrenChangedAllChildrenRemovedNeedsList() const {
  return true;
}

void HTMLSelectElement::OptionInserted(HTMLOptionElement& option,
                                       Node* nearest_ancestor_select_child,
                                       bool option_is_selected) {
  DCHECK_EQ(option.OwnerSelectElement(), this);
  SetRecalcListItems();
  bool did_change = false;
  if (option_is_selected) {
    SelectOption(&option, kDontUpdateSelectedcontentFlag |
                              (IsMultiple() ? 0 : kDeselectOtherOptionsFlag));
  } else if (!last_on_change_option_) {
    // The newly added option is not selected and we do not already have a
    // selected option. We should re-run the selection algorithm if there is a
    // chance that the newly added option can become the selected option.
    // However, we should not re-run the algorithm if either of these is true:
    //
    // 1. The new option is disabled because disabled options can never be
    // selected.
    // 2. The size attribute is greater than 1 because the HTML spec does not
    // mention a default value for that case.
    //
    // https://html.spec.whatwg.org/multipage/form-elements.html#selectedness-setting-algorithm
    if (size_ <= 1 && !option.IsDisabledFormControl()) {
      did_change = ResetToDefaultSelection(kResetReasonOptionInsertedOrRemoved);
    }
  }
  // The selectedcontent elements of a multi-select hold a clone of every
  // option, so they need to be updated when any option is inserted.
  const bool clones_all_options =
      IsMultiple() && RuntimeEnabledFeatures::SelectedcontentMultipleEnabled();
  if (RuntimeEnabledFeatures::SelectedcontentSpec3Enabled() &&
      option.isConnected() &&
      (option_is_selected || did_change || clones_all_options)) {
    QueueSelectedcontentUpdate();
  }
  SetNeedsValidityCheck();
  select_type_->ClearLastOnChangeSelection();

  was_option_inserted_ = true;

  if (RuntimeEnabledFeatures::FilterableSelectEnabled()) {
    CountedElementInserted(&option, nearest_ancestor_select_child);
  }

  if (!GetDocument().IsActive())
    return;

  GetDocument()
      .GetFrame()
      ->GetPage()
      ->GetChromeClient()
      .SelectFieldOptionsChanged(*this);
}

void HTMLSelectElement::QueueSelectedcontentUpdate() {
  DCHECK(RuntimeEnabledFeatures::SelectedcontentSpec3Enabled());
  if (IsMultiple() &&
      RuntimeEnabledFeatures::SelectedcontentMultipleEnabled() &&
      !IsFinishedParsingChildren()) {
    // While a multi-select is being parsed, nothing is cloned and no
    // microtasks are queued. FinishParsingChildren() clones all of the options
    // at once instead.
    return;
  }
  if (has_pending_selectedcontent_update_ ||
      !HasDescendantSelectedcontentElements()) {
    return;
  }
  has_pending_selectedcontent_update_ = true;
  GetDocument().GetAgent().event_loop()->EnqueueMicrotask(
      BindOnce(&HTMLSelectElement::PerformPendingSelectedcontentUpdate,
               WrapWeakPersistent(this)));
}

void HTMLSelectElement::PerformPendingSelectedcontentUpdate() {
  DCHECK(RuntimeEnabledFeatures::SelectedcontentSpec3Enabled());
  if (!has_pending_selectedcontent_update_) {
    return;
  }
  if (IsMultiple() &&
      RuntimeEnabledFeatures::SelectedcontentMultipleEnabled()) {
    CloneAllOptionsIntoSelectedcontents();
    return;
  }
  UpdateSelectedcontentsAfterSelectionChange();
}

void HTMLSelectElement::UpdateSelectedcontentsAfterSelectionChange() {
  if (IsMultiple()) {
    UpdateSelectednessOfClonedOptions();
    return;
  }
  has_pending_selectedcontent_update_ = false;
  if (HasDescendantSelectedcontentElements()) {
    // Calling SelectedOption may be expensive, so we should avoid doing it
    // unless there are actually any selectedcontent elements to update. Using
    // last_on_change_option_ would probably be better, but I'm not sure if it's
    // guaranteed to be up to date here.
    CloneSelectedOptionIntoSelectedcontents(SelectedOption());
  }
}

void HTMLSelectElement::OptionRemoved(HTMLOptionElement& option,
                                      Node* nearest_ancestor_select_child) {
  SetRecalcListItems();

  if (!RuntimeEnabledFeatures::SelectedcontentSpec2Enabled() &&
      option.Selected() && !descendant_selectedcontents_.IsEmpty()) {
    GetDocument().GetAgent().event_loop()->EnqueueMicrotask(
        BindOnce(&HTMLSelectElement::UpdateSelectedcontentsAfterSelectionChange,
                 WrapWeakPersistent(this)));
  }

  bool did_change = false;
  if (!IsMultiple()) {
    if (option.Selected()) {
      did_change = ResetToDefaultSelection(kResetReasonSelectedOptionRemoved);
    } else if (!last_on_change_option_) {
      did_change = ResetToDefaultSelection(kResetReasonOptionInsertedOrRemoved);
    }
  }

  if (RuntimeEnabledFeatures::SelectedcontentSpec3Enabled()) {
    // The selectedcontent elements of a multi-select hold a clone of every
    // option, so they need to be updated when any option is removed.
    const bool clones_all_options =
        IsMultiple() &&
        RuntimeEnabledFeatures::SelectedcontentMultipleEnabled();
    if (option.Selected() || did_change || clones_all_options) {
      QueueSelectedcontentUpdate();
    }
  } else if (RuntimeEnabledFeatures::SelectedcontentSpec2Enabled() &&
             (option.Selected() || did_change) &&
             HasDescendantSelectedcontentElements()) {
    GetDocument().GetAgent().event_loop()->EnqueueMicrotask(
        BindOnce(&HTMLSelectElement::UpdateSelectedcontentsAfterSelectionChange,
                 WrapWeakPersistent(this)));
  }
  if (last_on_change_option_ == &option)
    last_on_change_option_.Clear();
  select_type_->OptionRemoved(option);
  // The autofill preview should be closed/ended and we should stop matching
  // `:autofill` when any option is removed because only doing so when a
  // specific option is removed could reveal to the page which option is being
  // suggested to the user. Similarly, also end a preview without a suggested
  // option, e.g. if the previewed value matches none of the options, so that
  // whether `:autofill` stops matching doesn't reveal whether the previewed
  // value is one of the options.
  if (suggested_option_)
    SetSuggestedOption(nullptr);
  if (IsPreviewed() || option.Selected()) {
    SetAutofillState(WebAutofillState::kNotFilled);
  }
  if (SensitiveValueFilled() && !SelectedOption()) {
    SetSensitiveValueFilled(false);
  }
  SetNeedsValidityCheck();
  select_type_->ClearLastOnChangeSelection();

  if (RuntimeEnabledFeatures::FilterableSelectEnabled()) {
    CountedElementRemoved(&option, nearest_ancestor_select_child);
    if (active_option_ == &option) {
      active_option_ = nullptr;
      NotifyAXActiveOptionChanged();
    }
  }

  if (!GetDocument().IsActive())
    return;

  GetDocument()
      .GetFrame()
      ->GetPage()
      ->GetChromeClient()
      .SelectFieldOptionsChanged(*this);
}

void HTMLSelectElement::OptGroupInsertedOrRemoved(
    HTMLOptGroupElement& optgroup) {
  SetRecalcListItems();
  SetNeedsValidityCheck();
  select_type_->ClearLastOnChangeSelection();
}

void HTMLSelectElement::HrInsertedOrRemoved(HTMLHRElement& hr) {
  SetRecalcListItems();
  select_type_->ClearLastOnChangeSelection();
}

// TODO(tkent): This function is not efficient.  It contains multiple O(N)
// operations. crbug.com/577989.
void HTMLSelectElement::SelectOption(HTMLOptionElement* element,
                                     SelectOptionFlags flags,
                                     WebAutofillState autofill_state) {
  TRACE_EVENT0("blink", "HTMLSelectElement::selectOption");

  bool should_update_popup = false;

  SetAutofillState(element ? autofill_state : WebAutofillState::kNotFilled);

  if (element) {
    if (!element->Selected())
      should_update_popup = true;
    // skip_mutation_observer_update is set to true here because
    // last_on_change_option_ isn't set to the new option element yet, which
    // results in a DCHECK being hit in MenuListSelectType::OptionToBeShown when
    // copying the option's text content to this select element's InnerElement
    // which requires that SelectedOption() matches last_on_change_option_.
    // Instead, UpdateMutationObserver is explicitly called after
    // DidSelectOption later in this method.
    element->SetSelectedState(true, /*skip_mutation_observer_update=*/true);
    if (flags & kMakeOptionDirtyFlag)
      element->SetDirty(true);
  }

  // DeselectItemsWithoutValidation() is O(N).
  if (flags & kDeselectOtherOptionsFlag)
    should_update_popup |= DeselectItemsWithoutValidation(element);

  if (SensitiveValueFilled() && !SelectedOption()) {
    SetSensitiveValueFilled(false);
  }

  if (!(flags & kDontUpdateSelectedcontentFlag)) {
    if (IsMultiple()) {
      UpdateSelectednessOfClonedOptions();
    } else {
      CloneSelectedOptionIntoSelectedcontents(element);
    }
  }

  // Note that DidSelectOption fires change events, which can invoke script
  // and then change the selected option again.
  select_type_->DidSelectOption(element, flags, should_update_popup);

  if (element) {
    // Now that last_on_change_option_ has been updated by DidSelectOption, we
    // can update the select's MutationObserver and update text.
    element->UpdateMutationObserver(/*in_style_recalc=*/false);
  }

  NotifyFormStateChanged();
  if (GetDocument().IsActive()) {
    GetDocument()
        .GetPage()
        ->GetChromeClient()
        .DidChangeSelectionInSelectControl(*this);
  }

  // We set the Autofilled state again because setting the autofill value
  // triggers JavaScript events and the site may override the autofilled
  // value, which resets the autofill state. Even if the website modifies the
  // from control element's content during the autofill operation, we want the
  // state to show as as autofilled.
  SetAutofillState(element ? autofill_state : WebAutofillState::kNotFilled);
}

void HTMLSelectElement::SelectOptionFromPopoverPickerOrListbox(
    HTMLOptionElement* option) {
  if (!UsesMenuList() || IsMultiple()) {
    option->SetSelectedState(!option->Selected());
    option->SetDirty(true);
    if (!IsMultiple()) {
      // TODO(crbug.com/357649033): Consider using last_on_change_option_ to
      // avoid needing to iterate options here. It currently only works for
      // MenuList selects. Also consider using DeselectItemsWithoutValidation().
      for (HTMLOptionElement& option_from_list : GetOptionList()) {
        if (option != option_from_list) {
          option_from_list.SetSelectedState(false);
        }
      }
    }
    if (SensitiveValueFilled() && !SelectedOption()) {
      SetSensitiveValueFilled(false);
    }
    SetNeedsValidityCheck();
    if (UsesMenuList()) {
      last_on_change_option_ = SelectedOption();
    }
    if (!IsMultiple()) {
      CloneSelectedOptionIntoSelectedcontents(option->Selected() ? option
                                                                 : nullptr);
    } else if (RuntimeEnabledFeatures::SelectedcontentMultipleEnabled()) {
      UpdateSelectednessOfClonedOptions();
    }
    select_type_->UpdateTextStyleAndContent();
    DispatchInputEvent();
    DispatchChangeEvent();
  } else {
    SelectOptionByPopup(option);
    HidePopup(SelectPopupHideBehavior::kNormal);
  }
}

bool HTMLSelectElement::DispatchFocusEvent(
    Element* old_focused_element,
    mojom::blink::FocusType type,
    InputDeviceCapabilities* source_capabilities) {
  // Save the selection so it can be compared to the new selection when
  // dispatching change events during blur event dispatch.
  if (UsesMenuList())
    select_type_->SaveLastSelection();
  return HTMLFormControlElementWithState::DispatchFocusEvent(
      old_focused_element, type, source_capabilities);
}

void HTMLSelectElement::DispatchBlurEvent(
    Element* new_focused_element,
    mojom::blink::FocusType type,
    InputDeviceCapabilities* source_capabilities) {
  type_ahead_.ResetSession();
  select_type_->DidBlur();
  HTMLFormControlElementWithState::DispatchBlurEvent(new_focused_element, type,
                                                     source_capabilities);
}

// Returns true if selection state of any OPTIONs is changed.
bool HTMLSelectElement::DeselectItemsWithoutValidation(
    HTMLOptionElement* exclude_element) {
  if (!IsMultiple() && UsesMenuList() && last_on_change_option_ &&
      last_on_change_option_ != exclude_element) {
    last_on_change_option_->SetSelectedState(false);
    return true;
  }
  bool did_update_selection = false;
  for (auto& option : GetOptionList()) {
    if (&option == exclude_element) {
      continue;
    }
    if (!option.OwnerSelectElement()) {
      continue;
    }
    if (option.Selected()) {
      did_update_selection = true;
    }
    option.SetSelectedState(false);
  }
  return did_update_selection;
}

FormControlState HTMLSelectElement::SaveFormControlState() const {
  const ListItems& items = GetListItems();
  wtf_size_t length = items.size();
  FormControlState state;
  for (wtf_size_t i = 0; i < length; ++i) {
    auto* option = DynamicTo<HTMLOptionElement>(items[i].Get());
    if (!option || !option->Selected())
      continue;
    state.Append(option->value());
    state.Append(String::Number(i));
    if (!IsMultiple())
      break;
  }
  return state;
}

wtf_size_t HTMLSelectElement::SearchOptionsForValue(
    const String& value,
    wtf_size_t list_index_start,
    wtf_size_t list_index_end) const {
  const ListItems& items = GetListItems();
  wtf_size_t loop_end_index = std::min(items.size(), list_index_end);
  for (wtf_size_t i = list_index_start; i < loop_end_index; ++i) {
    auto* option_element = DynamicTo<HTMLOptionElement>(items[i].Get());
    if (!option_element)
      continue;
    if (option_element->value() == value)
      return i;
  }
  return kNotFound;
}

void HTMLSelectElement::RestoreFormControlState(const FormControlState& state) {
  RecalcListItems();

  const ListItems& items = GetListItems();
  wtf_size_t items_size = items.size();
  if (items_size == 0)
    return;

  SelectOption(nullptr, kDeselectOtherOptionsFlag);

  // The saved state should have at least one value and an index.
  DCHECK_GE(state.ValueSize(), 2u);
  if (!IsMultiple()) {
    unsigned index = StringToUintLoose(state[1]).value_or(0);
    HTMLOptionElement* option_element =
        index < items_size ? DynamicTo<HTMLOptionElement>(items[index].Get())
                           : nullptr;
    if (option_element && option_element->value() == state[0]) {
      option_element->SetSelectedState(true);
      option_element->SetDirty(true);
      last_on_change_option_ = option_element;
    } else {
      wtf_size_t found_index = SearchOptionsForValue(state[0], 0, items_size);
      if (found_index != kNotFound) {
        option_element = To<HTMLOptionElement>(items[found_index].Get());
        option_element->SetSelectedState(true);
        option_element->SetDirty(true);
        last_on_change_option_ = option_element;
      } else {
        // If we couldn't restore any option, then reset to default selection
        // instead of leaving this select in a broken state where no option is
        // selected. See http://crbug.com/41360677
        ResetToDefaultSelection();
        option_element = nullptr;
      }
    }
    CloneSelectedOptionIntoSelectedcontents(last_on_change_option_);
  } else {
    wtf_size_t start_index = 0;
    for (wtf_size_t i = 0; i < state.ValueSize(); i += 2) {
      const String& value = state[i];
      const unsigned index = StringToUintLoose(state[i + 1]).value_or(0);
      HTMLOptionElement* option_element =
          index < items_size ? DynamicTo<HTMLOptionElement>(items[index].Get())
                             : nullptr;
      if (option_element && option_element->value() == value) {
        option_element->SetSelectedState(true);
        option_element->SetDirty(true);
        start_index = index + 1;
      } else {
        wtf_size_t found_index =
            SearchOptionsForValue(value, start_index, items_size);
        if (found_index == kNotFound)
          found_index = SearchOptionsForValue(value, 0, start_index);
        if (found_index == kNotFound)
          continue;
        option_element = To<HTMLOptionElement>(items[found_index].Get());
        option_element->SetSelectedState(true);
        option_element->SetDirty(true);
        start_index = found_index + 1;
      }
    }
    UpdateSelectednessOfClonedOptions();
  }

  SetNeedsValidityCheck();
  select_type_->UpdateTextStyleAndContent();
}

void HTMLSelectElement::ParseMultipleAttribute(const AtomicString& value) {
  bool old_multiple = is_multiple_;
  HTMLOptionElement* old_selected_option = SelectedOption();
  is_multiple_ = !value.IsNull();
  SetNeedsValidityCheck();
  ChangeRendering();
  UpdateUserAgentShadowTree(*UserAgentShadowRoot());
  UpdateMutationObserver();
  // Restore selectedIndex after changing the multiple flag to preserve
  // selection as single-line and multi-line has different defaults.
  if (old_multiple != is_multiple_) {
    // Preserving the first selection is compatible with Firefox and
    // WebKit. However Edge seems to "ask for a reset" simply.  As of 2016
    // March, the HTML specification says nothing about this.
    if (old_selected_option) {
      // Clear last_on_change_option_ in order to disable an optimization in
      // DeselectItemsWithoutValidation().
      last_on_change_option_ = nullptr;
      SelectOption(old_selected_option, kDeselectOtherOptionsFlag);
    } else {
      bool did_change = ResetToDefaultSelection();
      if (RuntimeEnabledFeatures::SelectedcontentSpec2Enabled() &&
          (did_change ||
           RuntimeEnabledFeatures::SelectedcontentMultipleEnabled())) {
        UpdateSelectedcontentsAfterSelectionChange();
      }
    }
    if (is_multiple_ &&
        RuntimeEnabledFeatures::SelectedcontentMultipleEnabled()) {
      // Changing the selectedness of options only updates the selectedness of
      // their existing clones, so the options have to be cloned when this
      // element starts being a multi-select.
      CloneAllOptionsIntoSelectedcontents();
    }
  }
  select_type_->UpdateTextStyleAndContent();
}

void HTMLSelectElement::UpdateMutationObserver() {
  if (isConnected() && IsAppearanceBase()) {
    if (!descendants_observer_) {
      descendants_observer_ =
          MakeGarbageCollected<SelectMutationObserver>(*this);
    }
  } else if (descendants_observer_) {
    descendants_observer_->Disconnect();
    descendants_observer_ = nullptr;
  }
}

void HTMLSelectElement::AppendToFormData(FormData& form_data) {
  const AtomicString& name = GetName();
  if (name.empty())
    return;

  for (auto& option : GetOptionList()) {
    if (option.Selected() && !option.IsDisabledFormControl()) {
      form_data.AppendFromElement(name, option.value());
    }
  }
}

void HTMLSelectElement::ResetImpl() {
  for (auto& option : GetOptionList()) {
    // skip_mutation_observer_update is set to true here because
    // last_on_change_option_ isn't updated until ResetToDefaultSelection()
    // below, and updating the MutationObserver of a newly selected option
    // copies its text into the InnerElement, which hits a DCHECK in
    // MenuListSelectType::OptionToBeShown because SelectedOption() doesn't
    // match last_on_change_option_ yet. Instead, UpdateMutationObserver is
    // explicitly called for each option after ResetToDefaultSelection().
    option.SetSelectedState(option.FastHasAttribute(html_names::kSelectedAttr),
                            /*skip_mutation_observer_update=*/true);
    option.SetDirty(false);
  }
  ResetToDefaultSelection();
  for (auto& option : GetOptionList()) {
    option.UpdateMutationObserver(/*in_style_recalc=*/false);
  }
  if (RuntimeEnabledFeatures::SelectedcontentSpec2Enabled()) {
    UpdateSelectedcontentsAfterSelectionChange();
  }
  select_type_->UpdateTextStyleAndContent();
  SetNeedsValidityCheck();
  HTMLFormControlElementWithState::ResetImpl();
}

bool HTMLSelectElement::PopupIsVisible() const {
  return select_type_->PopupIsVisible();
}

int HTMLSelectElement::ListIndexForOption(const HTMLOptionElement& option) {
  const ListItems& items = GetListItems();
  wtf_size_t length = items.size();
  for (wtf_size_t i = 0; i < length; ++i) {
    if (items[i].Get() == &option)
      return i;
  }
  return -1;
}

AutoscrollController* HTMLSelectElement::GetAutoscrollController() const {
  if (Page* page = GetDocument().GetPage())
    return &page->GetAutoscrollController();
  return nullptr;
}

LayoutBox* HTMLSelectElement::AutoscrollBox() {
  return !UsesMenuList() ? GetLayoutBox() : nullptr;
}

void HTMLSelectElement::StopAutoscroll() {
  if (!IsDisabledFormControl())
    select_type_->HandleMouseRelease();
}

void HTMLSelectElement::DefaultEventHandler(Event& event) {
  if (!GetLayoutObject())
    return;

  if (event.type() == event_type_names::kClick ||
      event.type() == event_type_names::kChange ||
      event.type() == event_type_names::kKeydown) {
    SetUserHasEditedTheField();
  }

  if (IsDisabledFormControl()) {
    HTMLFormControlElementWithState::DefaultEventHandler(event);
    return;
  }

  if (select_type_->DefaultEventHandler(event)) {
    event.SetDefaultHandled();
    return;
  }

  if (auto* keyboard_event = DynamicTo<KeyboardEvent>(event)) {
    if (TypeAhead::ShouldHandleKeyboardEvent(*keyboard_event)) {
      TypeAheadFind(*keyboard_event);
      event.SetDefaultHandled();
      return;
    }
  }
  HTMLFormControlElementWithState::DefaultEventHandler(event);
}

bool HTMLSelectElement::HasActivationBehavior() const {
  if (RuntimeEnabledFeatures::SelectLabelClickOpensPickerEnabled()) {
    return true;
  }
  return HTMLFormControlElementWithState::HasActivationBehavior();
}

void HTMLSelectElement::RunActivationBehavior(
    Event& event,
    EventDispatchHandlingState* handling_state) {
  // Open the picker when clicking a <label> element associated with this
  // <select>. HTMLLabelElement::DefaultEventHandlerInternal forwards clicks to
  // its control via DispatchSimulatedClick(&evt), which dispatches a click
  // event whose UnderlyingEvent() is set to the <label>'s click event (whereas
  // direct mouse clicks on the <select> are already handled on mousedown and
  // have a null UnderlyingEvent() on their click event).
  const auto* mouse_event = DynamicTo<MouseEvent>(event);
  if (RuntimeEnabledFeatures::SelectLabelClickOpensPickerEnabled() &&
      !event.defaultPrevented() && !event.DefaultHandled() &&
      event.type() == event_type_names::kClick && mouse_event &&
      mouse_event->button() ==
          static_cast<int16_t>(WebPointerProperties::Button::kLeft) &&
      event.isTrusted() && event.UnderlyingEvent()) {
    GetDocument().UpdateStyleAndLayoutTree();
    if (UsesMenuList() && GetLayoutObject() && !IsDisabledFormControl()) {
      select_type_->ShowPicker();
      event.SetDefaultHandled();
      return;
    }
  }
  HTMLFormControlElementWithState::RunActivationBehavior(event, handling_state);
}

void HTMLSelectElement::ChildrenChanged(const ChildrenChange& change) {
  HTMLFormControlElementWithState::ChildrenChanged(change);
  bool button_changed = false;
  if (change.type ==
      ChildrenChangeType::kFinishedBuildingDocumentFragmentTree) {
    for (Node& node : NodeTraversal::ChildrenOf(*this)) {
      if (IsA<HTMLButtonElement>(node)) {
        button_changed = true;
      }
    }
  } else if (change.type == ChildrenChangeType::kElementInserted) {
    if (IsA<HTMLButtonElement>(change.sibling_changed)) {
      button_changed = true;
    }
  } else if (change.type == ChildrenChangeType::kElementRemoved) {
    if (IsA<HTMLButtonElement>(change.sibling_changed)) {
      button_changed = true;
    } else if (auto* option =
                   DynamicTo<HTMLOptionElement>(change.sibling_changed);
               option && !GetDocument().IsNodeBeingAtomicallyMoved(*option)) {
      // OptionRemoved is normally called in HTMLOptionElement::RemovedFrom,
      // but as a direct child we call OptionRemoved here in order to avoid
      // https://issues.chromium.org/issues/444330901. For atomic moves,
      // HTMLOptionElement::RemovedFrom already called OptionRemoved() before
      // re-insertion.
      OptionRemoved(*option, option);
    }
  } else if (change.type == ChildrenChangeType::kAllChildrenRemoved) {
    for (Node* node : change.removed_nodes) {
      if (IsA<HTMLButtonElement>(node)) {
        button_changed = true;
      } else if (auto* option = DynamicTo<HTMLOptionElement>(node)) {
        // See comment in kElementRemoved case.
        OptionRemoved(*option, option);
      }
    }
  }

  if (button_changed) {
    PseudoStateChanged(CSSSelector::kPseudoSelectHasSlottedButton);
  }
}

HTMLOptionElement* HTMLSelectElement::LastSelectedOption() const {
  const ListItems& items = GetListItems();
  for (wtf_size_t i = items.size(); i;) {
    if (HTMLOptionElement* option = OptionAtListIndex(--i)) {
      if (option->Selected())
        return option;
    }
  }
  return nullptr;
}

int HTMLSelectElement::IndexOfSelectedOption() const {
  return SelectedListIndex();
}

int HTMLSelectElement::OptionCount() const {
  return GetListItems().size();
}

String HTMLSelectElement::OptionAtIndex(int index) const {
  if (HTMLOptionElement* option = OptionAtListIndex(index)) {
    if (!option->IsDisabledFormControl())
      return option->DisplayLabel();
  }
  return String();
}

void HTMLSelectElement::TypeAheadFind(const KeyboardEvent& event) {
  int index = type_ahead_.HandleEvent(
      event, event.charCode(),
      TypeAhead::kMatchPrefix | TypeAhead::kCycleFirstChar);
  if (index < 0) {
    return;
  }

  HTMLOptionElement* option_at_index = OptionAtListIndex(index);

  const bool customizable_select_popup =
      PickerIsPopover() && select_type_->PopupIsVisible();
  const bool customizable_select_in_page =
      !UsesMenuList() && IsAppearanceBase();

  if (customizable_select_popup || customizable_select_in_page) {
    option_at_index->Focus(FocusParams(FocusTrigger::kScript));
    return;
  }

  SelectOption(option_at_index, kDeselectOtherOptionsFlag |
                                    kMakeOptionDirtyFlag |
                                    kDispatchInputAndChangeEventFlag);

  select_type_->ListBoxOnChange();
}

void HTMLSelectElement::SelectOptionByAccessKey(HTMLOptionElement* option) {
  // First bring into focus the list box.
  if (!IsFocused())
    AccessKeyAction(SimulatedClickCreationScope::kFromUserAgent);

  if (!option || option->OwnerSelectElement() != this)
    return;
  EventQueueScope scope;
  // https://html.spec.whatwg.org/multipage/interactive-elements.html#option-command
  // Toggle the option in a select with multiple, otherwise pick it.
  if (IsMultiple() && UsesMenuList()) {
    SelectOptionFromPopoverPickerOrListbox(option);
  } else if (IsMultiple()) {
    if (option->Selected()) {
      option->SetSelectedState(false);
      UpdateSelectednessOfClonedOptions();
    } else {
      SelectOption(option, kDispatchInputAndChangeEventFlag);
    }
  } else {
    SelectOption(option,
                 kDispatchInputAndChangeEventFlag | kDeselectOtherOptionsFlag);
  }
  option->SetDirty(true);

  // Whether the option was selected or de-selected, we need to set it as the
  // active descendant by calling SetListBoxActiveSelection here. Otherwise,
  // screen readers will unexpectedly move their cursor to another option.
  select_type_->SetListBoxActiveSelection(option);

  select_type_->ListBoxOnChange();
  select_type_->ScrollToSelection();
}

unsigned HTMLSelectElement::length() const {
  return GetOptionList().size();
}

void HTMLSelectElement::FinishParsingChildren() {
  HTMLFormControlElementWithState::FinishParsingChildren();
  if (RuntimeEnabledFeatures::SelectedcontentMultipleEnabled() &&
      IsMultiple()) {
    CloneAllOptionsIntoSelectedcontents();
  }
  if (UsesMenuList())
    return;
  select_type_->ScrollToOption(SelectedOption());
  if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache())
    cache->ListboxActiveIndexChanged(this);
}

IndexedPropertySetterResult HTMLSelectElement::AnonymousIndexedSetter(
    unsigned index,
    HTMLOptionElement* value,
    ExceptionState& exception_state) {
  if (!value) {  // undefined or null
    remove(index);
    return IndexedPropertySetterResult::kIntercepted;
  }
  SetOption(index, value, exception_state);
  return IndexedPropertySetterResult::kIntercepted;
}

bool HTMLSelectElement::IsInteractiveContent() const {
  return true;
}

FocusgroupFlags HTMLSelectElement::NativeArrowKeyAxes() const {
  // Select elements use arrow keys for option navigation (up/down and
  // left/right both cycle through options in Chromium).
  return FocusgroupFlags::kInline | FocusgroupFlags::kBlock;
}

void HTMLSelectElement::Trace(Visitor* visitor) const {
  visitor->Trace(list_items_);
  visitor->Trace(last_on_change_option_);
  visitor->Trace(suggested_option_);
  visitor->Trace(active_option_);
  visitor->Trace(children_descendant_counts_map_);
  visitor->Trace(descendant_selectedcontents_);
  visitor->Trace(select_type_);
  visitor->Trace(descendants_observer_);
  visitor->Trace(type_ahead_);
  HTMLFormControlElementWithState::Trace(visitor);
  TypeAheadDataSource::Trace(visitor);
}

void HTMLSelectElement::DidAddUserAgentShadowRoot(ShadowRoot& root) {
  UpdateUserAgentShadowTree(root);
  select_type_->UpdateTextStyleAndContent();
}

void HTMLSelectElement::ManuallyAssignSlots() {
  select_type_->ManuallyAssignSlots();
}

void HTMLSelectElement::UpdateUserAgentShadowTree(ShadowRoot& root) {
  // Remove all children of the ShadowRoot so that select_type_ can set it up
  // however it wants.
  Node* node = root.firstChild();
  while (node) {
    auto* will_be_removed = node;
    node = node->nextSibling();
    will_be_removed->remove();
  }
  select_type_->CreateShadowSubtree(root);
}

Element& HTMLSelectElement::InnerElement() const {
  return select_type_->InnerElement();
}

AXObject* HTMLSelectElement::PopupRootAXObject() const {
  return select_type_->PopupRootAXObject();
}

HTMLOptionElement* HTMLSelectElement::SpatialNavigationFocusedOption() {
  return select_type_->SpatialNavigationFocusedOption();
}

String HTMLSelectElement::ItemText(const Element& element) const {
  String item_string;
  if (auto* optgroup = DynamicTo<HTMLOptGroupElement>(element))
    item_string = optgroup->GroupLabelText();
  else if (auto* option = DynamicTo<HTMLOptionElement>(element))
    item_string = option->TextIndentedToRespectGroupLabel();

  if (const auto* layout_object = GetLayoutObject()) {
    return layout_object->Style().ApplyTextTransform(item_string);
  }
  return item_string;
}

bool HTMLSelectElement::ItemIsDisplayNone(Element& element,
                                          bool ensure_style) const {
  if (auto* option = DynamicTo<HTMLOptionElement>(element))
    return option->IsDisplayNone(ensure_style);
  const ComputedStyle* style = ItemComputedStyle(element);
  return !style || style->Display() == EDisplay::kNone;
}

const ComputedStyle* HTMLSelectElement::ItemComputedStyle(
    Element& element) const {
  return element.GetComputedStyle();
}

LayoutUnit HTMLSelectElement::ClientPaddingLeft() const {
  DCHECK(UsesMenuList());
  auto* this_box = GetLayoutBox();
  if (!this_box || !InnerElement().GetLayoutBox()) {
    return LayoutUnit();
  }
  LayoutTheme& theme = LayoutTheme::GetTheme();
  const ComputedStyle& style = this_box->Style();
  int inner_padding =
      style.IsLeftToRightDirection()
          ? theme.PopupInternalPaddingStart(style)
          : theme.PopupInternalPaddingEnd(GetDocument().GetFrame(), style);
  return this_box->PaddingOutsets().left + inner_padding;
}

LayoutUnit HTMLSelectElement::ClientPaddingRight() const {
  DCHECK(UsesMenuList());
  auto* this_box = GetLayoutBox();
  if (!this_box || !InnerElement().GetLayoutBox()) {
    return LayoutUnit();
  }
  LayoutTheme& theme = LayoutTheme::GetTheme();
  const ComputedStyle& style = this_box->Style();
  int inner_padding =
      style.IsLeftToRightDirection()
          ? theme.PopupInternalPaddingEnd(GetDocument().GetFrame(), style)
          : theme.PopupInternalPaddingStart(style);
  return this_box->PaddingOutsets().right + inner_padding;
}

void HTMLSelectElement::PopupDidHide() {
  select_type_->PopupDidHide();
}

void HTMLSelectElement::SetIndexToSelectOnCancel(int list_index) {
  index_to_select_on_cancel_ = list_index;
  select_type_->UpdateTextStyleAndContent();
}

HTMLOptionElement* HTMLSelectElement::OptionToBeShown() const {
  DCHECK(!IsMultiple());
  return select_type_->OptionToBeShown();
}

void HTMLSelectElement::SelectOptionByPopup(int list_index) {
  SelectOptionByPopup(OptionAtListIndex(list_index));
}

void HTMLSelectElement::SelectOptionByPopup(HTMLOptionElement* option) {
  DCHECK(UsesMenuList());
  // Check to ensure a page navigation has not occurred while the popup was
  // up.
  Document& doc = GetDocument();
  if (&doc != doc.GetFrame()->GetDocument())
    return;

  SetIndexToSelectOnCancel(-1);

  // Bail out if this index is already the selected one, to avoid running
  // unnecessary JavaScript that can mess up autofill when there is no actual
  // change (see https://bugs.webkit.org/show_bug.cgi?id=35256 and
  // <rdar://7467917>).  The selectOption function does not behave this way,
  // possibly because other callers need a change event even in cases where
  // the selected option is not change.
  if (option == SelectedOption())
    return;
  SelectOption(option, kDeselectOtherOptionsFlag | kMakeOptionDirtyFlag |
                           kDispatchInputAndChangeEventFlag);
}

void HTMLSelectElement::PopupDidCancel() {
  if (index_to_select_on_cancel_ >= 0)
    SelectOptionByPopup(index_to_select_on_cancel_);
}

void HTMLSelectElement::ProvisionalSelectionChanged(unsigned list_index) {
  SetIndexToSelectOnCancel(list_index);
}

void HTMLSelectElement::ShowPopup() {
  select_type_->ShowPopup(PopupMenu::kOther);
}

void HTMLSelectElement::HidePopup(SelectPopupHideBehavior behavior) {
  select_type_->HidePopup(behavior);
}

PopupMenu* HTMLSelectElement::PopupForTesting() const {
  return select_type_->PopupForTesting();
}

void HTMLSelectElement::DidRecalcStyle(const StyleRecalcChange change) {
  HTMLFormControlElementWithState::DidRecalcStyle(change);
  if (auto* style = GetComputedStyle()) {
    if (style->EffectiveAppearance() == AppearanceValue::kNone) {
      UseCounter::Count(GetDocument(),
                        WebFeature::kSelectElementAppearanceNone);
    }
  }
  select_type_->DidRecalcStyle(change);
  UpdateMutationObserver();
}

void HTMLSelectElement::AttachLayoutTree(AttachContext& context) {
  HTMLFormControlElementWithState::AttachLayoutTree(context);
  // The call to UpdateTextStyle() needs to go after the call through
  // to the base class's AttachLayoutTree() because that can sometimes do a
  // close on the LayoutObject.
  select_type_->UpdateTextStyle();

  if (const ComputedStyle* style = GetComputedStyle()) {
    if (style->Visibility() != EVisibility::kHidden) {
      if (IsMultiple())
        UseCounter::Count(GetDocument(), WebFeature::kSelectElementMultiple);
      else
        UseCounter::Count(GetDocument(), WebFeature::kSelectElementSingle);
    }
  }
}

void HTMLSelectElement::DetachLayoutTree(DetachReason reason) {
  HTMLFormControlElementWithState::DetachLayoutTree(reason);
  select_type_->DidDetachLayoutTree();
}

void HTMLSelectElement::RemovedFrom(ContainerNode& insertion_point) {
  // Disconnect the descendants observer on the way out of the document.
  // Otherwise any mutation records it still has queued will be delivered
  // after the select is detached, and the DCHECK(IsAppearanceBase()) in
  // IncreaseContentModelViolationCount() will fire -- a detached element
  // has no computed style, so IsAppearanceBase() returns false.
  UpdateMutationObserver();
  HTMLFormControlElementWithState::RemovedFrom(insertion_point);
}

void HTMLSelectElement::ResetTypeAheadSessionForTesting() {
  type_ahead_.ResetSession();
}

void HTMLSelectElement::CloneNonAttributePropertiesFrom(const Element& source,
                                                        NodeCloningData& data) {
  const auto& source_element = static_cast<const HTMLSelectElement&>(source);
  interacted_state_ = source_element.interacted_state_;
  HTMLFormControlElementWithState::CloneNonAttributePropertiesFrom(source,
                                                                   data);
}

void HTMLSelectElement::ChangeRendering() {
  select_type_->DidDetachLayoutTree();
  bool old_uses_menu_list = UsesMenuList();
  UpdateUsesMenuList();
  if (UsesMenuList() != old_uses_menu_list) {
    select_type_->WillBeDestroyed();
    select_type_ = SelectType::Create(*this);
    PseudoStateChanged(CSSSelector::kPseudoListBox);
  }
  if (!InActiveDocument())
    return;
  SetForceReattachLayoutTree();
  SetNeedsStyleRecalc(kLocalStyleChange, StyleChangeReasonForTracing::Create(
                                             style_change_reason::kControl));
}

const ComputedStyle* HTMLSelectElement::OptionStyle() const {
  return select_type_->OptionStyle();
}

// Show the option list for this select element.
// https://html.spec.whatwg.org/multipage/input.html#dom-select-showpicker
void HTMLSelectElement::showPicker(ExceptionState& exception_state) {
  Document& document = GetDocument();
  LocalFrame* frame = document.GetFrame();
  // In cross-origin iframes it should throw a "SecurityError" DOMException
  if (frame) {
    if (!frame->IsSameOrigin()) {
      exception_state.ThrowSecurityError(
          "showPicker() called from cross-origin iframe.");
      return;
    }
  }

  if (IsDisabledFormControl()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "showPicker() cannot "
                                      "be used on immutable controls.");
    return;
  }

  if (!LocalFrame::HasTransientUserActivation(frame)) {
    exception_state.ThrowDOMException(DOMExceptionCode::kNotAllowedError,
                                      "showPicker() requires user activation.");
    return;
  }

  document.UpdateStyleAndLayout(DocumentUpdateReason::kJavaScript);
  if (DisplayLockUtilities::LockedAncestorPreventingPaint(*this) ||
      !GetLayoutBox()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kNotSupportedError,
        "showPicker() requires the select is rendered.");
    return;
  }

  if (!RuntimeEnabledFeatures::PopupWidgetRequiresUserActivationEnabled()) {
    LocalFrame::ConsumeTransientUserActivation(frame);
  }
  select_type_->ShowPicker();
  if (RuntimeEnabledFeatures::PopupWidgetRequiresUserActivationEnabled()) {
    LocalFrame::ConsumeTransientUserActivation(frame);
  }
}

bool HTMLSelectElement::IsValidBuiltinCommand(HTMLElement& invoker,
                                              CommandEventType command) {
  bool parent_is_valid =
      HTMLFormControlElementWithState::IsValidBuiltinCommand(invoker, command);
  if (!RuntimeEnabledFeatures::HTMLCommandActionsV2Enabled()) {
    return parent_is_valid;
  }
  return parent_is_valid || command == CommandEventType::kShowPicker;
}

bool HTMLSelectElement::HandleCommandInternal(HTMLElement& invoker,
                                              CommandEventType command,
                                              UIEvent* activate_event) {
  CHECK(IsValidBuiltinCommand(invoker, command));

  if (HTMLFormControlElementWithState::HandleCommandInternal(invoker, command,
                                                             activate_event)) {
    return true;
  }

  if (command != CommandEventType::kShowPicker) {
    return false;
  }

  // Step 1. If this is not mutable, then return.
  if (IsDisabledFormControl()) {
    return false;
  }

  // Step 2. If this's relevant settings object's origin is not same origin with
  // this's relevant settings object's top-level origin, [...], then return.
  Document& document = GetDocument();
  LocalFrame* frame = document.GetFrame();
  if (frame && !frame->IsSameOrigin()) {
    String message = "Select cannot be invoked from cross-origin iframe.";
    document.AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::ConsoleMessageSource::kJavaScript,
        mojom::ConsoleMessageLevel::kWarning, message));
    return false;
  }

  // If this's relevant global object does not have transient
  // activation, then return.
  if (!LocalFrame::HasTransientUserActivation(frame)) {
    String message = "Select cannot be invoked without a user gesture.";
    document.AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::ConsoleMessageSource::kJavaScript,
        mojom::ConsoleMessageLevel::kWarning, message));
    return false;
  }

  document.UpdateStyleAndLayout(DocumentUpdateReason::kJavaScript);
  if (DisplayLockUtilities::LockedAncestorPreventingPaint(*this) ||
      !GetLayoutBox()) {
    String message = "Select cannot be invoked when not being rendered.";
    document.AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::ConsoleMessageSource::kJavaScript,
        mojom::ConsoleMessageLevel::kWarning, message));
    return false;
  }

  // Step 3. ... show the picker, if applicable, for this.
  select_type_->ShowPicker();

  return true;
}

HTMLButtonElement* HTMLSelectElement::SlottedButton() const {
  return select_type_->SlottedButton();
}

// static
bool HTMLSelectElement::IsSlottedButton(const Node* node) {
  if (auto* button = DynamicTo<HTMLButtonElement>(node)) {
    if (auto* select = DynamicTo<HTMLSelectElement>(button->parentNode())) {
      return button == select->SlottedButton();
    }
  }
  return false;
}

HTMLElement* HTMLSelectElement::PopoverPickerElement() const {
  return select_type_->PopoverPickerElement();
}

// static
bool HTMLSelectElement::IsPopoverPickerElement(const Node* node) {
  if (auto* element = DynamicTo<Element>(node)) {
    return IsPopoverPickerElement(element);
  }
  return false;
}

// static
bool HTMLSelectElement::IsPopoverPickerElement(const Element* element) {
  if (auto* root = DynamicTo<ShadowRoot>(element->parentNode())) {
    return IsA<HTMLSelectElement>(root->host()) &&
           element->ShadowPseudoId() == shadow_element_names::kPickerSelect;
  }
  return false;
}

bool HTMLSelectElement::IsAppearanceBasePicker() const {
  return select_type_->IsAppearanceBasePicker();
}

bool HTMLSelectElement::PickerIsPopover() const {
  return select_type_->PickerIsPopover();
}

void HTMLSelectElement::SetIsAppearanceBasePickerForDisplayNone(bool value) {
  select_type_->SetIsAppearanceBasePickerForDisplayNone(value);
}

void HTMLSelectElement::SelectedContentElementInserted(
    HTMLSelectedContentElement* inserted_selectedcontent) {
  DCHECK(!descendant_selectedcontents_.Contains(inserted_selectedcontent));
  descendant_selectedcontents_.Add(inserted_selectedcontent);
}

void HTMLSelectElement::SelectedContentElementRemoved(
    HTMLSelectedContentElement* removed_selectedcontent) {
  descendant_selectedcontents_.Remove(removed_selectedcontent);
}

bool HTMLSelectElement::HasDescendantSelectedcontentElements() const {
  return !descendant_selectedcontents_.IsEmpty();
}

HTMLSelectElement::SelectAutofillPreviewElement*
HTMLSelectElement::GetAutofillPreviewElement() const {
  return select_type_->GetAutofillPreviewElement();
}

HTMLSelectElement::SelectAutofillPreviewElement::SelectAutofillPreviewElement(
    Document& document,
    HTMLSelectElement* select)
    : HTMLDivElement(document), select_(select) {
  CHECK(select_);
  SetHasCustomStyleCallbacks();
}

const ComputedStyle*
HTMLSelectElement::SelectAutofillPreviewElement::CustomStyleForLayoutObject(
    const StyleRecalcContext& style_recalc_context) {
  HTMLElement* button = select_->SlottedButton();
  if (!button) {
    button = select_;
  }
  if (!button || !button->GetComputedStyle()) {
    return HTMLDivElement::CustomStyleForLayoutObject(style_recalc_context);
  }

  const ComputedStyle& button_style = button->ComputedStyleRef();
  const ComputedStyle* original_style =
      OriginalStyleForLayoutObject(style_recalc_context);
  ComputedStyleBuilder style_builder(*original_style);
  if (button_style.HasAuthorBorderRadius()) {
    style_builder.SetBorderBottomLeftRadius(
        button_style.BorderBottomLeftRadius());
    style_builder.SetBorderBottomRightRadius(
        button_style.BorderBottomRightRadius());
    style_builder.SetBorderTopLeftRadius(button_style.BorderTopLeftRadius());
    style_builder.SetBorderTopRightRadius(button_style.BorderTopRightRadius());
  }
  if (button_style.HasAuthorBorder()) {
    style_builder.SetBorderColorFrom(button_style);

    style_builder.SetBorderBottomWidth(button_style.BorderBottomWidth());
    style_builder.SetBorderLeftWidth(button_style.BorderLeftWidth());
    style_builder.SetBorderRightWidth(button_style.BorderRightWidth());
    style_builder.SetBorderTopWidth(button_style.BorderTopWidth());

    style_builder.SetBorderBottomStyle(button_style.BorderBottomStyle());
    style_builder.SetBorderLeftStyle(button_style.BorderLeftStyle());
    style_builder.SetBorderRightStyle(button_style.BorderRightStyle());
    style_builder.SetBorderTopStyle(button_style.BorderTopStyle());
  }

  return style_builder.TakeStyle();
}

void HTMLSelectElement::SelectAutofillPreviewElement::Trace(
    Visitor* visitor) const {
  visitor->Trace(select_);
  HTMLDivElement::Trace(visitor);
}

HTMLSelectedContentElement* HTMLSelectElement::selectedContentElement() const {
  if (!RuntimeEnabledFeatures::SelectedcontentelementAttributeEnabled()) {
    return nullptr;
  }
  return DynamicTo<HTMLSelectedContentElement>(
      GetElementAttribute(html_names::kSelectedcontentelementAttr));
}

void HTMLSelectElement::setSelectedContentElement(
    HTMLSelectedContentElement* new_selectedcontent) {
  if (!RuntimeEnabledFeatures::SelectedcontentelementAttributeEnabled()) {
    return;
  }
  auto* old_selectedcontent = selectedContentElement();
  SetElementAttribute(html_names::kSelectedcontentelementAttr,
                      new_selectedcontent);

  if (old_selectedcontent != new_selectedcontent && new_selectedcontent) {
    UpdateNewlyAssociatedSelectedcontent(*new_selectedcontent);
  }
}

void HTMLSelectElement::CloneSelectedOptionIntoSelectedcontents(
    HTMLOptionElement* selected_option) {
  has_pending_selectedcontent_update_ = false;
  CHECK(!IsMultiple());
  // SelectedOption() can be slow, so callers are required to pass it in, and
  // we have a DCHECK() that they did so correctly.
  DCHECK_EQ(selected_option, SelectedOption());

  // Selectedcontent elements should not be updated during insertion or
  // removal steps for security reasons, and these script and event
  // dispatching checks should correspond to those cases.
  DCHECK(!ScriptForbiddenScope::IsScriptForbidden());
#if DCHECK_IS_ON()
  DCHECK(!EventDispatchForbiddenScope::IsEventDispatchForbidden());
#endif

  VectorOf<HTMLSelectedContentElement> enabled_selectedcontents;
  for (HTMLSelectedContentElement* selectedcontent :
       descendant_selectedcontents_) {
    if (!selectedcontent->IsDisabled()) {
      enabled_selectedcontents.push_back(selectedcontent);
    }
  }
  for (HTMLSelectedContentElement* selectedcontent : enabled_selectedcontents) {
    selectedcontent->CloneContentsFromOptionElement(selected_option);
  }
  if (RuntimeEnabledFeatures::SelectedcontentelementAttributeEnabled()) {
    if (auto* attr_selectedcontent = selectedContentElement()) {
      attr_selectedcontent->CloneContentsFromOptionElement(selected_option);
    }
  }
}

void HTMLSelectElement::UpdateSelectednessOfClonedOptions() {
  CHECK(IsMultiple());
  if (!RuntimeEnabledFeatures::SelectedcontentMultipleEnabled()) {
    has_pending_selectedcontent_update_ = false;
    return;
  }
  // This doesn't replace the clones of the options, so a pending update which
  // will clone the options is left pending.
  for (HTMLSelectedContentElement* selectedcontent :
       descendant_selectedcontents_) {
    selectedcontent->UpdateClonedOptionSelectedStates();
  }
}

void HTMLSelectElement::CloneAllOptionsIntoSelectedcontents() {
  if (!RuntimeEnabledFeatures::SelectedcontentMultipleEnabled() ||
      !IsMultiple()) {
    return;
  }
  has_pending_selectedcontent_update_ = false;
  // While this element is being parsed, FinishParsingChildren() clones the
  // options once the parser is done with them.
  if (!IsFinishedParsingChildren()) {
    return;
  }
  VectorOf<HTMLSelectedContentElement> enabled_selectedcontents;
  for (HTMLSelectedContentElement* selectedcontent :
       descendant_selectedcontents_) {
    if (!selectedcontent->IsDisabled()) {
      enabled_selectedcontents.push_back(selectedcontent);
    }
  }
  for (HTMLSelectedContentElement* selectedcontent : enabled_selectedcontents) {
    // Replacing the children of a selectedcontent element can run script, such
    // as the unload handler of an iframe which the author put inside of it or
    // the blur handler of a focused element which gets removed, and that script
    // can remove the multiple attribute.
    // TODO(crbug.com/483769482): Replace this with a CHECK if removing nodes
    // ever stops being able to synchronously run script.
    if (!IsMultiple()) {
      return;
    }
    selectedcontent->CloneMultipleOptionsFromSelectElement(*this);
  }
}

void HTMLSelectElement::UpdateNewlyAssociatedSelectedcontent(
    HTMLSelectedContentElement& selectedcontent) {
  DCHECK(RuntimeEnabledFeatures::SelectedcontentelementAttributeEnabled() ||
         descendant_selectedcontents_.Contains(&selectedcontent));
  if (IsMultiple()) {
    if (!RuntimeEnabledFeatures::SelectedcontentMultipleEnabled()) {
      return;
    }
    if (descendant_selectedcontents_.Contains(&selectedcontent)) {
      // The options of a multi-select are cloned into all of its descendant
      // selectedcontent elements at once by the pending update.
      QueueSelectedcontentUpdate();
    } else {
      selectedcontent.CloneMultipleOptionsFromSelectElement(*this);
    }
  } else {
    selectedcontent.CloneContentsFromOptionElement(SelectedOption());
  }
}

// static
HTMLSelectElement::SelectOptgroupDatalist
HTMLSelectElement::WalkAncestorsForRelatedParts(const Element& element) {
  HTMLOptGroupElement* ancestor_optgroup = nullptr;
  ContainerNode* last_ancestor = nullptr;
  const bool track_select_child =
      RuntimeEnabledFeatures::FilterableSelectEnabled();
  if (track_select_child) {
    last_ancestor = const_cast<Element*>(&element);
  }
  for (ContainerNode* ancestor = element.parentNode(); ancestor;
       ancestor = ancestor->parentNode()) {
    if (IsA<HTMLOptionElement>(ancestor)) {
      // Elements nested inside of an <option> are not associated with the
      // <select>.
      return {.optgroup = ancestor_optgroup};
    } else if (RuntimeEnabledFeatures::SelectedcontentMultipleEnabled() &&
               IsA<HTMLSelectedContentElement>(ancestor)) {
      // Elements nested inside of a <selectedcontent> are clones and are not
      // associated with the <select>.
      return {.optgroup = ancestor_optgroup};
    } else if (auto* new_ancestor_optgroup =
                   DynamicTo<HTMLOptGroupElement>(ancestor)) {
      if (ancestor_optgroup || IsA<HTMLOptGroupElement>(element)) {
        // Doubly-nested <optgroup>s and their descendants are not <select>
        // associated.
        return {.optgroup = ancestor_optgroup};
      }
      ancestor_optgroup = new_ancestor_optgroup;
    } else if (IsA<HTMLHRElement>(ancestor)) {
      // Descendants of <hr> elements are not <select> associated.
      return {.optgroup = ancestor_optgroup};
    } else if (auto* datalist = DynamicTo<HTMLDataListElement>(ancestor)) {
      // Descendants of <datalist> elements are not <select> associated.
      return {.optgroup = ancestor_optgroup, .datalist = datalist};
    } else if (auto* select = DynamicTo<HTMLSelectElement>(ancestor)) {
      return {.select = select,
              .optgroup = ancestor_optgroup,
              .select_child = last_ancestor};
    }
    if (track_select_child) {
      last_ancestor = ancestor;
    }
  }
  return {.optgroup = ancestor_optgroup};
}

void HTMLSelectElement::InputInserted(HTMLInputElement* input,
                                      Node* nearest_ancestor_select_child) {
  CountedElementInserted(input, nearest_ancestor_select_child);
  // We only need to change the shadow root when going from no input elements to
  // some input elements, hence the == 1 check here.
  if (num_descendant_inputs_ == 1) {
    UpdateUserAgentShadowTree(*UserAgentShadowRoot());
    PseudoStateChanged(CSSSelector::kPseudoSelectContainsInput);
  }
}

void HTMLSelectElement::InputRemoved(HTMLInputElement* input,
                                     Node* nearest_ancestor_select_child) {
  CountedElementRemoved(input, nearest_ancestor_select_child);
  if (!num_descendant_inputs_) {
    UpdateUserAgentShadowTree(*UserAgentShadowRoot());
    PseudoStateChanged(CSSSelector::kPseudoSelectContainsInput);
  }
}

void HTMLSelectElement::CountedElementInserted(
    HTMLElement* element,
    Node* nearest_ancestor_select_child) {
  CHECK(RuntimeEnabledFeatures::FilterableSelectEnabled());
  CHECK_EQ(nearest_ancestor_select_child->parentNode(), this);

  if (nearest_ancestor_select_child == element) {
    if (IsA<HTMLInputElement>(element)) {
      num_descendant_inputs_++;
    }
  } else {
    auto insert_result = children_descendant_counts_map_.insert(
        nearest_ancestor_select_child, DescendantCounts{0, 0});
    if (IsA<HTMLInputElement>(element)) {
      insert_result.stored_value->value.num_inputs++;
      num_descendant_inputs_++;
    } else {
      CHECK(IsA<HTMLOptionElement>(element));
      insert_result.stored_value->value.num_options++;
    }
    if (insert_result.stored_value->value.num_options &&
        insert_result.stored_value->value.num_inputs) {
      LogOptionAndInputWarning(*element);
    }
  }

  // Since slotting may change based on whether each child node contains a
  // descendant input elements and option elements, we need to recalc slot
  // assignment when such descendants are changed.
  if (num_descendant_inputs_) {
    UserAgentShadowRoot()->SetNeedsAssignmentRecalc();
  }
}

void HTMLSelectElement::CountedElementRemoved(
    HTMLElement* element,
    Node* nearest_ancestor_select_child) {
  CHECK(RuntimeEnabledFeatures::FilterableSelectEnabled());
  CHECK(!nearest_ancestor_select_child->parentNode() ||
        nearest_ancestor_select_child->parentNode() == this);

  if (nearest_ancestor_select_child == element) {
    if (IsA<HTMLInputElement>(element)) {
      CHECK_GT(num_descendant_inputs_, 0u);
      num_descendant_inputs_--;
    }
  } else {
    auto it =
        children_descendant_counts_map_.find(nearest_ancestor_select_child);
    CHECK_NE(it, children_descendant_counts_map_.end());
    if (IsA<HTMLInputElement>(element)) {
      CHECK_GT(it->value.num_inputs, 0u);
      it->value.num_inputs--;
      CHECK_GT(num_descendant_inputs_, 0u);
      num_descendant_inputs_--;
    } else {
      CHECK_GT(it->value.num_options, 0u);
      it->value.num_options--;
    }
    if (it->value.num_inputs == 0 && it->value.num_options == 0) {
      children_descendant_counts_map_.erase(it);
    }
  }

  // See comment on SetNeedsAssignmentRecalc in CountedElementInserted.
  if (num_descendant_inputs_) {
    UserAgentShadowRoot()->SetNeedsAssignmentRecalc();
  }
}

unsigned HTMLSelectElement::NumDescendantInputs() const {
  // Ideally we would add some DCHECK-only code here which makes sure that the
  // sum of num_inputs of each value in children_descendant_counts_map_ matches
  // num_descendant_inputs_, but unfortunately it runs so slowly that it causes
  // some tests to time out on DCHECK builds.
  return num_descendant_inputs_;
}

HTMLElement* HTMLSelectElement::ListBoxForFilter() const {
  if (HTMLDivElement* listbox = select_type_->ShadowListBox()) {
    return listbox;
  }
  if (!UsesMenuList()) {
    return const_cast<HTMLSelectElement*>(this);
  }
  return nullptr;
}

FocusableState HTMLSelectElement::SupportsFocus(
    UpdateBehavior update_behavior) const {
  // Run SupportsFocus from the parent class first so it can do a style update
  // if appropriate, which we will make use of here.
  FocusableState superclass_focusable =
      HTMLFormControlElementWithState::SupportsFocus(update_behavior);
  if (!UsesMenuList() && IsAppearanceBase()) {
    // In this case, the child option elements are focusable and keyboard
    // navigating to this element should just go straight to the options. Call
    // HTMLElement::SupportsFocus instead of
    // HTMLFormControlElement::SupportsFocus because the HTMLFormControlElement
    // one will just make it focusable again.
    // TODO(crbug.com/357649033): solicit feedback about this behavior.
    return IsDisabledFormControl()
               ? FocusableState::kNotFocusable
               : HTMLElement::SupportsFocus(update_behavior);
  }
  return superclass_focusable;
}

String HTMLSelectElement::MultipleOptionsSelectedText(
    unsigned selected_count) const {
  Locale& locale = GetLocale();
  String localized_number_string =
      locale.ConvertToLocalizedNumber(String::Number(selected_count));
  return locale.QueryString(IDS_FORM_SELECT_MENU_LIST_TEXT,
                            localized_number_string);
}

bool HTMLSelectElement::SupportsBaseAppearanceInternal(
    BaseAppearanceValue appearance_value) const {
  if (!RuntimeEnabledFeatures::AppearanceBaseEnabled() &&
      appearance_value == BaseAppearanceValue::kBase) {
    return false;
  }
  if (RuntimeEnabledFeatures::CustomizableSelectMultiplePopupEnabled()) {
    return true;
  }
  if (UsesMenuList() && IsMultiple()) {
    return false;
  }
  return true;
}

bool HTMLSelectElement::ShouldIgnoreDescendantsForElementTraversals(
    Element* element) const {
  if (IsA<HTMLDataListElement>(element) || IsA<HTMLSelectElement>(element) ||
      IsA<HTMLOptionElement>(element) || IsA<HTMLHRElement>(element)) {
    return true;
  }

  if (RuntimeEnabledFeatures::SelectedcontentMultipleEnabled() &&
      IsA<HTMLSelectedContentElement>(element)) {
    // The descendants of <selectedcontent> are clones of options, which should
    // not be considered options of this select.
    return true;
  }

  if (auto* optgroup = DynamicTo<HTMLOptGroupElement>(element)) {
    // optgroup->OwnerElement() might be null because this method may
    // be called before InsertedInto is called on the optgroup. Like the
    // same check for option elements above, we have to skip DCHECKs inside
    // the call to OwnerElement.
    // TODO(crbug.com/398887837): Remove the skip_check parameter.
    if (optgroup->OwnerSelectElement(/*skip_check=*/true) == this ||
        HTMLSelectElement::WalkAncestorsForRelatedParts(*optgroup).select ==
            this) {
      return false;
    } else {
      return true;
    }
  }

  return false;
}

void HTMLSelectElement::ClearActiveOption(HTMLInputElement* filtering_input) {
  CHECK(RuntimeEnabledFeatures::FilterableSelectEnabled());
  if (!active_option_) {
    return;
  }
  HTMLOptionElement* old_active_option = active_option_;
  active_option_ = nullptr;
  old_active_option->PseudoStateChanged(CSSSelector::kPseudoActiveOption);
  NotifyAXActiveOptionChanged(filtering_input);
}

namespace {

bool SupportsActive(HTMLOptionElement& option) {
  return option.SupportsActiveOptionPseudo();
}

}  // namespace

void HTMLSelectElement::MoveActiveOptionTo(HTMLOptionElement* option) {
  if (!option || option == active_option_) {
    return;
  }
  HTMLOptionElement* old_active_option = active_option_;
  active_option_ = option;
  if (old_active_option) {
    old_active_option->PseudoStateChanged(CSSSelector::kPseudoActiveOption);
  }
  active_option_->PseudoStateChanged(CSSSelector::kPseudoActiveOption);
  active_option_->scrollIntoViewIfNeeded(/*center_if_needed=*/false);
  NotifyAXActiveOptionChanged();
}

void HTMLSelectElement::MoveActiveOptionForwards() {
  CHECK(RuntimeEnabledFeatures::FilterableSelectEnabled());
  if (active_option_) {
    MoveActiveOptionTo(
        GetOptionList().FindNextElement(*active_option_, &SupportsActive));
    return;
  }
  for (HTMLOptionElement& option : GetOptionList()) {
    if (SupportsActive(option)) {
      MoveActiveOptionTo(&option);
      return;
    }
  }
}

void HTMLSelectElement::MoveActiveOptionBackwards() {
  CHECK(RuntimeEnabledFeatures::FilterableSelectEnabled());
  if (active_option_) {
    MoveActiveOptionTo(
        GetOptionList().FindPreviousElement(*active_option_, &SupportsActive));
    return;
  }
  // TODO(crbug.com/453705243): Consider making the last option active instead
  // when pressing ArrowUp with no active option.
  MoveActiveOptionForwards();
}

void HTMLSelectElement::NotifyAXActiveOptionChanged(
    HTMLInputElement* filtering_input) {
  if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
    if (!filtering_input) {
      filtering_input =
          DynamicTo<HTMLInputElement>(GetDocument().FocusedElement());
    }
    if (filtering_input && filtering_input->FilterTarget() == this) {
      cache->MarkElementDirty(filtering_input);
    }
  }
}

void HTMLSelectElement::ToggleActiveOption(Event& event) {
  if (active_option_) {
    active_option_->ChooseOption(event);
  }
}

}  // namespace blink
