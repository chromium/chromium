// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_FRAME_GENERATOR_COMPOSITE_WORKFLOW_FRAME_GENERATOR_H_
#define REMOTING_TEST_FRAME_GENERATOR_COMPOSITE_WORKFLOW_FRAME_GENERATOR_H_

#include <memory>
#include <string_view>

#include "base/functional/callback.h"
#include "remoting/test/frame_generator/frame_generator.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace base {
class FilePath;
}  // namespace base

namespace webrtc {
class DesktopFrame;
}  // namespace webrtc

namespace remoting {

// Generates a 6-phase composite real-world desktop workflow sequence
// ("desktop_workflow") that transitions through consecutive regimes on a
// single persistent encoder/pipeline instance:
//   1. Idle desktop (`desktop_clock`, 0..20%).
//   2. App launch & vertical scroll (`scroll_vertical`, 20..45%).
//   3. Reading pause / static top-off (45..55%): repeats the final frame of
//      phase 2 so downstream frame differs emit an empty `updated_region()`.
//   4. Window drag / multitasking (`moving_window`, 55..75%).
//   5. Burst of full-screen activity (`chaos_stress`, 75..85%).
//   6. Clear desktop & return to idle recovery (`desktop_clock`, 85..100%).
class CompositeWorkflowFrameGenerator : public FrameGenerator {
 public:
  using SubGeneratorFactory =
      base::RepeatingCallback<std::unique_ptr<FrameGenerator>(
          std::string_view scenario,
          const webrtc::DesktopSize& size,
          int frame_count,
          double fps)>;

  // `total_frames` must be greater than 0.
  CompositeWorkflowFrameGenerator(int total_frames,
                                  double fps,
                                  const webrtc::DesktopSize& size,
                                  const base::FilePath& chrome_path);

  // Test constructor allowing injection of fake sub-generators without
  // spawning Headless Chrome. `total_frames` must be greater than 0 and
  // `sub_generator_factory` must be non-null.
  CompositeWorkflowFrameGenerator(int total_frames,
                                  double fps,
                                  const webrtc::DesktopSize& size,
                                  SubGeneratorFactory sub_generator_factory);

  CompositeWorkflowFrameGenerator(const CompositeWorkflowFrameGenerator&) =
      delete;
  CompositeWorkflowFrameGenerator& operator=(
      const CompositeWorkflowFrameGenerator&) = delete;
  ~CompositeWorkflowFrameGenerator() override;

  // Initializes the sub-generators for each workflow phase. Single-use; must
  // not be called more than once per instance.
  bool Initialize();

  // FrameGenerator implementation.
  std::unique_ptr<webrtc::DesktopFrame> GenerateFrame() override;

 private:
  // Returns the frame index for `percent` of `total_frames`, advancing at least
  // 1 frame past `prev_end` while never exceeding `total_frames`.
  static int PhaseEnd(int total_frames, int prev_end, int percent);

  webrtc::DesktopSize size_;
  double fps_ = 0.0;
  int total_frames_ = 0;
  int p1_end_ = 0;
  int p2_end_ = 0;
  int p3_end_ = 0;
  int p4_end_ = 0;
  int p5_end_ = 0;
  int frame_index_ = 0;
  bool initialize_attempted_ = false;
  bool initialized_ = false;
  SubGeneratorFactory sub_generator_factory_;
  std::unique_ptr<FrameGenerator> clock_gen_;
  std::unique_ptr<FrameGenerator> scroll_gen_;
  std::unique_ptr<FrameGenerator> window_gen_;
  std::unique_ptr<FrameGenerator> chaos_gen_;
  std::unique_ptr<webrtc::DesktopFrame> last_scroll_frame_;
};

}  // namespace remoting

#endif  // REMOTING_TEST_FRAME_GENERATOR_COMPOSITE_WORKFLOW_FRAME_GENERATOR_H_
