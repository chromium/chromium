// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/frame_generator/composite_workflow_frame_generator.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/numerics/safe_conversions.h"
#include "remoting/test/frame_generator/frame_generator.h"
#include "remoting/test/frame_generator/headless_frame_generator.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting {

namespace {

std::unique_ptr<FrameGenerator> CreateHeadlessSubGenerator(
    const base::FilePath& chrome_path,
    std::string_view scenario,
    const webrtc::DesktopSize& size,
    int frame_count,
    double fps) {
  auto gen = std::make_unique<HeadlessFrameGenerator>(std::string(scenario),
                                                      size, frame_count, fps);
  if (!chrome_path.empty()) {
    gen->SetChromePath(chrome_path);
  }
  if (!gen->Initialize()) {
    return nullptr;
  }
  return gen;
}

}  // namespace

CompositeWorkflowFrameGenerator::CompositeWorkflowFrameGenerator(
    int total_frames,
    double fps,
    const webrtc::DesktopSize& size,
    const base::FilePath& chrome_path)
    : CompositeWorkflowFrameGenerator(
          total_frames,
          fps,
          size,
          base::BindRepeating(&CreateHeadlessSubGenerator, chrome_path)) {}

CompositeWorkflowFrameGenerator::CompositeWorkflowFrameGenerator(
    int total_frames,
    double fps,
    const webrtc::DesktopSize& size,
    SubGeneratorFactory sub_generator_factory)
    : size_(size),
      fps_(fps),
      total_frames_(total_frames),
      sub_generator_factory_(std::move(sub_generator_factory)) {
  CHECK_GT(total_frames_, 0);
  CHECK(sub_generator_factory_);
  p1_end_ = PhaseEnd(total_frames_, 0, 20);
  p2_end_ = PhaseEnd(total_frames_, p1_end_, 45);
  p3_end_ = PhaseEnd(total_frames_, p2_end_, 55);
  p4_end_ = PhaseEnd(total_frames_, p3_end_, 75);
  p5_end_ = PhaseEnd(total_frames_, p4_end_, 85);
}

CompositeWorkflowFrameGenerator::~CompositeWorkflowFrameGenerator() = default;

bool CompositeWorkflowFrameGenerator::Initialize() {
  CHECK(!initialize_attempted_);
  initialize_attempted_ = true;

  // Move the factory out before invoking so any bound state is released as
  // soon as this single-use call finishes.
  SubGeneratorFactory factory = std::move(sub_generator_factory_);
  auto init_sub = [&](std::string_view name, int frames,
                      std::unique_ptr<FrameGenerator>& out) -> bool {
    if (frames <= 0) {
      return true;
    }
    auto gen = factory.Run(name, size_, frames, fps_);
    if (!gen) {
      return false;
    }
    out = std::move(gen);
    return true;
  };

  const int clock_frames = p1_end_ + (total_frames_ - p5_end_);
  const int scroll_frames = p2_end_ - p1_end_;
  const int window_frames = p4_end_ - p3_end_;
  const int chaos_frames = p5_end_ - p4_end_;

  if (!init_sub("desktop_clock", clock_frames, clock_gen_) ||
      !init_sub("scroll_vertical", scroll_frames, scroll_gen_) ||
      !init_sub("moving_window", window_frames, window_gen_) ||
      !init_sub("chaos_stress", chaos_frames, chaos_gen_)) {
    clock_gen_.reset();
    scroll_gen_.reset();
    window_gen_.reset();
    chaos_gen_.reset();
    return false;
  }

  initialized_ = true;
  return true;
}

std::unique_ptr<webrtc::DesktopFrame>
CompositeWorkflowFrameGenerator::GenerateFrame() {
  if (!initialized_ || frame_index_ >= total_frames_) {
    return nullptr;
  }

  const int idx = frame_index_++;
  if (idx < p1_end_) {
    return clock_gen_->GenerateFrame();
  }
  if (idx < p2_end_) {
    auto frame = scroll_gen_->GenerateFrame();
    if (frame && idx + 1 == p2_end_ && p3_end_ > p2_end_) {
      last_scroll_frame_.reset(webrtc::BasicDesktopFrame::CopyOf(*frame));
    }
    return frame;
  }
  if (idx < p3_end_) {
    // Static reading pause: return an identical copy of the last scroll frame
    // so downstream frame differs produce an empty `updated_region()`.
    if (!last_scroll_frame_) {
      return nullptr;
    }
    if (idx + 1 == p3_end_) {
      return std::move(last_scroll_frame_);
    }
    return base::WrapUnique(
        webrtc::BasicDesktopFrame::CopyOf(*last_scroll_frame_));
  }
  if (idx < p4_end_) {
    return window_gen_->GenerateFrame();
  }
  if (idx < p5_end_) {
    return chaos_gen_->GenerateFrame();
  }
  return clock_gen_->GenerateFrame();
}

// static
int CompositeWorkflowFrameGenerator::PhaseEnd(int total_frames,
                                              int prev_end,
                                              int percent) {
  const int64_t scaled = (int64_t{total_frames} * percent) / 100;
  return base::checked_cast<int>(std::min<int64_t>(
      int64_t{total_frames}, std::max<int64_t>(int64_t{prev_end} + 1, scaled)));
}

}  // namespace remoting
