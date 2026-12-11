// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_SELECTION_ACTION_PROVIDER_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_SELECTION_ACTION_PROVIDER_H_

#include <optional>
#include <string>

#include "base/containers/flat_set.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/text_selection/selection_classifier.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace text_selection {

class SelectionActionProvider;

// User-facing action built for a classified text selection.
struct SelectionAction {
  SelectionAction(std::u16string pill_label,
                  std::u16string menu_label,
                  std::u16string accessible_name,
                  SelectionActionProvider& provider);
  SelectionAction(const SelectionAction&);
  SelectionAction& operator=(const SelectionAction&);
  SelectionAction(SelectionAction&&) noexcept;
  SelectionAction& operator=(SelectionAction&&) noexcept;
  ~SelectionAction();

  // Compact text shown on the floating selection pill (e.g.,
  // u"6:00 AM PST · Copy").
  std::u16string pill_label;
  // Text shown in the right-click context menu (e.g., u"Copy 6:00 AM PST").
  std::u16string menu_label;
  // Accessible button label for assistive technologies.
  std::u16string accessible_name;
  // Owning provider that built this action, allowing callers to dispatch
  // `ExecuteAction` unambiguously when multiple providers support the same
  // category. Must not outlive the profile's `TextSelectionService`.
  raw_ref<SelectionActionProvider> provider;
};

// Pluggable browser-layer handler that turns a `ClassifiedSelection` into an
// executable UI action for eligible tabs.
class SelectionActionProvider {
 public:
  virtual ~SelectionActionProvider() = default;

  // Returns the categories this provider can currently handle on `source_tab`
  // (incorporating both feature flags and tab/profile eligibility).
  virtual base::flat_set<SelectionCategory> GetEligibleCategories(
      const tabs::TabInterface& source_tab) const = 0;

  // Builds a user-facing action for `selection`, or returns `std::nullopt` if
  // `selection` cannot be handled or formatted. Callers
  // (`TextSelectionService`) gate eligibility via
  // `GetEligibleCategories(source_tab)` beforehand.
  virtual std::optional<SelectionAction> BuildAction(
      const tabs::TabInterface& source_tab,
      const ClassifiedSelection& selection) = 0;

  // Executes the action corresponding to `selection` on `source_tab`,
  // originating from `source_frame`.
  virtual void ExecuteAction(tabs::TabInterface& source_tab,
                             content::RenderFrameHost& source_frame,
                             const ClassifiedSelection& selection) = 0;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_SELECTION_ACTION_PROVIDER_H_
