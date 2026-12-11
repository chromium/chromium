// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/selection_action_provider.h"

#include <utility>

namespace text_selection {

SelectionAction::SelectionAction(std::u16string pill_label,
                                 std::u16string menu_label,
                                 std::u16string accessible_name,
                                 SelectionActionProvider& provider)
    : pill_label(std::move(pill_label)),
      menu_label(std::move(menu_label)),
      accessible_name(std::move(accessible_name)),
      provider(provider) {}

SelectionAction::SelectionAction(const SelectionAction&) = default;
SelectionAction& SelectionAction::operator=(const SelectionAction&) = default;
SelectionAction::SelectionAction(SelectionAction&&) noexcept = default;
SelectionAction& SelectionAction::operator=(SelectionAction&&) noexcept =
    default;
SelectionAction::~SelectionAction() = default;

}  // namespace text_selection
