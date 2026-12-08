// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/example_descriptor.h"

#include <cstdint>
#include <limits>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/strings/grit/ui_strings.h"

namespace views::examples {

TEST(ExampleTitleTest, TitleFromString) {
  EXPECT_EQ("Test Example", ExampleTitle("Test Example").Get());
}

TEST(ExampleTitleTest, TitleFromMessageId) {
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_APP_OK),
            ExampleTitle(IDS_APP_OK).Get());
}

// The message ID isn't resolved when the title is created, so descriptors can
// be created before the resources that contain the titles are loaded.
// Resolving this ID would crash, since no resource contains it.
TEST(ExampleTitleTest, MessageIdIsNotResolvedOnCreation) {
  ExampleTitle title(std::numeric_limits<uint16_t>::max());
}

}  // namespace views::examples
