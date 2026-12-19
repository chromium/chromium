// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_menu_item_element_base.h"

#include "third_party/blink/public/common/input/web_pointer_properties.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_scroll_into_view_options.h"
#include "third_party/blink/renderer/core/css/selector_checker.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/popover_data.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/command_event.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/events/mouse_event.h"
#include "third_party/blink/renderer/core/events/ui_event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html/forms/html_field_set_element.h"
#include "third_party/blink/renderer/core/html/forms/html_legend_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/forms/option_list.h"
#include "third_party/blink/renderer/core/html/html_menu_bar_element.h"
#include "third_party/blink/renderer/core/html/html_menu_item_element.h"
#include "third_party/blink/renderer/core/html/html_menu_list_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

HTMLMenuItemElementBase::HTMLMenuItemElementBase(const QualifiedName& tag_name,
                                                 Document& document)
    : HTMLElement(tag_name, document) {
  UseCounter::Count(document, WebFeature::kHTMLMenuItemElement);
}

HTMLMenuItemElementBase::~HTMLMenuItemElementBase() = default;

void HTMLMenuItemElementBase::Trace(Visitor* visitor) const {
  visitor->Trace(owning_menu_element_);
  HTMLElement::Trace(visitor);
}

bool HTMLMenuItemElementBase::MatchesEnabledPseudoClass() const {
  return !IsDisabledFormControl();
}

void HTMLMenuItemElementBase::ParseAttribute(
    const AttributeModificationParams& params) {
  const QualifiedName& name = params.name;
  if (name == html_names::kDisabledAttr) {
    if (params.old_value.IsNull() != params.new_value.IsNull()) {
      PseudoStateChanged(CSSSelector::kPseudoDisabled);
      PseudoStateChanged(CSSSelector::kPseudoEnabled);
    }
  } else {
    HTMLElement::ParseAttribute(params);
  }
}

bool HTMLMenuItemElementBase::HasOwnerMenuList() const {
  return owning_menu_element_ &&
         IsA<HTMLMenuListElement>(*owning_menu_element_);
}

bool HTMLMenuItemElementBase::IsDisabledFormControl() const {
  if (FastHasAttribute(html_names::kDisabledAttr)) {
    return true;
  }
  if (!GetDocument().HasAtLeastOneDisabledFieldset()) {
    return false;
  }
  // Track the most recent <legend> ancestor because a disabled <fieldset> does
  // not disable descendants of its first <legend> child:
  // https://html.spec.whatwg.org/multipage/form-elements.html#attr-fieldset-disabled
  ContainerNode* last_legend_ancestor = nullptr;
  for (auto* ancestor = Traversal<HTMLElement>::FirstAncestor(*this); ancestor;
       ancestor = Traversal<HTMLElement>::FirstAncestor(*ancestor)) {
    if (IsA<HTMLLegendElement>(*ancestor)) {
      last_legend_ancestor = ancestor;
      continue;
    }
    if (auto* fieldset_ancestor = DynamicTo<HTMLFieldSetElement>(ancestor)) {
      if (fieldset_ancestor->FastHasAttribute(html_names::kDisabledAttr)) {
        if (last_legend_ancestor &&
            last_legend_ancestor == fieldset_ancestor->Legend()) {
          continue;
        }
        return true;
      }
    }
  }
  return false;
}

void HTMLMenuItemElementBase::AncestorDisabledStateWasChanged() {
  PseudoStateChanged(CSSSelector::kPseudoDisabled);
  PseudoStateChanged(CSSSelector::kPseudoEnabled);
}

bool HTMLMenuItemElementBase::IsValidInterestInvoker(Element& target) const {
  // Menu items need to be enabled in order to support interest invokers.
  return !IsDisabledFormControl();
}

FocusableState HTMLMenuItemElementBase::SupportsFocus(UpdateBehavior) const {
  return IsDisabledFormControl() ? FocusableState::kNotFocusable
                                 : FocusableState::kFocusable;
}

