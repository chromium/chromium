// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_VOICE_OVERFLOW_MENU_MODEL_ADAPTER_H_
#define CHROME_BROWSER_UI_VIEWS_VOICE_OVERFLOW_MENU_MODEL_ADAPTER_H_

#include <cstddef>
#include <map>

#include "base/memory/weak_ptr.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/view_tracker.h"

namespace ui {
class Event;
class MenuModel;
}  // namespace ui

namespace views {
class MenuItemView;
}  // namespace views

namespace voice {

// Adapts the model of a voice feature's "more options" menu. Check items are
// shown as rows with a switch, and selecting them keeps the menu open.
class OverflowMenuModelAdapter : public views::MenuModelAdapter {
 public:
  // `model` must outlive the adapter.
  explicit OverflowMenuModelAdapter(ui::MenuModel& model);
  OverflowMenuModelAdapter(const OverflowMenuModelAdapter&) = delete;
  OverflowMenuModelAdapter& operator=(const OverflowMenuModelAdapter&) = delete;
  ~OverflowMenuModelAdapter() override;

 private:
  // views::MenuModelAdapter:
  void BuildMenu(views::MenuItemView* menu) override;
  views::MenuItemView* AppendMenuItem(views::MenuItemView* menu,
                                      ui::MenuModel* model,
                                      size_t index) override;

  // views::MenuDelegate:
  void ExecuteCommand(int id, int mouse_event_flags) override;
  bool ShouldExecuteCommandWithoutClosingMenu(int id,
                                              const ui::Event& e) override;

  std::map<int, views::ViewTracker> switches_;
  base::WeakPtrFactory<OverflowMenuModelAdapter> weak_factory_{this};
};

}  // namespace voice

#endif  // CHROME_BROWSER_UI_VIEWS_VOICE_OVERFLOW_MENU_MODEL_ADAPTER_H_
