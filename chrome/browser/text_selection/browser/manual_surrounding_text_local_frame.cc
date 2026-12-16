// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/manual_surrounding_text_local_frame.h"

#include <stdint.h>

#include <string>
#include <utility>

#include "testing/gtest/include/gtest/gtest.h"

namespace text_selection {

ManualSurroundingTextLocalFrame::ManualSurroundingTextLocalFrame() = default;
ManualSurroundingTextLocalFrame::~ManualSurroundingTextLocalFrame() = default;

void ManualSurroundingTextLocalFrame::GetTextSurroundingSelection(
    uint32_t max_length,
    GetTextSurroundingSelectionCallback callback) {
  pending_callbacks_.push_back(std::move(callback));
}

void ManualSurroundingTextLocalFrame::Reply(const std::u16string& text,
                                            uint32_t start,
                                            uint32_t end) {
  ASSERT_FALSE(pending_callbacks_.empty());
  GetTextSurroundingSelectionCallback callback =
      std::move(pending_callbacks_.front());
  pending_callbacks_.pop_front();
  std::move(callback).Run(text, start, end);
}

}  // namespace text_selection
