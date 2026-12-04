// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_BROWSER_UI_TAB_PICKER_MODAL_GLIC_TAB_PICKER_MODAL_H_
#define CHROME_BROWSER_GLIC_BROWSER_UI_TAB_PICKER_MODAL_GLIC_TAB_PICKER_MODAL_H_

#include <cstdint>
#include <memory>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

// Abstract selection model decoupling the desktop tab picker modal from any
// specific tab-sharing backend (such as `GlicSharingManager`).
class GlicTabPickerModel {
 public:
  virtual ~GlicTabPickerModel() = default;

  // Returns all tab handles currently selected in the backing store.
  virtual base::flat_set<tabs::TabHandle> GetSelectedTabs() const = 0;

  // Returns the maximum total number of selected tabs allowed by the backing
  // store (including tabs excluded or hidden from the picker).
  virtual uint32_t GetMaxSelectedTabs() const = 0;

  // Registers a callback invoked when selected tabs change externally while the
  // modal is open.
  virtual base::CallbackListSubscription AddSelectionChangedCallback(
      base::RepeatingClosure callback) = 0;

  // Applies the confirmed selection delta: deselects `tabs_to_deselect` first
  // (freeing capacity) and then selects `tabs_to_select`.
  virtual void ApplySelectionChanges(
      base::span<const tabs::TabHandle> tabs_to_deselect,
      base::span<const tabs::TabHandle> tabs_to_select) = 0;
};

// Displays the desktop tab picker modal (`chrome://glic-tab-picker/`) anchored
// to `host_tab`. Selection state and persistence are mediated through `model`.
// Any tabs in `excluded_tabs` (for instance, the caller tab hosting Gemini) are
// omitted from the picker list. Returns nullptr if `host_tab` cannot currently
// host a modal.
std::unique_ptr<GlicModal> ShowGlicTabPickerModal(
    tabs::TabInterface& host_tab,
    std::unique_ptr<GlicTabPickerModel> model,
    base::flat_set<tabs::TabHandle> excluded_tabs,
    base::OnceClosure on_closed);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_BROWSER_UI_TAB_PICKER_MODAL_GLIC_TAB_PICKER_MODAL_H_
