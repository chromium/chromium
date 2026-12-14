// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/scoped_time.h"

#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ui {
namespace {

DEFINE_LOCAL_SCOPED_TIME_ID(kTestTimeA);
DEFINE_LOCAL_SCOPED_TIME_ID(kTestTimeB);

TEST(ScopedTimeTest, DefaultIsNull) {
  EXPECT_TRUE(ScopedTime::GetCurrent(kInputEventTime).is_null());
}

TEST(ScopedTimeTest, BindsAndRestoresAcrossNestedScopes) {
  const base::TimeTicks now = base::TimeTicks::Now();
  const base::TimeTicks outer_time = now - base::Milliseconds(20);
  const base::TimeTicks inner_time = now - base::Milliseconds(10);

  {
    ScopedTime outer(kInputEventTime, outer_time);
    EXPECT_EQ(outer_time, ScopedTime::GetCurrent(kInputEventTime));

    {
      ScopedTime inner(kInputEventTime, inner_time);
      EXPECT_EQ(inner_time, ScopedTime::GetCurrent(kInputEventTime));

      {
        ScopedTime cleared(kInputEventTime, base::TimeTicks());
        EXPECT_TRUE(ScopedTime::GetCurrent(kInputEventTime).is_null());
      }
      EXPECT_EQ(inner_time, ScopedTime::GetCurrent(kInputEventTime));
    }
    EXPECT_EQ(outer_time, ScopedTime::GetCurrent(kInputEventTime));
  }

  EXPECT_TRUE(ScopedTime::GetCurrent(kInputEventTime).is_null());
}

TEST(ScopedTimeTest, DistinctIdsDoNotCollide) {
  const base::TimeTicks now = base::TimeTicks::Now();
  const base::TimeTicks time_a1 = now - base::Milliseconds(30);
  const base::TimeTicks time_a2 = now - base::Milliseconds(20);
  const base::TimeTicks time_b1 = now - base::Milliseconds(10);

  EXPECT_TRUE(ScopedTime::GetCurrent(kTestTimeA).is_null());
  EXPECT_TRUE(ScopedTime::GetCurrent(kTestTimeB).is_null());

  {
    ScopedTime scope_a1(kTestTimeA, time_a1);
    EXPECT_EQ(time_a1, ScopedTime::GetCurrent(kTestTimeA));
    EXPECT_TRUE(ScopedTime::GetCurrent(kTestTimeB).is_null());

    {
      ScopedTime scope_b1(kTestTimeB, time_b1);
      EXPECT_EQ(time_a1, ScopedTime::GetCurrent(kTestTimeA));
      EXPECT_EQ(time_b1, ScopedTime::GetCurrent(kTestTimeB));

      {
        ScopedTime scope_a2(kTestTimeA, time_a2);
        EXPECT_EQ(time_a2, ScopedTime::GetCurrent(kTestTimeA));
        EXPECT_EQ(time_b1, ScopedTime::GetCurrent(kTestTimeB));
      }

      EXPECT_EQ(time_a1, ScopedTime::GetCurrent(kTestTimeA));
      EXPECT_EQ(time_b1, ScopedTime::GetCurrent(kTestTimeB));
    }

    EXPECT_EQ(time_a1, ScopedTime::GetCurrent(kTestTimeA));
    EXPECT_TRUE(ScopedTime::GetCurrent(kTestTimeB).is_null());
  }

  EXPECT_TRUE(ScopedTime::GetCurrent(kTestTimeA).is_null());
  EXPECT_TRUE(ScopedTime::GetCurrent(kTestTimeB).is_null());
}

}  // namespace
}  // namespace ui
