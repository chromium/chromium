// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_BROWSER_UI_TAB_PICKER_MODAL_GLIC_SHARING_MANAGER_TAB_PICKER_MODEL_H_
#define CHROME_BROWSER_GLIC_BROWSER_UI_TAB_PICKER_MODAL_GLIC_SHARING_MANAGER_TAB_PICKER_MODEL_H_

#include <cstdint>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_tab_picker_modal.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

class GlicSharingManager;

// `GlicTabPickerModel` backed by a `GlicSharingManager`. Holds a WeakPtr so
// destroying the sharing manager while the modal is open safely turns queries
// and confirmation into no-ops.
class GlicSharingManagerTabPickerModel final : public GlicTabPickerModel {
 public:
  explicit GlicSharingManagerTabPickerModel(
      GlicSharingManager& sharing_manager);
  GlicSharingManagerTabPickerModel(const GlicSharingManagerTabPickerModel&) =
      delete;
  GlicSharingManagerTabPickerModel& operator=(
      const GlicSharingManagerTabPickerModel&) = delete;
  ~GlicSharingManagerTabPickerModel() override;

  // GlicTabPickerModel:
  base::flat_set<tabs::TabHandle> GetSelectedTabs() const override;
  uint32_t GetMaxSelectedTabs() const override;
  base::CallbackListSubscription AddSelectionChangedCallback(
      base::RepeatingClosure callback) override;
  void ApplySelectionChanges(
      base::span<const tabs::TabHandle> tabs_to_deselect,
      base::span<const tabs::TabHandle> tabs_to_select) override;

 private:
  base::WeakPtr<GlicSharingManager> sharing_manager_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_BROWSER_UI_TAB_PICKER_MODAL_GLIC_SHARING_MANAGER_TAB_PICKER_MODEL_H_
