// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/frame_generator/composite_workflow_frame_generator.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "remoting/test/frame_generator/frame_generator.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting {

namespace {

webrtc::DesktopSize TestSize() {
  return webrtc::DesktopSize(8, 8);
}

constexpr double kTestFps = 30.0;

// Encodes (scenario_tag, sequence_index) into the first byte of pixels (0,0)
// and (1,0) of a small BasicDesktopFrame so tests can verify phase routing and
// static pause copies without spawning Headless Chrome.
class TaggedFrameGenerator : public FrameGenerator {
 public:
  TaggedFrameGenerator(uint8_t tag,
                       const webrtc::DesktopSize& size,
                       int max_frames,
                       int fail_at_index = -1,
                       int* live_count = nullptr)
      : tag_(tag),
        size_(size),
        max_frames_(max_frames),
        fail_at_index_(fail_at_index),
        live_count_(live_count) {
    if (live_count_) {
      ++(*live_count_);
    }
  }

  ~TaggedFrameGenerator() override {
    if (live_count_) {
      --(*live_count_);
    }
  }

  std::unique_ptr<webrtc::DesktopFrame> GenerateFrame() override {
    if (next_index_ >= max_frames_ || next_index_ == fail_at_index_) {
      return nullptr;
    }
    auto frame = std::make_unique<webrtc::BasicDesktopFrame>(size_);
    *frame->GetFrameDataAtPos({0, 0}) = tag_;
    *frame->GetFrameDataAtPos({1, 0}) =
        static_cast<uint8_t>(next_index_ & 0xff);
    ++next_index_;
    return frame;
  }

 private:
  uint8_t tag_;
  webrtc::DesktopSize size_;
  int max_frames_;
  int fail_at_index_;
  int next_index_ = 0;
  raw_ptr<int> live_count_ = nullptr;
};

uint8_t TagForScenario(std::string_view scenario) {
  if (scenario == "desktop_clock") {
    return 1;
  }
  if (scenario == "scroll_vertical") {
    return 2;
  }
  if (scenario == "moving_window") {
    return 3;
  }
  if (scenario == "chaos_stress") {
    return 4;
  }
  return 0;
}

struct PhaseExpectation {
  int total_frames;
  int p1_clock;
  int p2_scroll;
  int p3_pause;
  int p4_window;
  int p5_chaos;
  int p6_clock;
};

class CompositeWorkflowPhaseTest
    : public ::testing::TestWithParam<PhaseExpectation> {};

TEST_P(CompositeWorkflowPhaseTest, GeneratesExpectedPhasesAndPauseCopies) {
  const PhaseExpectation& p = GetParam();
  base::flat_map<std::string, int> requested_counts;
  auto factory = base::BindRepeating(
      [](base::flat_map<std::string, int>* counts, std::string_view scenario,
         const webrtc::DesktopSize& size, int frame_count,
         double fps) -> std::unique_ptr<FrameGenerator> {
        EXPECT_TRUE(size.equals(TestSize()));
        EXPECT_DOUBLE_EQ(fps, kTestFps);
        EXPECT_GT(frame_count, 0);
        (*counts)[std::string(scenario)] = frame_count;
        return std::make_unique<TaggedFrameGenerator>(TagForScenario(scenario),
                                                      size, frame_count);
      },
      base::Unretained(&requested_counts));

  CompositeWorkflowFrameGenerator generator(p.total_frames, kTestFps,
                                            TestSize(), factory);
  ASSERT_TRUE(generator.Initialize());

  EXPECT_EQ(requested_counts["desktop_clock"], p.p1_clock + p.p6_clock);
  if (p.p2_scroll > 0) {
    EXPECT_EQ(requested_counts["scroll_vertical"], p.p2_scroll);
  } else {
    EXPECT_FALSE(requested_counts.contains("scroll_vertical"));
  }
  if (p.p4_window > 0) {
    EXPECT_EQ(requested_counts["moving_window"], p.p4_window);
  } else {
    EXPECT_FALSE(requested_counts.contains("moving_window"));
  }
  if (p.p5_chaos > 0) {
    EXPECT_EQ(requested_counts["chaos_stress"], p.p5_chaos);
  } else {
    EXPECT_FALSE(requested_counts.contains("chaos_stress"));
  }

  std::vector<std::unique_ptr<webrtc::DesktopFrame>> frames;
  while (auto frame = generator.GenerateFrame()) {
    frames.push_back(std::move(frame));
  }
  ASSERT_EQ(frames.size(), base::checked_cast<size_t>(p.total_frames));

  size_t idx = 0;
  for (int i = 0; i < p.p1_clock; ++i, ++idx) {
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({0, 0}),
              TagForScenario("desktop_clock"));
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({1, 0}),
              static_cast<uint8_t>(i & 0xff));
  }
  uint8_t last_scroll_seq = 0;
  for (int i = 0; i < p.p2_scroll; ++i, ++idx) {
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({0, 0}),
              TagForScenario("scroll_vertical"));
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({1, 0}),
              static_cast<uint8_t>(i & 0xff));
    last_scroll_seq = *frames[idx]->GetFrameDataAtPos({1, 0});
  }
  for (int i = 0; i < p.p3_pause; ++i, ++idx) {
    // Pause repeats the final scroll frame byte-for-byte.
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({0, 0}),
              TagForScenario("scroll_vertical"));
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({1, 0}), last_scroll_seq);
  }
  for (int i = 0; i < p.p4_window; ++i, ++idx) {
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({0, 0}),
              TagForScenario("moving_window"));
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({1, 0}),
              static_cast<uint8_t>(i & 0xff));
  }
  for (int i = 0; i < p.p5_chaos; ++i, ++idx) {
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({0, 0}),
              TagForScenario("chaos_stress"));
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({1, 0}),
              static_cast<uint8_t>(i & 0xff));
  }
  for (int i = 0; i < p.p6_clock; ++i, ++idx) {
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({0, 0}),
              TagForScenario("desktop_clock"));
    EXPECT_EQ(*frames[idx]->GetFrameDataAtPos({1, 0}),
              static_cast<uint8_t>((p.p1_clock + i) & 0xff));
  }
  EXPECT_EQ(generator.GenerateFrame(), nullptr);
}

