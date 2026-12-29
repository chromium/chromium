// Copyright 2022 The Abseil Authors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "absl/crc/internal/crc_cord_state.h"

#include <utility>

#include "gtest/gtest.h"
#include "absl/crc/crc32c.h"

namespace {

TEST(CrcCordState, Default) {
  absl::crc_internal::CrcCordState state;
  const absl::crc_internal::CrcCordState::Rep* empty_rep = &state.rep();
  EXPECT_TRUE(state.IsNormalized());
  EXPECT_EQ(state.Checksum(), absl::crc32c_t{0});
  state.Normalize();
  EXPECT_EQ(&state.rep(), empty_rep);
  EXPECT_EQ(state.Checksum(), absl::crc32c_t{0});
}

TEST(CrcCordState, DefaultSharesEmptyRepAndDetachesOnMutation) {
  absl::crc_internal::CrcCordState a;
  absl::crc_internal::CrcCordState b;
  const absl::crc_internal::CrcCordState::Rep* empty_rep = &a.rep();
  EXPECT_EQ(&b.rep(), empty_rep);

  absl::crc_internal::CrcCordState::Rep* rep = a.mutable_rep();
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));
  EXPECT_NE(&a.rep(), empty_rep);
  EXPECT_EQ(a.Checksum(), absl::crc32c_t{1000});
  EXPECT_EQ(b.Checksum(), absl::crc32c_t{0});
}

TEST(CrcCordState, CopyAndAssignEmptyStatesShareEmptyRep) {
  absl::crc_internal::CrcCordState empty;
  const absl::crc_internal::CrcCordState::Rep* empty_rep = &empty.rep();

  absl::crc_internal::CrcCordState non_empty;
  non_empty.mutable_rep()->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));

  absl::crc_internal::CrcCordState copy = empty;
  EXPECT_EQ(&copy.rep(), empty_rep);

  copy = non_empty;
  EXPECT_EQ(&copy.rep(), &non_empty.rep());

  copy = empty;
  EXPECT_EQ(&copy.rep(), empty_rep);
}

TEST(CrcCordState, SharedNonEmptyStateDetachesOnMutationAndReusesWhenUnique) {
  absl::crc_internal::CrcCordState orig;
  absl::crc_internal::CrcCordState::Rep* orig_rep = orig.mutable_rep();
  orig_rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));

  absl::crc_internal::CrcCordState copy = orig;
  EXPECT_EQ(&copy.rep(), orig_rep);

  absl::crc_internal::CrcCordState::Rep* copy_rep = copy.mutable_rep();
  EXPECT_NE(copy_rep, orig_rep);
  EXPECT_EQ(copy.Checksum(), absl::crc32c_t{1000});
  copy_rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(2000, absl::crc32c_t{2000}));

  EXPECT_EQ(orig.Checksum(), absl::crc32c_t{1000});
  EXPECT_EQ(orig.mutable_rep(), orig_rep);
  EXPECT_EQ(copy.Checksum(), absl::crc32c_t{2000});
}

TEST(CrcCordState, Normalize) {
  absl::crc_internal::CrcCordState state;
  auto* rep = state.mutable_rep();
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(2000, absl::crc32c_t{2000}));
  rep->removed_prefix =
      absl::crc_internal::CrcCordState::PrefixCrc(500, absl::crc32c_t{500});

  // The removed_prefix means state is not normalized.
  EXPECT_FALSE(state.IsNormalized());

  absl::crc32c_t crc = state.Checksum();
  state.Normalize();
  EXPECT_TRUE(state.IsNormalized());

  // The checksum should not change as a result of calling Normalize().
  EXPECT_EQ(state.Checksum(), crc);
  EXPECT_EQ(rep->removed_prefix.length, 0);
}

TEST(CrcCordState, Copy) {
  absl::crc_internal::CrcCordState state;
  auto* rep = state.mutable_rep();
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));

  absl::crc_internal::CrcCordState copy = state;

  EXPECT_EQ(state.Checksum(), absl::crc32c_t{1000});
  EXPECT_EQ(copy.Checksum(), absl::crc32c_t{1000});
}

TEST(CrcCordState, UnsharedSelfCopy) {
  absl::crc_internal::CrcCordState state;
  auto* rep = state.mutable_rep();
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));

  const absl::crc_internal::CrcCordState& ref = state;
  state = ref;

  EXPECT_EQ(state.Checksum(), absl::crc32c_t{1000});
}

TEST(CrcCordState, Move) {
  const absl::crc_internal::CrcCordState empty;
  absl::crc_internal::CrcCordState state;
  auto* rep = state.mutable_rep();
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));

  absl::crc_internal::CrcCordState moved = std::move(state);
  EXPECT_EQ(moved.Checksum(), absl::crc32c_t{1000});
  EXPECT_EQ(&state.rep(), &empty.rep());  // NOLINT(bugprone-use-after-move)
}

TEST(CrcCordState, MoveAssign) {
  const absl::crc_internal::CrcCordState empty;
  absl::crc_internal::CrcCordState src;
  absl::crc_internal::CrcCordState::Rep* src_rep = src.mutable_rep();
  src_rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));

  absl::crc_internal::CrcCordState dst;
  dst.mutable_rep()->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(500, absl::crc32c_t{500}));

  dst = std::move(src);
  EXPECT_EQ(dst.mutable_rep(), src_rep);
  EXPECT_EQ(dst.Checksum(), absl::crc32c_t{1000});
  EXPECT_EQ(&src.rep(), &empty.rep());  // NOLINT(bugprone-use-after-move)
}

TEST(CrcCordState, UnsharedSelfMove) {
  absl::crc_internal::CrcCordState state;
  auto* rep = state.mutable_rep();
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));

  absl::crc_internal::CrcCordState& ref = state;
  state = std::move(ref);

  EXPECT_EQ(state.Checksum(), absl::crc32c_t{1000});
}

TEST(CrcCordState, PoisonDefault) {
  absl::crc_internal::CrcCordState state;
  const absl::crc_internal::CrcCordState::Rep* empty_rep = &state.rep();
  state.Poison();
  EXPECT_NE(&state.rep(), empty_rep);
  EXPECT_NE(state.Checksum(), absl::crc32c_t{0});

  const absl::crc_internal::CrcCordState fresh;
  EXPECT_EQ(fresh.Checksum(), absl::crc32c_t{0});
}

TEST(CrcCordState, PoisonData) {
  absl::crc_internal::CrcCordState state;
  auto* rep = state.mutable_rep();
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(1000, absl::crc32c_t{1000}));
  rep->prefix_crc.push_back(
      absl::crc_internal::CrcCordState::PrefixCrc(2000, absl::crc32c_t{2000}));
  rep->removed_prefix =
      absl::crc_internal::CrcCordState::PrefixCrc(500, absl::crc32c_t{500});

  absl::crc32c_t crc = state.Checksum();
  state.Poison();
  EXPECT_NE(state.Checksum(), crc);
}

}  // namespace