bool HTMLMenuItemElementBase::IsKeyboardFocusableSlow(
    UpdateBehavior update_behavior) const {
  if (!HTMLElement::IsKeyboardFocusableSlow(update_behavior)) {
    return false;
  }
  if (!owning_menu_element_) {
    return true;
  }

  if (owning_menu_element_->IsInViolationMode()) {
    // Content model is violated, so we make everything tab-focusable.
    return true;
  }

  // Moving focus between menuitems is done with arrow keys instead of the tab
  // key, so all menuitems are not keyboard focusable except for the first
  // menuitem in a menubar so that using tab to focus into a menubar focuses the
  // first menuitem.
  if (IsA<HTMLMenuBarElement>(owning_menu_element_.Get())) {
    // If focus is inside of this tree of menu elements, then this menuitem
    // should not be focusable in order to make sure that tabbing or
    // shift+tabbing moves focus outside of the this tree of menu elements.
    // Otherwise, if focus is outside, then the first menuitem in the menubar
    // should be keyboard focusable in order to make sure that tabbing into this
    // menubar focuses the first menuitem.
    Element* adjusted_focused_element = GetTreeScope().AdjustedFocusedElement();
    if (adjusted_focused_element &&
        adjusted_focused_element->IsDescendantOf(owning_menu_element_)) {
      return false;
    } else {
      // This code makes it so that when tabbing into a menubar, the first
      // menuitem gets focus, regardless of which menuitem was focused the last
      // time this menubar was focused or which direction sequential focus came
      // from. This matches listboxes, but hasn't been discussed for menubars
      // yet: https://github.com/openui/open-ui/issues/1436
      MenuItemList item_list = owning_menu_element_->ItemList();
      HTMLMenuItemElementBase* first_focusable_menuitem =
          item_list.NextFocusableElement(*item_list.begin(),
                                         /*inclusive=*/true);
      return first_focusable_menuitem == this;
    }
  } else {
    CHECK(IsA<HTMLMenuListElement>(owning_menu_element_.Get()));
    return false;
  }
}

bool HTMLMenuItemElementBase::ShouldHaveFocusAppearance() const {
  return SelectorChecker::MatchesFocusVisiblePseudoClass(*this);
}

HTMLMenuListElement*
HTMLMenuItemElementBase::FindOutermostContainingMenuList() {
  HTMLMenuListElement* containing_menulist =
      DynamicTo<HTMLMenuListElement>(owning_menu_element_.Get());
  if (!containing_menulist) {
    // This menu item isn't inside a <menulist>.
    return nullptr;
  }
  while (true) {
    auto* invoking_menulist = DynamicTo<HTMLMenuListElement>(
        HTMLElement::TopLayerElementPopoverAncestor(
            *containing_menulist, TopLayerElementType::kPopover));
    if (!invoking_menulist) {
      break;
    }
    containing_menulist = const_cast<HTMLMenuListElement*>(invoking_menulist);
  }
  return containing_menulist;
}

Element* HTMLMenuItemElementBase::CloseOutermostContainingMenuList() {
  HTMLMenuListElement* containing_menulist = FindOutermostContainingMenuList();
  if (!containing_menulist) {
    return nullptr;
  }
  Element* upstream_invoker = containing_menulist->GetPopoverData()->invoker();
  containing_menulist->HidePopoverInternal(
      upstream_invoker, HidePopoverFocusBehavior::kNone,
      HidePopoverTransitionBehavior::kFireEventsAndWaitForTransitions,
      /*exception_state=*/nullptr);
  return upstream_invoker;
}

