// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/ui/password_note_cell.h"

#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using PasswordNoteCellTest = PlatformTest;

// Tests that `-prepareForReuse` resets validation state while preserving
// `iconView` and restoring the semantic text color.
TEST_F(PasswordNoteCellTest, PrepareForReusePreservesIconViewAndTextColor) {
  UIColor* primary_text_color = [UIColor colorNamed:kTextPrimaryColor];
  ASSERT_TRUE(primary_text_color);

  PasswordNoteCell* cell =
      [[PasswordNoteCell alloc] initWithStyle:UITableViewCellStyleDefault
                              reuseIdentifier:PasswordNoteCell.reuseID];

  UITextView* text_view = cell.textView;
  UIImageView* original_icon_view = cell.iconView;
  ASSERT_TRUE(original_icon_view);
  EXPECT_TRUE(original_icon_view.hidden);
  EXPECT_NSEQ(text_view.textColor, primary_text_color);

  [cell configureCell];
  text_view.text = @"Note exceeding limit";
  [cell setValid:NO];
  EXPECT_FALSE(original_icon_view.hidden);
  EXPECT_TRUE(original_icon_view.image);
  EXPECT_NSEQ(text_view.textColor, [UIColor colorNamed:kRedColor]);

  [cell prepareForReuse];
  EXPECT_EQ(cell.iconView, original_icon_view);
  EXPECT_TRUE(original_icon_view.hidden);
  EXPECT_FALSE(original_icon_view.image);
  EXPECT_NSEQ(cell.textLabel.text, @"");
  EXPECT_NSEQ(text_view.text, @"");
  EXPECT_NSEQ(text_view.textColor, primary_text_color);

  // Re-entering an invalid state after reuse still displays the error icon.
  [cell setValid:NO];
  EXPECT_FALSE(original_icon_view.hidden);
  EXPECT_TRUE(original_icon_view.image);
  EXPECT_NSEQ(text_view.textColor, [UIColor colorNamed:kRedColor]);
}

}  // namespace
