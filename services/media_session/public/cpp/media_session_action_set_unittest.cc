// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/media_session/public/cpp/media_session_action_set.h"

#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace media_session {

TEST(MediaSessionActionSetTest, EmptySpan) {
  EXPECT_TRUE(ToMediaSessionActionSet({}).empty());
}

TEST(MediaSessionActionSetTest, ValidAndDuplicateActions) {
  const std::vector<mojom::MediaSessionAction> actions = {
      mojom::MediaSessionAction::kPlay,
      mojom::MediaSessionAction::kPause,
      mojom::MediaSessionAction::kPlay,
      mojom::MediaSessionAction::kSaveVideoFrame,
  };
  const MediaSessionActionSet expected = {
      mojom::MediaSessionAction::kPlay,
      mojom::MediaSessionAction::kPause,
      mojom::MediaSessionAction::kSaveVideoFrame,
  };
  EXPECT_EQ(ToMediaSessionActionSet(actions), expected);
}

TEST(MediaSessionActionSetTest, IgnoresUnknownActions) {
  constexpr mojom::MediaSessionAction kNegativeAction =
      static_cast<mojom::MediaSessionAction>(-1);
  constexpr mojom::MediaSessionAction kFutureAction =
      static_cast<mojom::MediaSessionAction>(
          static_cast<int>(mojom::MediaSessionAction::kMaxValue) + 1);
  const std::vector<mojom::MediaSessionAction> actions = {
      kNegativeAction,
      mojom::MediaSessionAction::kPlay,
      kFutureAction,
  };
  EXPECT_EQ(ToMediaSessionActionSet(actions),
            MediaSessionActionSet({mojom::MediaSessionAction::kPlay}));
}

}  // namespace media_session