void HTMLMenuItemElementBase::HandleMenuKeyboardEvents(Event& event) {
  auto* keyboard_event = DynamicTo<KeyboardEvent>(event);
  if (!keyboard_event || event.type() != event_type_names::kKeydown) {
    return;
  }

  // If any key modifiers are pressed, don't do anything, except for the shift
  // key which we want to handle in tab key event handling.
  constexpr int modifiers_except_shift =
      WebInputEvent::kKeyModifiers & ~WebInputEvent::kShiftKey;
  if (keyboard_event->GetModifiers() & modifiers_except_shift) {
    return;
  }

  CHECK(event.IsFullyTrusted())
      << "FocusTrigger::kUserGesture depends on trusted events";
  FocusTrigger key_focus_trigger = FocusTrigger::kUserGesture;
  FocusParams focus_params(key_focus_trigger);
  const AtomicString key(keyboard_event->key());

  // Nothing else below does anything if we're not inside an owner menu that has
  // at least one menu item.
  if (!owning_menu_element_) {
    return;
  }
  if (owning_menu_element_->IsInViolationMode()) {
    return;
  }
  MenuItemList menuitems = owning_menu_element_->ItemList();
  if (menuitems.Empty()) {
    return;
  }

  if (key == keywords::kTab) {
    // The tab key should close the entire tree of menu elements.
    // In order to correctly focus the next or previous element of the menubar
    // which may have invoked a submenu which this item is in, we need to move
    // focus before actually closing the menus because once we close the menus
    // we won't have invoker relationships to follow in order to figure out
    // what the ancestor menubar is anymore, which is implemented in
    // IsKeyboardFocusableSlow.
    LocalFrame* frame = GetDocument().GetFrame();
    if (!frame ||
        !frame->GetEventHandler().DefaultTabEventHandler(keyboard_event)) {
      return;
    }

    if (auto* menulist =
            DynamicTo<HTMLMenuListElement>(owning_menu_element_.Get())) {
      VectorOf<HTMLMenuListElement> menulists_to_close;
      while (menulist) {
        menulists_to_close.push_back(menulist);

        if (HTMLMenuItemElement* invoker_menuitem =
                menulist->InvokingMenuItem()) {
          menulist = DynamicTo<HTMLMenuListElement>(
              invoker_menuitem->owning_menu_element_.Get());
        } else {
          menulist = nullptr;
        }
      }

      for (const Member<HTMLMenuListElement>& menulist_to_close :
           menulists_to_close) {
        menulist_to_close->HidePopoverInternal(
            /*invoker=*/nullptr, HidePopoverFocusBehavior::kNone,
            HidePopoverTransitionBehavior::kFireEventsAndWaitForTransitions,
            /*exception_state=*/nullptr);
      }
    }
    event.SetDefaultHandled();
    return;
  }

  // The remaining key handling code doesn't need to handle shift.
  if (keyboard_event->GetModifiers() & WebInputEvent::kShiftKey) {
    return;
  }

  if (auto* owning_menu_list =
          DynamicTo<HTMLMenuListElement>(*owning_menu_element_)) {
    if (key == keywords::kArrowUp) {
      if (auto* previous = menuitems.PreviousFocusableElement(
              *this, /*inclusive=*/false, /*wrap=*/true)) {
        previous->Focus(focus_params);
      }
      event.SetDefaultHandled();
      return;
    } else if (key == keywords::kArrowDown) {
      if (auto* next = menuitems.NextFocusableElement(
              *this, /*inclusive=*/false, /*wrap=*/true)) {
        next->Focus(focus_params);
      }
      event.SetDefaultHandled();
      return;
    } else if (key == keywords::kHome) {
      if (auto* first = menuitems.NextFocusableElement(*menuitems.begin(),
                                                       /*inclusive=*/true)) {
        first->Focus(focus_params);
        event.SetDefaultHandled();
        return;
      }
    } else if (key == keywords::kEnd) {
      if (auto* last = menuitems.PreviousFocusableElement(*menuitems.last(),
                                                          /*inclusive=*/true)) {
        last->Focus(focus_params);
        event.SetDefaultHandled();
        return;
      }
    } else if (key == keywords::kArrowRight) {
      // If this invokes a menulist and is itself in a menulist, then
      // arrow right should open the invoked menulist and focus its first
      // menuitem.
      auto* this_menu_item = DynamicTo<HTMLMenuItemElement>(this);
      if (auto* invoked_menulist =
              this_menu_item ? this_menu_item->GetInvokedSubmenu() : nullptr) {
        invoked_menulist->InvokePopover(*this_menu_item,
                                        PopoverInvokedVia::kCommand);
        MenuItemList invoked_menuitems = invoked_menulist->ItemList();
        if (auto* first = invoked_menuitems.NextFocusableElement(
                *invoked_menuitems.begin(), /*inclusive=*/true)) {
          first->Focus(focus_params);
          event.SetDefaultHandled();
          return;
        }
      } else {
        // Else, this menuitem does not invoke a menulist.  Find the invoker
        // of the lowest layer menulist ancestor.  If that ancestor menulist
        // is invoked from a menubar with multiple items, close all ancestor
        // menulists, and focus the next menuitem within the menubar, if there
        // is one.  Otherwise don't do anything.
        if (HTMLMenuListElement* outermost_menulist =
                FindOutermostContainingMenuList()) {
          if (HTMLMenuItemElement* invoker_menuitem =
                  outermost_menulist->InvokingMenuItem()) {
            if (auto* ancestor_menubar =
                    invoker_menuitem->OwningMenuElement()) {
              MenuItemList ancestor_menuitems = ancestor_menubar->ItemList();
              if (auto* next = ancestor_menuitems.NextFocusableElement(
                      *invoker_menuitem, /*inclusive=*/false, /*wrap=*/true);
                  next && next != invoker_menuitem) {
                outermost_menulist->HidePopoverInternal(
                    invoker_menuitem, HidePopoverFocusBehavior::kNone,
                    HidePopoverTransitionBehavior::
                        kFireEventsAndWaitForTransitions,
                    /*exception_state=*/nullptr);
                next->Focus(focus_params);
                if (auto* next_menuitem =
                        DynamicTo<HTMLMenuItemElement>(next)) {
                  if (auto* submenu = next_menuitem->GetInvokedSubmenu()) {
                    submenu->InvokePopover(*next_menuitem,
                                           PopoverInvokedVia::kCommand);
                  }
                }
                event.SetDefaultHandled();
                return;
              }
            }
          }
        }
      }

    } else if (key == keywords::kArrowLeft) {
      // If this is itself in a menulist, then arrow left should close the
      // current menulist.
      if (HTMLMenuItemElement* invoker = owning_menu_list->InvokingMenuItem()) {
        Element* next_focus = nullptr;
        bool open_new_submenu = false;
        if (auto* invoker_menubar =
                DynamicTo<HTMLMenuBarElement>(invoker->OwningMenuElement())) {
          MenuItemList invoker_menuitems = invoker_menubar->ItemList();
          if (auto* previous = invoker_menuitems.PreviousFocusableElement(
                  *invoker, /*inclusive=*/false, /*wrap=*/true);
              previous && previous != invoker) {
            // This menulist was opened from a menuitem in a menubar, and that
            // menubar has multiple items.  Focus the previous menuitem.
            next_focus = previous;
            open_new_submenu = true;
          }
        } else if (IsA<HTMLMenuListElement>(invoker->OwningMenuElement())) {
          // This menulist was opened from a menuitem in a menulist.  Focus
          // the invoking menuitem next.
          next_focus = invoker;
        }
        if (next_focus) {
          owning_menu_element_->HidePopoverInternal(
              invoker, HidePopoverFocusBehavior::kNone,
              HidePopoverTransitionBehavior::kFireEventsAndWaitForTransitions,
              /*exception_state=*/nullptr);
          next_focus->Focus(focus_params);
          if (open_new_submenu) {
            if (auto* next_menuitem =
                    DynamicTo<HTMLMenuItemElement>(next_focus)) {
              if (auto* submenu = next_menuitem->GetInvokedSubmenu()) {
                submenu->InvokePopover(*next_menuitem,
                                       PopoverInvokedVia::kCommand);
              }
            }
          }
          event.SetDefaultHandled();
          return;
        }
      }
    } else if (key == keywords::kPageUp) {
      menuitems.HandlePageUpDown(*this, MenuItemList::PageKey::kUp,
                                 focus_params);
      event.SetDefaultHandled();
      return;
    } else if (key == keywords::kPageDown) {
      menuitems.HandlePageUpDown(*this, MenuItemList::PageKey::kDown,
                                 focus_params);
      event.SetDefaultHandled();
      return;
    }
  } else {
    CHECK(IsA<HTMLMenuBarElement>(*owning_menu_element_));
    if (key == keywords::kArrowLeft) {
      if (auto* previous = menuitems.PreviousFocusableElement(
              *this, /*inclusive=*/false, /*wrap=*/true);
          previous && previous != this) {
        auto* this_menu_item = DynamicTo<HTMLMenuItemElement>(this);
        bool old_submenu_was_open =
            this_menu_item && this_menu_item->IsSubmenuOpen();
        if (old_submenu_was_open) {
          this_menu_item->GetInvokedSubmenu()->HidePopoverInternal(
              this, HidePopoverFocusBehavior::kNone,
              HidePopoverTransitionBehavior::kFireEventsAndWaitForTransitions,
              /*exception_state=*/nullptr);
        }
        previous->Focus(focus_params);
        if (old_submenu_was_open) {
          if (auto* previous_menuitem =
                  DynamicTo<HTMLMenuItemElement>(previous)) {
            if (auto* submenu = previous_menuitem->GetInvokedSubmenu()) {
              submenu->InvokePopover(*previous_menuitem,
                                     PopoverInvokedVia::kCommand);
            }
          }
        }
      }
      event.SetDefaultHandled();
      return;
    } else if (key == keywords::kArrowRight) {
      if (auto* next = menuitems.NextFocusableElement(
              *this, /*inclusive=*/false, /*wrap=*/true);
          next && next != this) {
        auto* this_menu_item = DynamicTo<HTMLMenuItemElement>(this);
        bool old_submenu_was_open =
            this_menu_item && this_menu_item->IsSubmenuOpen();
        if (old_submenu_was_open) {
          this_menu_item->GetInvokedSubmenu()->HidePopoverInternal(
              this, HidePopoverFocusBehavior::kNone,
              HidePopoverTransitionBehavior::kFireEventsAndWaitForTransitions,
              /*exception_state=*/nullptr);
        }
        next->Focus(focus_params);
        if (old_submenu_was_open) {
          if (auto* next_menuitem = DynamicTo<HTMLMenuItemElement>(next)) {
            if (auto* submenu = next_menuitem->GetInvokedSubmenu()) {
              submenu->InvokePopover(*next_menuitem,
                                     PopoverInvokedVia::kCommand);
            }
          }
        }
      }
      event.SetDefaultHandled();
      return;
    } else if (key == keywords::kHome) {
      if (auto* first = menuitems.NextFocusableElement(*menuitems.begin(),
                                                       /*inclusive=*/true)) {
        first->Focus(focus_params);
        event.SetDefaultHandled();
        return;
      }
    } else if (key == keywords::kEnd) {
      if (auto* last = menuitems.PreviousFocusableElement(*menuitems.last(),
                                                          /*inclusive=*/true)) {
        last->Focus(focus_params);
        event.SetDefaultHandled();
        return;
      }
    } else if (key == keywords::kArrowDown || key == keywords::kArrowUp) {
      // If this invokes a menulist and is in a menubar, then arrow down/up
      // should open the menulist and go to first/last menuitem in it.
      auto* this_menu_item = DynamicTo<HTMLMenuItemElement>(this);
      if (this_menu_item) {
        if (auto* invoked_menulist = this_menu_item->GetInvokedSubmenu()) {
          invoked_menulist->InvokePopover(*this_menu_item,
                                          PopoverInvokedVia::kCommand);
          if (key == keywords::kArrowDown) {
            if (invoked_menulist->FocusFirstItem(key_focus_trigger)) {
              event.SetDefaultHandled();
              return;
            }
          } else if (key == keywords::kArrowUp) {
            if (invoked_menulist->FocusLastItem(key_focus_trigger)) {
              event.SetDefaultHandled();
              return;
            }
          }
        }
      }
    }
  }
}

