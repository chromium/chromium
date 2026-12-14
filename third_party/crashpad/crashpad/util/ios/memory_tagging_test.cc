// Copyright 2026 The Crashpad Authors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "util/ios/memory_tagging.h"

#include "gtest/gtest.h"

namespace crashpad {
namespace test {
namespace {

TEST(MemoryTaggingTest, ConsistentCaching) {
  const bool first = internal::IsMemoryTaggingEnabled();
  EXPECT_EQ(internal::IsMemoryTaggingEnabled(), first);
  EXPECT_EQ(internal::IsMemoryTaggingEnabled(), first);
  EXPECT_EQ(internal::IsHardwareMemoryTaggingEnabled(), first);
}

TEST(MemoryTaggingTest, ScopedForceForTesting) {
  const bool baseline = internal::IsMemoryTaggingEnabled();
  EXPECT_EQ(internal::IsHardwareMemoryTaggingEnabled(), baseline);
  {
    internal::ScopedForceMemoryTaggingForTesting force_outer;
    EXPECT_TRUE(internal::IsMemoryTaggingEnabled());
    EXPECT_EQ(internal::IsHardwareMemoryTaggingEnabled(), baseline);
    {
      internal::ScopedForceMemoryTaggingForTesting force_inner;
      EXPECT_TRUE(internal::IsMemoryTaggingEnabled());
      EXPECT_EQ(internal::IsHardwareMemoryTaggingEnabled(), baseline);
    }
    EXPECT_TRUE(internal::IsMemoryTaggingEnabled());
    EXPECT_EQ(internal::IsHardwareMemoryTaggingEnabled(), baseline);
  }
  EXPECT_EQ(internal::IsMemoryTaggingEnabled(), baseline);
  EXPECT_EQ(internal::IsHardwareMemoryTaggingEnabled(), baseline);
}

}  // namespace
}  // namespace test
}  // namespace crashpad
