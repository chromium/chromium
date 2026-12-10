// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/ttc/ttc_overflow_menu_model.h"

#include "chrome/browser/ui/views/ttc/test/fake_ttc_view_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/menu_model.h"

namespace ttc {

namespace {

class TtcOverflowMenuModelTest : public testing::Test {
 protected:
  FakeTtcViewDelegate delegate_;
  TtcOverflowMenuModel model_{delegate_};
};

TEST_F(TtcOverflowMenuModelTest, HasPinItemThenCloseItem) {
  ASSERT_EQ(model_.GetItemCount(), 3u);
  EXPECT_EQ(model_.GetTypeAt(0), ui::MenuModel::TYPE_CHECK);
  EXPECT_EQ(model_.GetLabelAt(0),
            l10n_util::GetStringUTF16(IDS_TTC_OVERFLOW_MENU_PIN));
  EXPECT_EQ(model_.GetElementIdentifierAt(0),
            TtcOverflowMenuModel::kPinItemElementId);
  EXPECT_EQ(model_.GetTypeAt(1), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(model_.GetTypeAt(2), ui::MenuModel::TYPE_COMMAND);
  EXPECT_EQ(model_.GetLabelAt(2),
            l10n_util::GetStringUTF16(IDS_TTC_OVERFLOW_MENU_CLOSE));
  EXPECT_EQ(model_.GetElementIdentifierAt(2),
            TtcOverflowMenuModel::kCloseItemElementId);
}

TEST_F(TtcOverflowMenuModelTest, PinItemPinsToolbarButton) {
  EXPECT_FALSE(model_.IsItemCheckedAt(0));

  model_.ActivatedAt(0);
  EXPECT_TRUE(delegate_.IsPinnedToToolbar());
  EXPECT_TRUE(model_.IsItemCheckedAt(0));

  model_.ActivatedAt(0);
  EXPECT_FALSE(delegate_.IsPinnedToToolbar());
  EXPECT_FALSE(model_.IsItemCheckedAt(0));
}

TEST_F(TtcOverflowMenuModelTest, CloseItemEndsSession) {
  model_.ActivatedAt(2);
  EXPECT_EQ(delegate_.end_session_count(), 1);
}

}  // namespace

}  // namespace ttc