void HTMLMenuItemElementBase::HandleMenuPointerEvents(Event& event) {
  // This implements the special "mouse down, drag to menu item, mouse up"
  // behavior, which is mouse-only and does not apply to touchscreens. The
  // remainder of normal mouse/touch behavior is handled by the normal
  // activation behavior.
  const auto* mouse_event = DynamicTo<MouseEvent>(event);
  if (!mouse_event || mouse_event->FromTouch() ||
      mouse_event->button() !=
          static_cast<int16_t>(WebPointerProperties::Button::kLeft) ||
      (event.type() != event_type_names::kMouseup &&
       event.type() != event_type_names::kMousedown)) {
    return;
  }

  if (event.type() == event_type_names::kMouseup) {
    auto mouse_down_info = GetDocument().PopoverPickerPointerdown();
    GetDocument().SetPopoverPickerPointerdown({.target = nullptr});
    HTMLMenuItemElementBase* mouse_down_menuitem = nullptr;
    for (Node* node = mouse_down_info.target; node;
         node = FlatTreeTraversal::Parent(*node)) {
      if (auto* item = DynamicTo<HTMLMenuItemElementBase>(node)) {
        mouse_down_menuitem = item;
        break;
      }
    }
    bool same_element = this == mouse_down_menuitem;
    bool mouse_moved = !mouse_down_info.location.IsWithinDistance(
        mouse_event->AbsoluteLocation(),
        HTMLOptionElement::kPopupMenuDragEpsilon);
    // We "pick" a menu item here, iff:
    //  1. This was a mouse, not touchscreen, interaction,
    //  2. The mousedown was on a menu item that triggers a sub-menu via
    //     `commandfor`, so we have a mousedown location stored,
    //  3. The mouseup is on a different menuitem than the mouseup, and
    //  4. The mouseup on this menu item is *not* within kPopupMenuDragEpsilon
    //     layout units (post zoom, page-relative) of the location of the
    //     mousedown. I.e. the mouse was dragged at least a little bit between
    //     mousedown and mouseup.  This ensures that if the new sub-menu is
    //     rendered over the top of the triggering menuitem, and the user is
    //     just "clicking" to activate the sub-menu, the menuitem under the
    //     cursor isn't selected.

    bool activate_menu_item =
        mouse_down_menuitem && !same_element && mouse_moved;
    if (!activate_menu_item) {
      return;
    }
    ActivateMenuItem(ActivationKeyboardEventType::kNotKeyboard);
  } else {
    DCHECK_EQ(event.type(), event_type_names::kMousedown);
    GetDocument().SetPopoverPickerPointerdown(
        {.target = this, .location = mouse_event->AbsoluteLocation()});
    auto* this_menu_item = DynamicTo<HTMLMenuItemElement>(this);
    if (this_menu_item && this_menu_item->GetInvokedSubmenu()) {
      // Activate sub-menus on mouse *down*, so that the user can drag and
      // release to choose a sub-menu item.
      ActivateMenuItem(ActivationKeyboardEventType::kNotKeyboard);
    }
  }
}

