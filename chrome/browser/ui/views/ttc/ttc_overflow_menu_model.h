// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TTC_TTC_OVERFLOW_MENU_MODEL_H_
#define CHROME_BROWSER_UI_VIEWS_TTC_TTC_OVERFLOW_MENU_MODEL_H_

#include "base/memory/raw_ref.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/menus/simple_menu_model.h"

namespace ttc {

class TtcViewDelegate;

// The model of TTC's "more options" menu. Any TTC surface can show it.
class TtcOverflowMenuModel : public ui::SimpleMenuModel,
                             public ui::SimpleMenuModel::Delegate {
 public:
  // `delegate` must outlive the model.
  explicit TtcOverflowMenuModel(TtcViewDelegate& delegate);
  TtcOverflowMenuModel(const TtcOverflowMenuModel&) = delete;
  TtcOverflowMenuModel& operator=(const TtcOverflowMenuModel&) = delete;
  ~TtcOverflowMenuModel() override;

  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kPinItemElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kCloseItemElementId);

 private:
  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override;
  void ExecuteCommand(int command_id, int event_flags) override;

  const raw_ref<TtcViewDelegate> delegate_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_UI_VIEWS_TTC_TTC_OVERFLOW_MENU_MODEL_H_
