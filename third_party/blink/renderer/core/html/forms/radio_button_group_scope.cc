/*
 * Copyright (C) 2007, 2008, 2009 Apple Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/html/forms/radio_button_group_scope.h"

#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"

namespace blink {

using mojom::blink::FormControlType;

class RadioButtonGroup : public GarbageCollected<RadioButtonGroup> {
 public:
  RadioButtonGroup();

  bool IsEmpty() const { return members_.empty(); }
  bool IsRequired() const { return required_count_; }
  HTMLInputElement* CheckedButton() const { return checked_button_.Get(); }
  HTMLInputElement* LastFocusedButton() const {
    return last_focused_button_.Get();
  }
  void Add(HTMLInputElement*);
  void UpdateCheckedState(HTMLInputElement*);
  void UpdateLastFocusedState(HTMLInputElement*);
  void RequiredAttributeChanged(HTMLInputElement*);
  void Remove(HTMLInputElement*);
  bool Contains(HTMLInputElement*) const;

  void Trace(Visitor*) const;

 private:
  friend class IndeterminatePseudoMutationScope;

  void SetNeedsValidityCheckForAllButtons();
  void PseudoStateIndeterminateChangedForAllButtons();
  bool IsValid() const;
  bool IsIndeterminate() const { return !CheckedButton(); }
  void SetCheckedButton(HTMLInputElement*);

  // The map records the 'required' state of each (button) element.
  using Members = HeapHashMap<Member<HTMLInputElement>, bool>;

  using MemberKeyValue = KeyValuePair<Member<HTMLInputElement>, bool>;

  void UpdateRequiredButton(MemberKeyValue&, bool is_required);

  Members members_;
  Member<HTMLInputElement> checked_button_ = nullptr;
  Member<HTMLInputElement> last_focused_button_ = nullptr;
  size_t required_count_ = 0;
};

// Tracks whether the :indeterminate pseudo-class could have changed
// during its lifetime.
class IndeterminatePseudoMutationScope {
  STACK_ALLOCATED();

 public:
  // Accepts a group, and a button which is added to that group, removed from
  // that group, or modified (particularly checked state) within that group.
  IndeterminatePseudoMutationScope(RadioButtonGroup* group,
                                   HTMLInputElement* button)
      : group_(group),
        button_(button),
        was_indeterminate_(group_->IsIndeterminate()) {
    DCHECK(group_);
    DCHECK(button_);
  }

  ~IndeterminatePseudoMutationScope() {
    if (was_indeterminate_ != group_->IsIndeterminate()) {
      group_->PseudoStateIndeterminateChangedForAllButtons();
    }
    // Note that `button_` may no longer be part of the group at this point
    // (for the removal case), or the group's indeterminate state may not have
    // changed (e.g. an unchecked button joining a checked group). We therefore
    // also invalidate it here.
    button_->PseudoStateChanged(CSSSelector::kPseudoIndeterminate);
  }

 private:
  RadioButtonGroup* group_;
  HTMLInputElement* button_;
  bool was_indeterminate_;
};

RadioButtonGroup::RadioButtonGroup() = default;

inline bool RadioButtonGroup::IsValid() const {
  return !IsRequired() || checked_button_;
}

void RadioButtonGroup::SetCheckedButton(HTMLInputElement* button) {
  HTMLInputElement* old_checked_button = checked_button_;
  if (old_checked_button == button)
    return;
  checked_button_ = button;
  if (old_checked_button)
    old_checked_button->SetChecked(false);
}

void RadioButtonGroup::UpdateRequiredButton(MemberKeyValue& it,
                                            bool is_required) {
  if (it.value == is_required)
    return;

  it.value = is_required;
  if (is_required) {
    required_count_++;
  } else {
    DCHECK_GT(required_count_, 0u);
    required_count_--;
  }
}

void RadioButtonGroup::Add(HTMLInputElement* button) {
  DCHECK_EQ(button->FormControlType(), FormControlType::kInputRadio);
  auto add_result = members_.insert(button, false);
  if (!add_result.is_new_entry)
    return;
  IndeterminatePseudoMutationScope indeterminate_scope(this, button);
  bool group_was_valid = IsValid();
  UpdateRequiredButton(*add_result.stored_value, button->IsRequired());
  if (button->Checked())
    SetCheckedButton(button);

  bool group_is_valid = IsValid();
  if (group_was_valid != group_is_valid) {
    SetNeedsValidityCheckForAllButtons();
  } else if (!group_is_valid) {
    // A radio button not in a group is always valid. We need to make it
    // invalid only if the group is invalid.
    button->SetNeedsValidityCheck();
  }
}

void RadioButtonGroup::UpdateCheckedState(HTMLInputElement* button) {
  DCHECK_EQ(button->FormControlType(), FormControlType::kInputRadio);
  DCHECK(members_.Contains(button));
  IndeterminatePseudoMutationScope indeterminate_scope(this, button);
  bool was_valid = IsValid();
  if (button->Checked()) {
    SetCheckedButton(button);
    last_focused_button_ = nullptr;
  } else {
    if (checked_button_ == button) {
      checked_button_ = nullptr;
    }
    if (last_focused_button_ == button) {
      last_focused_button_ = nullptr;
    }
  }
  if (was_valid != IsValid())
    SetNeedsValidityCheckForAllButtons();
}

void RadioButtonGroup::UpdateLastFocusedState(HTMLInputElement* button) {
  DCHECK_EQ(button->FormControlType(), FormControlType::kInputRadio);
  DCHECK(members_.Contains(button));
  if (button->IsFocused()) {
    last_focused_button_ = button;
  }
}

void RadioButtonGroup::RequiredAttributeChanged(HTMLInputElement* button) {
  DCHECK_EQ(button->FormControlType(), FormControlType::kInputRadio);
  auto it = members_.find(button);
  CHECK_NE(it, members_.end());
  bool was_valid = IsValid();
  // Synchronize the 'required' flag for the button, along with
  // updating the overall count.
  UpdateRequiredButton(*it, button->IsRequired());
  if (was_valid != IsValid())
    SetNeedsValidityCheckForAllButtons();
}

void RadioButtonGroup::Remove(HTMLInputElement* button) {
  DCHECK_EQ(button->FormControlType(), FormControlType::kInputRadio);
  auto it = members_.find(button);
  if (it == members_.end())
    return;
  IndeterminatePseudoMutationScope indeterminate_scope(this, button);
  bool was_valid = IsValid();
  DCHECK_EQ(it->value, button->IsRequired());
  UpdateRequiredButton(*it, false);
  members_.erase(it);
  if (checked_button_ == button)
    checked_button_ = nullptr;
  if (last_focused_button_ == button) {
    last_focused_button_ = nullptr;
  }

  if (members_.empty()) {
    DCHECK(!required_count_);
    DCHECK(!checked_button_);
    DCHECK(!last_focused_button_);
  } else if (was_valid != IsValid()) {
    SetNeedsValidityCheckForAllButtons();
  }
  if (!was_valid) {
    // A radio button not in a group is always valid. We need to make it
    // valid only if the group was invalid.
    button->SetNeedsValidityCheck();
  }
}

void RadioButtonGroup::SetNeedsValidityCheckForAllButtons() {
  for (auto& element : members_) {
    HTMLInputElement* const button = element.key;
    DCHECK_EQ(button->FormControlType(), FormControlType::kInputRadio);
    button->SetNeedsValidityCheck();
  }
}

void RadioButtonGroup::PseudoStateIndeterminateChangedForAllButtons() {
  for (auto& element : members_) {
    HTMLInputElement* const button = element.key;
    DCHECK_EQ(button->FormControlType(), FormControlType::kInputRadio);
    button->PseudoStateChanged(CSSSelector::kPseudoIndeterminate);
  }
}

bool RadioButtonGroup::Contains(HTMLInputElement* button) const {
  return members_.Contains(button);
}

void RadioButtonGroup::Trace(Visitor* visitor) const {
  visitor->Trace(members_);
  visitor->Trace(checked_button_);
  visitor->Trace(last_focused_button_);
}

// ----------------------------------------------------------------

// Explicity define empty constructor and destructor in order to prevent the
// compiler from generating them as inlines. So we don't need to to define
// RadioButtonGroup in the header.
void RadioButtonGroupScope::AddButton(HTMLInputElement* element) {
  DCHECK_EQ(element->FormControlType(), FormControlType::kInputRadio);
  if (element->GetName().empty())
    return;

  if (!name_to_group_map_)
    name_to_group_map_ = MakeGarbageCollected<NameToGroupMap>();

  auto* key_value =
      name_to_group_map_->insert(element->GetName(), nullptr).stored_value;
  if (!key_value->value)
    key_value->value = MakeGarbageCollected<RadioButtonGroup>();
  key_value->value->Add(element);
}

void RadioButtonGroupScope::UpdateCheckedState(HTMLInputElement* element) {
  DCHECK_EQ(element->FormControlType(), FormControlType::kInputRadio);
  if (element->GetName().empty())
    return;
  DCHECK(name_to_group_map_);
  if (!name_to_group_map_)
    return;
  RadioButtonGroup* group = name_to_group_map_->at(element->GetName());
  group->UpdateCheckedState(element);
}

void RadioButtonGroupScope::UpdateLastFocusedState(HTMLInputElement* element) {
  DCHECK_EQ(element->FormControlType(), FormControlType::kInputRadio);
  RadioButtonGroup* group = FindGroupByName(element->GetName());
  if (group) {
    group->UpdateLastFocusedState(element);
  }
}

void RadioButtonGroupScope::RequiredAttributeChanged(
    HTMLInputElement* element) {
  DCHECK_EQ(element->FormControlType(), FormControlType::kInputRadio);
  if (element->GetName().empty())
    return;
  DCHECK(name_to_group_map_);
  if (!name_to_group_map_)
    return;
  RadioButtonGroup* group = name_to_group_map_->at(element->GetName());
  group->RequiredAttributeChanged(element);
}

HTMLInputElement* RadioButtonGroupScope::CheckedButtonForGroup(
    const AtomicString& name) const {
  RadioButtonGroup* group = FindGroupByName(name);
  return group ? group->CheckedButton() : nullptr;
}

HTMLInputElement* RadioButtonGroupScope::LastFocusedButtonForGroup(
    const AtomicString& name) const {
  RadioButtonGroup* group = FindGroupByName(name);
  return group ? group->LastFocusedButton() : nullptr;
}

bool RadioButtonGroupScope::IsInRequiredGroup(HTMLInputElement* element) const {
  DCHECK_EQ(element->FormControlType(), FormControlType::kInputRadio);
  if (element->GetName().empty())
    return false;
  RadioButtonGroup* group = FindGroupByName(element->GetName());
  return group && group->IsRequired() && group->Contains(element);
}

void RadioButtonGroupScope::RemoveButton(HTMLInputElement* element) {
  DCHECK_EQ(element->FormControlType(), FormControlType::kInputRadio);
  if (element->GetName().empty())
    return;

  RadioButtonGroup* group = FindGroupByName(element->GetName());
  if (!group)
    return;
  group->Remove(element);
  if (group->IsEmpty()) {
    // We don't remove an empty RadioButtonGroup from name_to_group_map_ for
    // better performance.
    DCHECK(!group->IsRequired());
    SECURITY_DCHECK(!group->CheckedButton());
  }
}

void RadioButtonGroupScope::Trace(Visitor* visitor) const {
  visitor->Trace(name_to_group_map_);
}

RadioButtonGroup* RadioButtonGroupScope::FindGroupByName(
    const AtomicString& name) const {
  if (!name_to_group_map_)
    return nullptr;
  auto it = name_to_group_map_->find(name);
  return it != name_to_group_map_->end() ? it->value.Get() : nullptr;
}

}  // namespace blink
