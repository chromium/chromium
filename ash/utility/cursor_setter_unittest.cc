// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/utility/cursor_setter.h"

#include "ash/shell.h"
#include "ash/test/ash_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/window.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/wm/core/cursor_manager.h"

namespace ash {

using CursorSetterTest = AshTestBase;

TEST_F(CursorSetterTest, LocksCursorOnInitialUpdateWhenUnchanged) {
  wm::CursorManager* cursor_manager = Shell::Get()->cursor_manager();
  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  cursor_manager->SetCursor(ui::mojom::CursorType::kPointer);
  cursor_manager->ShowCursor();
  ASSERT_FALSE(cursor_manager->IsCursorLocked());

  CursorSetter cursor_setter;
  cursor_setter.UpdateCursor(root_window, ui::mojom::CursorType::kPointer);
  EXPECT_TRUE(cursor_manager->IsCursorLocked());

  // Other callers cannot override the cursor while `CursorSetter` holds the
  // lock.
  cursor_manager->SetCursor(ui::mojom::CursorType::kIBeam);
  EXPECT_EQ(cursor_manager->GetCursor().type(),
            ui::mojom::CursorType::kPointer);

  cursor_setter.ResetCursor();
  EXPECT_FALSE(cursor_manager->IsCursorLocked());

  cursor_manager->SetCursor(ui::mojom::CursorType::kIBeam);
  EXPECT_EQ(cursor_manager->GetCursor().type(), ui::mojom::CursorType::kIBeam);
}

TEST_F(CursorSetterTest, LocksCursorOnUpdateAfterResetWhenUnchanged) {
  wm::CursorManager* cursor_manager = Shell::Get()->cursor_manager();
  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  cursor_manager->SetCursor(ui::mojom::CursorType::kPointer);
  cursor_manager->ShowCursor();
  ASSERT_FALSE(cursor_manager->IsCursorLocked());

  {
    CursorSetter cursor_setter;
    cursor_setter.UpdateCursor(root_window, ui::mojom::CursorType::kHand);
    ASSERT_TRUE(cursor_manager->IsCursorLocked());
    ASSERT_EQ(cursor_manager->GetCursor().type(), ui::mojom::CursorType::kHand);

    cursor_setter.ResetCursor();
    ASSERT_FALSE(cursor_manager->IsCursorLocked());
    ASSERT_EQ(cursor_manager->GetCursor().type(),
              ui::mojom::CursorType::kPointer);

    // Re-applying the original unchanged cursor after `ResetCursor()` must
    // re-acquire the lock.
    cursor_setter.UpdateCursor(root_window, ui::mojom::CursorType::kPointer);
    EXPECT_TRUE(cursor_manager->IsCursorLocked());

    cursor_manager->SetCursor(ui::mojom::CursorType::kIBeam);
    EXPECT_EQ(cursor_manager->GetCursor().type(),
              ui::mojom::CursorType::kPointer);
  }

  EXPECT_FALSE(cursor_manager->IsCursorLocked());
}

TEST_F(CursorSetterTest, DoesNotOverrideAlreadyLockedCursor) {
  wm::CursorManager* cursor_manager = Shell::Get()->cursor_manager();
  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  cursor_manager->SetCursor(ui::mojom::CursorType::kPointer);
  cursor_manager->LockCursor();
  ASSERT_TRUE(cursor_manager->IsCursorLocked());

  {
    CursorSetter cursor_setter;
    cursor_setter.UpdateCursor(root_window, ui::mojom::CursorType::kHand);
    EXPECT_EQ(cursor_manager->GetCursor().type(),
              ui::mojom::CursorType::kPointer);
  }

  EXPECT_TRUE(cursor_manager->IsCursorLocked());
  cursor_manager->UnlockCursor();
}

}  // namespace ash
