// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_CONVERT_FOR_ME_ACTION_PROVIDER_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_CONVERT_FOR_ME_ACTION_PROVIDER_H_

#include <optional>

#include "base/containers/flat_set.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/selection_classifier.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace text_selection {

// Formats converted selections (currently foreign timezones carrying a
// `ForeignTimezoneData` payload) into the user's local representation and
// copies the converted value to the OS clipboard after Enterprise Data
// Controls checks.
class ConvertForMeActionProvider : public SelectionActionProvider {
 public:
  ConvertForMeActionProvider();
  ConvertForMeActionProvider(const ConvertForMeActionProvider&) = delete;
  ConvertForMeActionProvider& operator=(const ConvertForMeActionProvider&) =
      delete;
  ~ConvertForMeActionProvider() override;

  // SelectionActionProvider:
  base::flat_set<SelectionCategory> GetEligibleCategories(
      const tabs::TabInterface& source_tab) const override;
  std::optional<SelectionAction> BuildAction(
      const tabs::TabInterface& source_tab,
      const ClassifiedSelection& selection) override;
  void ExecuteAction(tabs::TabInterface& source_tab,
                     content::RenderFrameHost& source_frame,
                     const ClassifiedSelection& selection) override;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_CONVERT_FOR_ME_ACTION_PROVIDER_H_