INSTANTIATE_TEST_SUITE_P(AllTotalFrames,
                         CompositeWorkflowPhaseTest,
                         ::testing::Values(PhaseExpectation{.total_frames = 1,
                                                            .p1_clock = 1,
                                                            .p2_scroll = 0,
                                                            .p3_pause = 0,
                                                            .p4_window = 0,
                                                            .p5_chaos = 0,
                                                            .p6_clock = 0},
                                           PhaseExpectation{.total_frames = 2,
                                                            .p1_clock = 1,
                                                            .p2_scroll = 1,
                                                            .p3_pause = 0,
                                                            .p4_window = 0,
                                                            .p5_chaos = 0,
                                                            .p6_clock = 0},
                                           PhaseExpectation{.total_frames = 3,
                                                            .p1_clock = 1,
                                                            .p2_scroll = 1,
                                                            .p3_pause = 1,
                                                            .p4_window = 0,
                                                            .p5_chaos = 0,
                                                            .p6_clock = 0},
                                           PhaseExpectation{.total_frames = 7,
                                                            .p1_clock = 1,
                                                            .p2_scroll = 2,
                                                            .p3_pause = 1,
                                                            .p4_window = 1,
                                                            .p5_chaos = 1,
                                                            .p6_clock = 1},
                                           PhaseExpectation{.total_frames = 120,
                                                            .p1_clock = 24,
                                                            .p2_scroll = 30,
                                                            .p3_pause = 12,
                                                            .p4_window = 24,
                                                            .p5_chaos = 12,
                                                            .p6_clock = 18}));

