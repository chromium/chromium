// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/page_action/page_action_triggers.h"

#include <optional>
#include <utility>

#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "ui/actions/action_id.h"
#include "ui/actions/actions.h"
#include "ui/base/class_property.h"

DEFINE_UI_CLASS_PROPERTY_TYPE(page_actions::PageActionTrigger)
DEFINE_UI_CLASS_PROPERTY_TYPE(page_actions::PageActionEntryPoint)

namespace page_actions {

namespace {

std::optional<SidePanelOpenTrigger> GetSidePanelOpenTriggerForPageAction(
    actions::ActionId action_id) {
  switch (action_id) {
    case kActionSidePanelShowReadAnything:
      return SidePanelOpenTrigger::kReadAnythingOmniboxChip;
    case kActionSidePanelShowLensOverlayResults:
      return SidePanelOpenTrigger::kSideSearchPageAction;
    case kActionSidePanelShowContextualTasks:
      return SidePanelOpenTrigger::kContextualTasks;
    default:
      return std::nullopt;
  }
}

}  // namespace

DEFINE_UI_CLASS_PROPERTY_KEY(std::underlying_type_t<PageActionTrigger>,
                             kPageActionTriggerKey,
                             kInvalidPageActionTrigger)
DEFINE_UI_CLASS_PROPERTY_KEY(std::underlying_type_t<PageActionEntryPoint>,
                             kPageActionEntryPointKey,
                             kInvalidPageActionEntryPoint)

actions::ActionInvocationContext BuildPageActionInvocationContext(
    actions::ActionId action_id,
    PageActionTrigger trigger,
    PageActionEntryPoint entry_point) {
  auto builder = actions::ActionInvocationContext::Builder()
                     .SetProperty(kPageActionTriggerKey, trigger)
                     .SetProperty(kPageActionEntryPointKey, entry_point);
  if (const std::optional<SidePanelOpenTrigger> side_panel_trigger =
          GetSidePanelOpenTriggerForPageAction(action_id)) {
    return std::move(builder)
        .SetProperty(kSidePanelOpenTriggerKey, *side_panel_trigger)
        .Build();
  }
  return std::move(builder).Build();
}

}  // namespace page_actions