// static
bool HTMLMenuItemElementBase::IsActivationFromKeyboard(
    const Event* activate_event) {
  // The activation event is either the click event, or (in the legacy code
  // path) the DOMActivate event whose underlying event is that click event. In
  // both cases, keyboard activation shows up as a keyboard event somewhere
  // further down the chain of underlying events.
  for (const Event* event = activate_event; event;
       event = event->UnderlyingEvent()) {
    if (event->IsKeyboardEvent()) {
      return true;
    }
  }
  return false;
}

// static
HTMLMenuItemElementBase::ActivationKeyboardEventType
HTMLMenuItemElementBase::GetActivationKeyboardEventType(
    const Event& activation_event) {
  if (!IsActivationFromKeyboard(&activation_event)) {
    return ActivationKeyboardEventType::kNotKeyboard;
  }
  return activation_event.IsFullyTrusted()
             ? ActivationKeyboardEventType::kTrustedKeyboard
             : ActivationKeyboardEventType::kUntrustedKeyboard;
}

bool HTMLMenuItemElementBase::HasActivationBehavior() const {
  return RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled();
}

void HTMLMenuItemElementBase::RunActivationBehavior(
    Event& event,
    EventDispatchHandlingState* handling_state) {
  if (RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled()) {
    if (event.defaultPrevented() || event.DefaultHandled()) {
      return;
    }
    ActivateMenuItem(GetActivationKeyboardEventType(event));
  }
  HTMLElement::RunActivationBehavior(event, handling_state);
}