TEST(CompositeWorkflowFrameGeneratorTest,
     InitializeFailsWhenSubGeneratorReturnsNull) {
  int created_count = 0;
  int live_count = 0;
  auto factory = base::BindRepeating(
      [](int* created, int* live, std::string_view scenario,
         const webrtc::DesktopSize& size, int frame_count,
         double /*fps*/) -> std::unique_ptr<FrameGenerator> {
        if (scenario == "moving_window") {
          return nullptr;
        }
        ++(*created);
        return std::make_unique<TaggedFrameGenerator>(
            TagForScenario(scenario), size, frame_count, /*fail_at_index=*/-1,
            live);
      },
      base::Unretained(&created_count), base::Unretained(&live_count));

  CompositeWorkflowFrameGenerator generator(/*total_frames=*/10, kTestFps,
                                            TestSize(), factory);
  EXPECT_FALSE(generator.Initialize());
  // Partially initialized sub-generators must be released immediately on
  // failure rather than kept alive until destruction.
  EXPECT_GT(created_count, 0);
  EXPECT_EQ(live_count, 0);
  EXPECT_EQ(generator.GenerateFrame(), nullptr);
}

TEST(CompositeWorkflowFrameGeneratorTest, GenerateBeforeInitializeReturnsNull) {
  auto factory = base::BindRepeating(
      [](std::string_view scenario, const webrtc::DesktopSize& size,
         int frame_count, double /*fps*/) -> std::unique_ptr<FrameGenerator> {
        return std::make_unique<TaggedFrameGenerator>(TagForScenario(scenario),
                                                      size, frame_count);
      });

  CompositeWorkflowFrameGenerator generator(/*total_frames=*/5, kTestFps,
                                            TestSize(), factory);
  EXPECT_EQ(generator.GenerateFrame(), nullptr);
}

TEST(CompositeWorkflowFrameGeneratorTest,
     InitializeReleasesSubGeneratorFactory) {
  class ReleaseToken : public base::RefCounted<ReleaseToken> {
   public:
    explicit ReleaseToken(bool* released) : released_(released) {}

   private:
    friend class base::RefCounted<ReleaseToken>;
    ~ReleaseToken() { *released_ = true; }
    raw_ptr<bool> released_;
  };

  bool released = false;
  auto factory = base::BindRepeating(
      [](scoped_refptr<ReleaseToken> /*keep_alive*/, std::string_view scenario,
         const webrtc::DesktopSize& size, int frame_count,
         double /*fps*/) -> std::unique_ptr<FrameGenerator> {
        return std::make_unique<TaggedFrameGenerator>(TagForScenario(scenario),
                                                      size, frame_count);
      },
      base::MakeRefCounted<ReleaseToken>(&released));

  CompositeWorkflowFrameGenerator generator(/*total_frames=*/5, kTestFps,
                                            TestSize(), std::move(factory));
  EXPECT_FALSE(released);
  ASSERT_TRUE(generator.Initialize());
  EXPECT_TRUE(released);
}

TEST(CompositeWorkflowFrameGeneratorTest,
     PauseReturnsNullWhenLastScrollFrameFails) {
  auto factory = base::BindRepeating(
      [](std::string_view scenario, const webrtc::DesktopSize& size,
         int frame_count, double /*fps*/) -> std::unique_ptr<FrameGenerator> {
        int fail_idx = (scenario == "scroll_vertical") ? frame_count - 1 : -1;
        return std::make_unique<TaggedFrameGenerator>(
            TagForScenario(scenario), size, frame_count, fail_idx);
      });

  CompositeWorkflowFrameGenerator generator(/*total_frames=*/3, kTestFps,
                                            TestSize(), factory);
  ASSERT_TRUE(generator.Initialize());
  EXPECT_NE(generator.GenerateFrame(), nullptr);  // phase 1 clock
  EXPECT_EQ(generator.GenerateFrame(), nullptr);  // phase 2 scroll fails
  EXPECT_EQ(generator.GenerateFrame(), nullptr);  // phase 3 pause has no frame
}

}  // namespace

}  // namespace remoting
