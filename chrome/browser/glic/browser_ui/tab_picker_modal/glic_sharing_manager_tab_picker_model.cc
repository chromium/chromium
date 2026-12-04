// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_sharing_manager_tab_picker_model.h"

#include <algorithm>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"

namespace glic {

GlicSharingManagerTabPickerModel::GlicSharingManagerTabPickerModel(
    GlicSharingManager& sharing_manager)
    : sharing_manager_(sharing_manager.GetSharingManagerWeakPtr()) {}

GlicSharingManagerTabPickerModel::~GlicSharingManagerTabPickerModel() = default;

base::flat_set<tabs::TabHandle>
GlicSharingManagerTabPickerModel::GetSelectedTabs() const {
  base::flat_set<tabs::TabHandle> selected;
  if (!sharing_manager_) {
    return selected;
  }
  for (tabs::TabInterface* tab : sharing_manager_->GetPinnedTabs()) {
    if (tab) {
      selected.insert(tab->GetHandle());
    }
  }
  return selected;
}

uint32_t GlicSharingManagerTabPickerModel::GetMaxSelectedTabs() const {
  if (!sharing_manager_) {
    return 0;
  }
  return static_cast<uint32_t>(
      std::max<int32_t>(0, sharing_manager_->GetMaxPinnedTabs()));
}

base::CallbackListSubscription
GlicSharingManagerTabPickerModel::AddSelectionChangedCallback(
    base::RepeatingClosure callback) {
  if (!sharing_manager_) {
    return {};
  }
  return sharing_manager_->AddTabPinningStatusChangedCallback(
      base::IgnoreArgs<tabs::TabInterface*, bool>(std::move(callback)));
}

void GlicSharingManagerTabPickerModel::ApplySelectionChanges(
    base::span<const tabs::TabHandle> tabs_to_deselect,
    base::span<const tabs::TabHandle> tabs_to_select) {
  // Copy `sharing_manager_` to a local WeakPtr before mutating so re-entrant
  // destruction of `this` inside `UnpinTabs()` observers cannot UAF `this`.
  base::WeakPtr<GlicSharingManager> sharing_manager = sharing_manager_;
  if (!sharing_manager) {
    return;
  }
  // Unpin before pinning to free slots near the maximum pinned tab limit.
  if (!tabs_to_deselect.empty()) {
    sharing_manager->UnpinTabs(tabs_to_deselect, GlicUnpinTrigger::kTabPicker);
    if (!sharing_manager) {
      return;
    }
  }
  if (!tabs_to_select.empty()) {
    sharing_manager->PinTabs(tabs_to_select, GlicPinTrigger::kTabPicker);
  }
}

}  // namespace glic