void HTMLMenuItemElementBase::DefaultEventHandler(Event& event) {
  if (!RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled() &&
      event.type() == event_type_names::kDOMActivate) {
    // HTMLElement::DefaultEventHandler() will take care of command invokers,
    // so we can't early-return here.
    ActivateMenuItem(GetActivationKeyboardEventType(event));
  }
  if (HandleKeyboardActivation(event)) {
    return;
  }
  HandleMenuPointerEvents(event);
  HandleMenuKeyboardEvents(event);
  HTMLElement::DefaultEventHandler(event);
}

void HTMLMenuItemElementBase::ResetAncestorElementCache() {
  owning_menu_element_ = nullptr;
  // TODO(https://crbug.com/406566432): Should this be stricter about the
  // content model?
  // TODO(https://crbug.com/406566432): Should this consider flat tree
  // ancestors?
  for (Node& ancestor : NodeTraversal::AncestorsOf(*this)) {
    if (auto* owning_menu = DynamicTo<HTMLMenuOwnerElement>(ancestor)) {
      owning_menu_element_ = owning_menu;
      break;
    }
  }
}

Node::InsertionNotificationRequest HTMLMenuItemElementBase::InsertedInto(
    ContainerNode& insertion_point) {
  auto return_value = HTMLElement::InsertedInto(insertion_point);

  // Run various ancestor/state resets.
  ResetAncestorElementCache();

  return return_value;
}

