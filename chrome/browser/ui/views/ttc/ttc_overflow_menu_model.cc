// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/ttc/ttc_overflow_menu_model.h"

#include "base/notreached.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/ui/views/ttc/ttc_view_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_separator_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"

namespace ttc {

namespace {

enum Command {
  kPinCommand = 1,
  kCloseCommand,
};

ui::ImageModel GetIcon(const gfx::VectorIcon& icon) {
  return ui::ImageModel::FromVectorIcon(icon, ui::kColorMenuIcon,
                                        ui::SimpleMenuModel::kDefaultIconSize);
}

}  // namespace

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(TtcOverflowMenuModel, kPinItemElementId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(TtcOverflowMenuModel,
                                      kCloseItemElementId);

TtcOverflowMenuModel::TtcOverflowMenuModel(TtcViewDelegate& delegate)
    : ui::SimpleMenuModel(this), delegate_(delegate) {
  const bool rounded_icons = features::IsRoundedIconsEnabled();

  AddCheckItemWithStringId(kPinCommand, IDS_TTC_OVERFLOW_MENU_PIN);
  SetIcon(GetItemCount() - 1,
          GetIcon(rounded_icons ? kKeepIcon : kKeepOldIcon));
  SetElementIdentifierAt(GetItemCount() - 1, kPinItemElementId);

  AddSeparator(ui::NORMAL_SEPARATOR);

  AddItemWithStringIdAndIcon(
      kCloseCommand, IDS_TTC_OVERFLOW_MENU_CLOSE,
      GetIcon(rounded_icons ? vector_icons::kCloseIcon
                            : vector_icons::kCloseChromeRefreshOldIcon));
  SetElementIdentifierAt(GetItemCount() - 1, kCloseItemElementId);
}

TtcOverflowMenuModel::~TtcOverflowMenuModel() = default;

bool TtcOverflowMenuModel::IsCommandIdChecked(int command_id) const {
  switch (command_id) {
    case kPinCommand:
      return delegate_->IsPinnedToToolbar();
    default:
      return false;
  }
}

void TtcOverflowMenuModel::ExecuteCommand(int command_id, int event_flags) {
  switch (command_id) {
    case kPinCommand:
      delegate_->SetPinnedToToolbar(!delegate_->IsPinnedToToolbar());
      return;
    case kCloseCommand:
      delegate_->EndSessionAsync();
      return;
    default:
      NOTREACHED();
  }
}

}  // namespace ttc
