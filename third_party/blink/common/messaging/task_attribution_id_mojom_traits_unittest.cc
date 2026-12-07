// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/messaging/task_attribution_id_mojom_traits.h"

#include <limits>

#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/scheduler/task_attribution_id.h"
#include "third_party/blink/public/mojom/messaging/task_attribution_id.mojom.h"

namespace blink {
namespace {

using scheduler::TaskAttributionId;
using scheduler::TaskAttributionIdType;

TEST(TaskAttributionIdMojomTraitsTest, ValidIdsRoundTrip) {
  const TaskAttributionIdType kValidValues[] = {
      1,
      TaskAttributionId::NextId().value(),
      static_cast<TaskAttributionIdType>(std::numeric_limits<uint32_t>::max()) +
          1,
      TaskAttributionId::kMaxValidId,
  };

  for (TaskAttributionIdType value : kValidValues) {
    TaskAttributionId input(value);
    TaskAttributionId output;
    EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::TaskAttributionId>(
        input, output));
    EXPECT_EQ(output, input);
  }
}

TEST(TaskAttributionIdMojomTraitsTest, InvalidIdsRejected) {
  const TaskAttributionIdType kInvalidValues[] = {
      0,
      TaskAttributionId::kMaxValidId + 1,
      std::numeric_limits<TaskAttributionIdType>::max(),
  };

  for (TaskAttributionIdType value : kInvalidValues) {
    TaskAttributionId input(value);
    TaskAttributionId output;
    EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::TaskAttributionId>(
        input, output));
  }
}

}  // namespace
}  // namespace blink