void HTMLMenuItemElementBase::RemovedFrom(ContainerNode& insertion_point) {
  HTMLElement::RemovedFrom(insertion_point);

  // Run various ancestor/state resets.
  ResetAncestorElementCache();
}

// ----------------------------------------------------------------------------
// HTMLMenuItemCheckableElementBase
// ----------------------------------------------------------------------------

HTMLMenuItemCheckableElementBase::HTMLMenuItemCheckableElementBase(
    const QualifiedName& tag_name,
    Document& document)
    : HTMLMenuItemElementBase(tag_name, document) {}

HTMLMenuItemCheckableElementBase::~HTMLMenuItemCheckableElementBase() = default;

bool HTMLMenuItemCheckableElementBase::MatchesDefaultPseudoClass() const {
  return FastHasAttribute(html_names::kDefaultcheckedAttr);
}

void HTMLMenuItemCheckableElementBase::ParseAttribute(
    const AttributeModificationParams& params) {
  const QualifiedName& name = params.name;
  if (name == html_names::kDefaultcheckedAttr) {
    // If the default value has not been overridden yet, then allow setting the
    // `defaultchecked` attribute to influence the checkedness.
    //
    // Keep this logic in sync with the logic at the bottom of `InsertedInto()`.
    if (!is_default_checkedness_overridden_) {
      setChecked(!params.new_value.IsNull(), CheckedBehavior::kNoEvents);
      // Re-unset this flag, since `SetChecked()` set it to true by default.
      is_default_checkedness_overridden_ = false;
    }
    // The `:default` pseudo-class should match the default checkedness,
    // regardless of whether the default checkedness controls the underlying
    // checked state anymore.
    PseudoStateChanged(CSSSelector::kPseudoDefault);
  } else {
    HTMLMenuItemElementBase::ParseAttribute(params);
  }
}

Node::InsertionNotificationRequest
HTMLMenuItemCheckableElementBase::InsertedInto(ContainerNode& insertion_point) {
  auto return_value = HTMLMenuItemElementBase::InsertedInto(insertion_point);

  // Keep this logic in sync with the checkedness logic in `ParseAttribute()`.
  if (!is_default_checkedness_overridden_) {
    const bool default_checked =
        FastHasAttribute(html_names::kDefaultcheckedAttr);
    setChecked(default_checked, CheckedBehavior::kNoEvents);
    is_default_checkedness_overridden_ = false;
  } else if (is_checked_) {
    UpdateForExclusivity();
  }
  return return_value;
}

void HTMLMenuItemCheckableElementBase::setChecked(
    bool checked,
    CheckedBehavior event_behavior) {
  is_checked_ = checked;
  PseudoStateChanged(CSSSelector::kPseudoChecked);
  is_default_checkedness_overridden_ = true;

  if (event_behavior == CheckedBehavior::kFireEvents) {
    EnqueueEvent(*Event::Create(event_type_names::kChecked),
                 TaskType::kUserInteraction);
  }

  if (is_checked_) {
    UpdateForExclusivity();
  }
}

void HTMLMenuItemCheckableElementBase::ActivateMenuItem(
    ActivationKeyboardEventType) {
  setChecked(!checked(), CheckedBehavior::kFireEvents);
  if (ClosesMenuListOnActivation()) {
    CloseOutermostContainingMenuList();
  }
}

}  // namespace blink
