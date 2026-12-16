// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webaudio/audio_param_handler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>

#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/synchronization/lock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_automation_rate.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/modules/webaudio/audio_param.h"
#include "third_party/blink/renderer/modules/webaudio/offline_audio_context.h"
#include "third_party/blink/renderer/modules/webaudio/oscillator_node.h"
#include "third_party/blink/renderer/modules/webaudio/testing/fake_audio_thread.h"
#include "third_party/blink/renderer/platform/audio/denormal_disabler.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

TEST(AudioParamHandlerTest, UAFOnGCDerivedFromSummingBus) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 2, 1, 48000, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  OscillatorNode* osc1 = context->createOscillator(exception_state);
  ASSERT_FALSE(exception_state.HadException());
  OscillatorNode* osc2 = context->createOscillator(exception_state);
  ASSERT_FALSE(exception_state.HadException());

  // Connect osc1 to osc2's frequency AudioParam.
  osc1->connect(osc2->frequency(), 0, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  // Keep the AudioParam alive so it outlives the OscillatorNode during GC.
  Persistent<AudioParam> frequency_param = osc2->frequency();

  // Create a background thread to simulate the audio thread.
  FakeAudioThread audio_thread(ThreadType::kRealtimeAudioWorkletThread);

  audio_thread.RunOnAudioThreadWithContext(
      context,
      CrossThreadBindOnce(
          [](OfflineAudioContext* context, AudioParam* param) {
            {
              DeferredTaskHandler::GraphAutoLocker locker(
                  context->GetDeferredTaskHandler());
              context->GetDeferredTaskHandler().HandleDeferredTasks();
            }
            param->Handler().FinalValue();
          },
          WrapCrossThreadPersistent(context),
          WrapCrossThreadPersistent(frequency_param.Get())));

  // Drop references to nodes.
  osc1 = nullptr;
  osc2 = nullptr;

  // Force GC. Without the fix, frequency_param's summing_bus_ might hold a
  // dangling pointer.
  ThreadState::Current()->CollectAllGarbageForTesting();

  // Clear the AudioParam and GC again. This destroys the AudioParamHandler.
  frequency_param = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting();
}

TEST(AudioParamHandlerTest, TimelinePruningOnDisconnectedNode) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 128, 48000, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  OscillatorNode* osc = context->createOscillator(exception_state);
  ASSERT_FALSE(exception_state.HadException());

  AudioParamHandler& param_handler = osc->frequency()->Handler();

  // We need to acquire the lock to inspect and mutate the timeline events
  // directly.
  {
    base::AutoLock locker(param_handler.events_lock_);
    EXPECT_EQ(param_handler.events_.size(), 0u);
    EXPECT_EQ(param_handler.new_events_.size(), 0u);

    // Insert E0 (past)
    param_handler.InsertEvent(
        AudioParamHandler::ParamEvent::CreateSetValueEvent(1.0, -2.0),
        exception_state);
    ASSERT_FALSE(exception_state.HadException());
    EXPECT_EQ(param_handler.events_.size(), 1u);
    EXPECT_EQ(param_handler.new_events_.size(), 1u);

    // Insert E1 (past)
    param_handler.InsertEvent(
        AudioParamHandler::ParamEvent::CreateSetValueEvent(2.0, -1.0),
        exception_state);
    ASSERT_FALSE(exception_state.HadException());
    EXPECT_EQ(param_handler.events_.size(), 2u);
    EXPECT_EQ(param_handler.new_events_.size(), 2u);

    // Insert E2 (future) -> triggers pruning of E0, keeps E1 (preceding) and
    // E2.
    param_handler.InsertEvent(
        AudioParamHandler::ParamEvent::CreateSetValueEvent(3.0, 1.0),
        exception_state);
    ASSERT_FALSE(exception_state.HadException());

    // E0 should be pruned.
    EXPECT_EQ(param_handler.events_.size(), 2u);
    EXPECT_EQ(param_handler.new_events_.size(), 2u);
  }
}

TEST(AudioParamHandlerTest, SetValueCurveWithPastStartTime) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 1024, 48000, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  const Vector<float> curve = {1.0f, 2.0f, 3.0f};

  // Case 1: A curve starts in the past but is still active during the render
  // quantum. Verify its start time is not clamped to currentTime (which would
  // shift the curve past its end event and following events) and that rendering
  // correctly offsets into the curve.
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    // Curve from t = 0 to t = 0.001 (frames 0..48 at 48kHz), then SetValue(4.0)
    // at t = 0.001.
    handler.SetValueCurveAtTime(curve, 0.0, 0.001, exception_state);
    ASSERT_FALSE(exception_state.HadException());
    handler.SetValueAtTime(4.0f, 0.001, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    // Render from frame 24 (t = 0.0005).
    std::array<float, 128> values;
    handler.ValuesForFrameRange(24, 24 + 128, 1.0f, values, 48000, 48000,
                                -3.4e38f, 3.4e38f, 128);

    // Frames 24..47 are the second half of the curve (2.0 -> ~3.0).
    EXPECT_FLOAT_EQ(values[0], 2.0f);
    EXPECT_NEAR(values[23], 2.958333f, 1e-5f);
    // Frames 48..151 are from SetValueAtTime(4.0).
    EXPECT_FLOAT_EQ(values[24], 4.0f);
    EXPECT_FLOAT_EQ(values[127], 4.0f);
  }

  // Case 2: A curve has already ended entirely in the past before the render
  // quantum. Verify the curve is skipped without timeline corruption and
  // rendering cleanly picks up subsequent events.
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    handler.SetValueCurveAtTime(curve, 0.0, 0.001, exception_state);
    ASSERT_FALSE(exception_state.HadException());
    handler.SetValueAtTime(4.0f, 0.002, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    // Render from frame 96 (t = 0.002), after the entire curve.
    std::array<float, 128> values;
    handler.ValuesForFrameRange(96, 96 + 128, 1.0f, values, 48000, 48000,
                                -3.4e38f, 3.4e38f, 128);

    EXPECT_FLOAT_EQ(values[0], 4.0f);
    EXPECT_FLOAT_EQ(values[127], 4.0f);
  }
}

TEST(AudioParamHandlerTest, KRateAutomationClamping) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 128, 48000, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  OscillatorNode* osc = context->createOscillator(exception_state);
  ASSERT_FALSE(exception_state.HadException());

  AudioParamHandler& handler = osc->frequency()->Handler();
  handler.SetAutomationRate(V8AutomationRate::Enum::kKRate);

  const float max_value = handler.MaxValue();
  const float min_value = handler.MinValue();

  FakeAudioThread audio_thread(ThreadType::kRealtimeAudioWorkletThread);
  auto verify_clamped_value = [&](float expected_value) {
    audio_thread.RunOnAudioThreadWithContext(
        context,
        CrossThreadBindOnce(
            [](AudioParam* param, float expected) {
              AudioParamHandler& h = param->Handler();
              EXPECT_FLOAT_EQ(h.FinalValue(), expected);
              EXPECT_FLOAT_EQ(h.Value(), expected);

              std::array<float, 128> values{};
              h.CalculateSampleAccurateValues(values);
              for (float v : values) {
                EXPECT_FLOAT_EQ(v, expected);
              }
            },
            WrapCrossThreadPersistent(osc->frequency()), expected_value));
  };

  // Schedule an automation value above maxValue at t = 0.
  handler.SetValueAtTime(max_value * 2.0f, 0.0, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  verify_clamped_value(max_value);

  // Schedule an automation value below minValue at t = 0 on the main thread.
  handler.SetValueAtTime(min_value * 2.0f, 0.0, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  verify_clamped_value(min_value);
}

TEST(AudioParamHandlerTest, CancelAndHoldAtTimeWithOutOfOrderAdjacentCurves) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();
  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 128, 8000, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  OscillatorNode* osc = context->createOscillator(exception_state);
  ASSERT_FALSE(exception_state.HadException());

  // Out-of-order adjacent curves place the earlier curve's end marker after
  // the later curve's start; cancelling a follow-up ramp must not crash.
  const Vector<float> curve = {1.0f, 2.0f};
  osc->frequency()
      ->setValueCurveAtTime(curve, 0.006, 0.008, exception_state)
      ->setValueCurveAtTime(curve, 0.002, 0.004, exception_state)
      ->cancelAndHoldAtTime(0.010, exception_state)
      ->linearRampToValueAtTime(5.0f, 0.015, exception_state)
      ->cancelAndHoldAtTime(0.010, exception_state);
  EXPECT_FALSE(exception_state.HadException());
}

// When a SetTarget event is followed by a ramp, the SetTarget event is replaced
// by a SetValue event at the current frame.  The time of that frame can be one
// ULP before the SetTarget event, and so before an earlier event at the same
// time.  Verify that the replacement event keeps the timeline sorted, so that a
// second evaluation in the same render quantum doesn't fail
// CHECK_GE(time2, time1).  See crbug.com/579569387.
TEST(AudioParamHandlerTest, SetTargetFollowedByRampAfterEventAtSameTime) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  constexpr float kSampleRate = 48000;
  constexpr unsigned kRenderQuantumFrames = 128;
  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 1, kSampleRate, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  OscillatorNode* osc = context->createOscillator(exception_state);
  ASSERT_FALSE(exception_state.HadException());
  AudioParamHandler& handler = osc->frequency()->Handler();

  // `time` is one ULP after `kFrame` / `kSampleRate`, but `time` *
  // `kSampleRate` still rounds to `kFrame`, which starts a render quantum.
  constexpr size_t kFrame = 2944;
  const double frame_time = kFrame / double{kSampleRate};
  const double time =
      std::nextafter(frame_time, std::numeric_limits<double>::infinity());
  ASSERT_GT(time, frame_time);
  ASSERT_EQ(time * kSampleRate, static_cast<double>(kFrame));

  handler.SetValueAtTime(100, 0, exception_state);
  handler.SetValueAtTime(200, time, exception_state);
  handler.SetTargetAtTime(300, time, 0.1, exception_state);
  handler.LinearRampToValueAtTime(400, time + 1, 0, 0, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  // Compute the k-rate value twice in the render quantum that starts at
  // `kFrame`, as happens when a node reads the same AudioParam more than once
  // per render quantum (e.g. PannerHandler::Process() reads its k-rate position
  // params in UpdateDirtyState() and again in DistanceConeGain()).  The first
  // computation replaces the SetTarget event.
  std::array<float, 1> value;
  for (int i = 0; i < 2; ++i) {
    handler.ValuesForFrameRange(kFrame, kFrame + 1, 0, value, kSampleRate,
                                kSampleRate / kRenderQuantumFrames,
                                handler.MinValue(), handler.MaxValue(),
                                kRenderQuantumFrames);
  }

  base::AutoLock locker(handler.events_lock_);
  EXPECT_TRUE(std::ranges::is_sorted(handler.events_, {},
                                     [](const auto& e) { return e->Time(); }));
}

// Like SetTargetFollowedByRampAfterEventAtSameTime, but the time of the current
// frame is one ULP after the ramp that follows the SetTarget event.  This used
// to fail CHECK_GE(time2, time1) in the first evaluation.  See
// crbug.com/579569387.
TEST(AudioParamHandlerTest, SetTargetFollowedByRampAtSameTime) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  constexpr float kSampleRate = 48000;
  constexpr unsigned kRenderQuantumFrames = 128;
  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 1, kSampleRate, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  OscillatorNode* osc = context->createOscillator(exception_state);
  ASSERT_FALSE(exception_state.HadException());
  AudioParamHandler& handler = osc->frequency()->Handler();

  // `time` is one ULP before `kFrame` / `kSampleRate`, but `time` *
  // `kSampleRate` still rounds to `kFrame`.
  constexpr size_t kFrame = 5;
  const double frame_time = kFrame / double{kSampleRate};
  const double time = std::nextafter(frame_time, 0.0);
  ASSERT_LT(time, frame_time);
  ASSERT_EQ(time * kSampleRate, static_cast<double>(kFrame));

  handler.SetTargetAtTime(300, time, 0.1, exception_state);
  handler.LinearRampToValueAtTime(400, time, 0, 0, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  std::array<float, kRenderQuantumFrames> values;
  handler.ValuesForFrameRange(0, kRenderQuantumFrames, 0, values, kSampleRate,
                              kSampleRate, handler.MinValue(),
                              handler.MaxValue(), kRenderQuantumFrames);

  // The default value holds until the first event, and the ramp ends at
  // `kFrame`, so its value holds from there on.
  EXPECT_FLOAT_EQ(values[kFrame - 1], 0);
  EXPECT_FLOAT_EQ(values[kFrame], 400);
  EXPECT_FLOAT_EQ(values[kRenderQuantumFrames - 1], 400);

  base::AutoLock locker(handler.events_lock_);
  EXPECT_TRUE(std::ranges::is_sorted(handler.events_, {},
                                     [](const auto& e) { return e->Time(); }));
}

TEST(AudioParamHandlerTest, SetValueCurveWithTinyDuration) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 128, 48000, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  OscillatorNode* osc = context->createOscillator(exception_state);
  ASSERT_FALSE(exception_state.HadException());

  AudioParamHandler& handler = osc->frequency()->Handler();
  // Use 6 points and a normalized duration > DBL_MIN so that
  // (curve.size() - 1) / duration overflows double to +Infinity while
  // surviving DenormalDisabler (FTZ/DAZ) on the audio thread.
  const Vector<float> curve = {100.0f, 140.0f, 180.0f, 220.0f, 260.0f, 300.0f};
  constexpr double kTinyDuration = 2.3e-308;
  constexpr double kCancelTime = 2.25e-308;
  ASSERT_GT(kTinyDuration, std::numeric_limits<double>::min());
  ASSERT_GT(kCancelTime, std::numeric_limits<double>::min());
  ASSERT_LT(kCancelTime, kTinyDuration);
  ASSERT_TRUE(std::isinf((curve.size() - 1) / kTinyDuration));

  handler.SetValueCurveAtTime(curve, 0.0, kTinyDuration, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  // Verify CancelAndHoldAtTime within a tiny-duration curve does not produce
  // NaN or overflow when interpolating the hold value, and actually evaluates
  // to the expected interpolated value on the audio thread.
  handler.CancelAndHoldAtTime(kCancelTime, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  FakeAudioThread audio_thread(ThreadType::kRealtimeAudioWorkletThread);
  constexpr float kExpectedHoldValue =
      static_cast<float>(100.0 + 200.0 * (kCancelTime / kTinyDuration));
  audio_thread.RunOnAudioThreadWithContext(
      context,
      CrossThreadBindOnce(
          [](AudioParam* param, float expected_hold_value) {
            DenormalDisabler denormal_disabler;
            AudioParamHandler& h = param->Handler();
            h.SetAutomationRate(V8AutomationRate::Enum::kARate);
            std::array<float, 128> values{};
            h.CalculateSampleAccurateValues(values);
            EXPECT_FLOAT_EQ(values[0], 100.0f);
            EXPECT_NEAR(values[1], expected_hold_value, 1e-3f);
            EXPECT_NEAR(values[127], expected_hold_value, 1e-3f);
          },
          WrapCrossThreadPersistent(osc->frequency()), kExpectedHoldValue));

  // Re-schedule the tiny-duration curve and verify both k-rate and a-rate
  // evaluation produce finite curve values rather than NaN from 0 * inf.
  handler.CancelScheduledValues(0.0, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  handler.SetValueCurveAtTime(curve, 0.0, kTinyDuration, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  handler.SetAutomationRate(V8AutomationRate::Enum::kKRate);
  audio_thread.RunOnAudioThreadWithContext(
      context, CrossThreadBindOnce(
                   [](AudioParam* param) {
                     DenormalDisabler denormal_disabler;
                     AudioParamHandler& h = param->Handler();
                     EXPECT_FLOAT_EQ(h.FinalValue(), 100.0f);
                     EXPECT_FLOAT_EQ(h.Value(), 100.0f);

                     h.SetAutomationRate(V8AutomationRate::Enum::kARate);
                     std::array<float, 128> values{};
                     h.CalculateSampleAccurateValues(values);
                     EXPECT_FLOAT_EQ(values[0], 100.0f);
                     EXPECT_FLOAT_EQ(values[1], 300.0f);
                     EXPECT_FLOAT_EQ(values[127], 300.0f);
                   },
                   WrapCrossThreadPersistent(osc->frequency())));
}

TEST(AudioParamHandlerTest, CancelAndHoldBeforeExistingCancelAndHold) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  DummyExceptionStateForTesting exception_state;
  constexpr float kSampleRate = 8000.0f;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 128, kSampleRate, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  FakeAudioThread audio_thread(ThreadType::kRealtimeAudioWorkletThread);
  auto calculate_values = [&](AudioParam* param) {
    std::array<float, 128> values{};
    audio_thread.RunOnAudioThreadWithContext(
        context, CrossThreadBindOnce(
                     [](AudioParam* p, base::span<float> out) {
                       p->Handler().CalculateSampleAccurateValues(out);
                     },
                     WrapCrossThreadPersistent(param), base::span(values)));
    return values;
  };

  // Case 1: Linear ramp cancelled twice, followed by a new ramp starting from
  // the earlier held value.
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParam* param = osc->frequency();

    // Ramp from 0.0 at t = 0 to 100.0 at t = 0.01 (frame 80).
    param->setValueAtTime(0.0f, 0.0, exception_state);
    param->linearRampToValueAtTime(100.0f, 0.01, exception_state);
    // Cancel at t = 0.005 (frame 40, value 50), then cancel earlier at
    // t = 0.0025 (frame 20, value 25), followed by a new ramp starting after.
    param->cancelAndHoldAtTime(0.005, exception_state);
    param->cancelAndHoldAtTime(0.0025, exception_state);
    param->linearRampToValueAtTime(125.0f, 0.0075, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    const std::array<float, 128> values = calculate_values(param);

    // At frame 10 (t = 0.00125), the first ramp is halfway to the held value.
    EXPECT_NEAR(values[10], 12.5f, 1e-4f);
    // At frame 20 (t = 0.0025), the ramp is cancelled and held at 25.0, then
    // the subsequent ramp progresses from 25.0 (frame 20) to 125.0 (frame 60).
    EXPECT_NEAR(values[20], 25.0f, 1e-4f);
    EXPECT_NEAR(values[40], 75.0f, 1e-4f);
    EXPECT_NEAR(values[60], 125.0f, 1e-4f);
    EXPECT_NEAR(values[100], 125.0f, 1e-4f);
  }

  // Case 2: Exponential ramp cancelled twice with no following event, covering
  // exponential ramp preservation and constant-value holding in
  // ProcessCancelValues().
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParam* param = osc->frequency();

    // Exponential ramp from 10.0 at t = 0 to 160.0 at t = 0.01 (frame 80):
    // v(t) = 10 * 16^(t / 0.01) = 10 * 2^(4 * t / 0.01).
    param->setValueAtTime(10.0f, 0.0, exception_state);
    param->exponentialRampToValueAtTime(160.0f, 0.01, exception_state);
    // Cancel at t = 0.005 (frame 40, value 40), then cancel earlier at
    // t = 0.0025 (frame 20, value 20) with no subsequent event.
    param->cancelAndHoldAtTime(0.005, exception_state);
    param->cancelAndHoldAtTime(0.0025, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    const std::array<float, 128> values = calculate_values(param);

    // At frame 10 (t = 0.00125), v = 10 * 2^0.5.
    EXPECT_NEAR(values[0], 10.0f, 1e-4f);
    EXPECT_NEAR(values[10], 10.0f * std::sqrt(2.0f), 1e-4f);
    // From frame 20 (t = 0.0025) onward, the cancelled ramp value 20.0 holds.
    EXPECT_NEAR(values[20], 20.0f, 1e-4f);
    EXPECT_NEAR(values[40], 20.0f, 1e-4f);
    EXPECT_NEAR(values[100], 20.0f, 1e-4f);
    EXPECT_NEAR(values[127], 20.0f, 1e-4f);
  }

  // Case 3: Cancelling before a kCancelValues event whose saved_event_ is null
  // (created by cancelling a setTargetAtTime and inserting an earlier
  // setValueAtTime before it).
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParam* param = osc->frequency();

    param->setTargetAtTime(100.0f, 0.0, 0.01, exception_state);
    param->cancelAndHoldAtTime(0.005, exception_state);
    param->setValueAtTime(50.0f, 0.0025, exception_state);
    param->cancelAndHoldAtTime(0.00375, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    const std::array<float, 128> values = calculate_values(param);

    // From frame 20 (t = 0.0025) onward, the setValueAtTime value holds.
    EXPECT_FLOAT_EQ(values[20], 50.0f);
    EXPECT_FLOAT_EQ(values[30], 50.0f);
    EXPECT_FLOAT_EQ(values[40], 50.0f);
    EXPECT_FLOAT_EQ(values[127], 50.0f);
  }
}

TEST(AudioParamHandlerTest, CancelAndHoldAfterRenderPreservesResolvedEndpoint) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  constexpr float kSampleRate = 8000.0f;
  constexpr unsigned kRenderQuantumFrames = 128;
  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, kRenderQuantumFrames, kSampleRate,
      exception_state);
  ASSERT_FALSE(exception_state.HadException());

  // Case 1: Linear ramp cancelled at t = 0.005, rendered (resolving the
  // kCancelValues endpoint to (50, 0.005)), followed by an earlier
  // setValueAtTime(40, 0.0025) and a second cancelAndHoldAtTime(0.00375).
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    handler.SetValueAtTime(0.0f, 0.0, exception_state);
    handler.LinearRampToValueAtTime(100.0f, 0.01, 0.0f, 0.0, exception_state);
    handler.CancelAndHoldAtTime(0.005, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    // Render frames [0, 16) (t = 0..0.002s), resolving the cancelled value
    // (50.0 at t = 0.005).
    std::array<float, 16> prefix{};
    float last_value = handler.ValuesForFrameRange(
        0, 16, 0.0f, prefix, kSampleRate, kSampleRate, handler.MinValue(),
        handler.MaxValue(), kRenderQuantumFrames);

    // Insert an event before the resolved cancel, then cancel earlier at
    // t = 0.00375 (frame 30). The ramp from (40, 0.0025) to (50, 0.005)
    // reaches 42.5 at frame 25 (t = 0.003125) and holds 45.0 from frame 30.
    handler.SetValueAtTime(40.0f, 0.0025, exception_state);
    handler.CancelAndHoldAtTime(0.00375, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    std::array<float, 112> suffix{};
    handler.ValuesForFrameRange(16, 128, last_value, suffix, kSampleRate,
                                kSampleRate, handler.MinValue(),
                                handler.MaxValue(), kRenderQuantumFrames);

    EXPECT_NEAR(suffix[20 - 16], 40.0f, 1e-4f);
    EXPECT_NEAR(suffix[25 - 16], 42.5f, 1e-4f);
    EXPECT_NEAR(suffix[30 - 16], 45.0f, 1e-4f);
    EXPECT_NEAR(suffix[40 - 16], 45.0f, 1e-4f);
    EXPECT_NEAR(suffix[127 - 16], 45.0f, 1e-4f);
  }

  // Case 2: Exponential ramp rendered between two cancels with no inserted
  // event.
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    handler.SetValueAtTime(10.0f, 0.0, exception_state);
    handler.ExponentialRampToValueAtTime(160.0f, 0.01, 10.0f, 0.0,
                                         exception_state);
    handler.CancelAndHoldAtTime(0.005, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    // Render frames [0, 16) (resolving the endpoint to (40.0, 0.005)), then
    // cancel earlier at t = 0.0025 (frame 20, value 20.0).
    std::array<float, 16> prefix{};
    float last_value = handler.ValuesForFrameRange(
        0, 16, 10.0f, prefix, kSampleRate, kSampleRate, handler.MinValue(),
        handler.MaxValue(), kRenderQuantumFrames);

    handler.CancelAndHoldAtTime(0.0025, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    std::array<float, 112> suffix{};
    handler.ValuesForFrameRange(16, 128, last_value, suffix, kSampleRate,
                                kSampleRate, handler.MinValue(),
                                handler.MaxValue(), kRenderQuantumFrames);

    EXPECT_NEAR(suffix[20 - 16], 20.0f, 1e-4f);
    EXPECT_NEAR(suffix[40 - 16], 20.0f, 1e-4f);
    EXPECT_NEAR(suffix[127 - 16], 20.0f, 1e-4f);
  }

  // Case 3: Exponential ramp cancelled, rendered (resolving to (40, 0.005)),
  // followed by setValueAtTime(10, 0.0025) and cancelAndHoldAtTime(0.00375).
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    handler.SetValueAtTime(10.0f, 0.0, exception_state);
    handler.ExponentialRampToValueAtTime(160.0f, 0.01, 10.0f, 0.0,
                                         exception_state);
    handler.CancelAndHoldAtTime(0.005, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    std::array<float, 16> prefix{};
    float last_value = handler.ValuesForFrameRange(
        0, 16, 10.0f, prefix, kSampleRate, kSampleRate, handler.MinValue(),
        handler.MaxValue(), kRenderQuantumFrames);

    // Ramp from (10, 0.0025) to resolved (40, 0.005):
    // v(0.003125) = 10 * 4^(1/4) = 10 * sqrt(2), v(0.00375) = 10 * 4^(1/2) =
    // 20.
    handler.SetValueAtTime(10.0f, 0.0025, exception_state);
    handler.CancelAndHoldAtTime(0.00375, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    std::array<float, 112> suffix{};
    handler.ValuesForFrameRange(16, 128, last_value, suffix, kSampleRate,
                                kSampleRate, handler.MinValue(),
                                handler.MaxValue(), kRenderQuantumFrames);

    EXPECT_NEAR(suffix[20 - 16], 10.0f, 1e-4f);
    EXPECT_NEAR(suffix[25 - 16], 10.0f * std::sqrt(2.0f), 1e-4f);
    EXPECT_NEAR(suffix[30 - 16], 20.0f, 1e-4f);
    EXPECT_NEAR(suffix[40 - 16], 20.0f, 1e-4f);
    EXPECT_NEAR(suffix[127 - 16], 20.0f, 1e-4f);
  }

  // Case 4: Exponential ramp starting from 0 resolves to 0 on the first
  // cancel; inserting a positive setValueAtTime before an earlier second
  // cancel produces an exponential ramp to 0 (`v0 * 0^p`), which is `v0` at
  // the start frame and `0` for all subsequent frames.
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    handler.SetValueAtTime(0.0f, 0.0, exception_state);
    handler.ExponentialRampToValueAtTime(160.0f, 0.01, 0.0f, 0.0,
                                         exception_state);
    handler.CancelAndHoldAtTime(0.005, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    std::array<float, 16> prefix{};
    float last_value = handler.ValuesForFrameRange(
        0, 16, 0.0f, prefix, kSampleRate, kSampleRate, handler.MinValue(),
        handler.MaxValue(), kRenderQuantumFrames);

    handler.SetValueAtTime(40.0f, 0.0025, exception_state);
    handler.CancelAndHoldAtTime(0.00375, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    std::array<float, 112> suffix{};
    handler.ValuesForFrameRange(16, 128, last_value, suffix, kSampleRate,
                                kSampleRate, handler.MinValue(),
                                handler.MaxValue(), kRenderQuantumFrames);

    EXPECT_FLOAT_EQ(suffix[20 - 16], 40.0f);
    EXPECT_FLOAT_EQ(suffix[25 - 16], 0.0f);
    EXPECT_FLOAT_EQ(suffix[30 - 16], 0.0f);
    EXPECT_FLOAT_EQ(suffix[127 - 16], 0.0f);
  }
}

TEST(AudioParamHandlerTest,
     CancelAndHoldRealtimeRaceDoesNotExtrapolatePastAppliedCancel) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  constexpr float kSampleRate = 48000.0f;
  constexpr unsigned kRenderQuantumFrames = 128;
  DummyExceptionStateForTesting exception_state;
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, kRenderQuantumFrames * 2, kSampleRate,
      exception_state);
  ASSERT_FALSE(exception_state.HadException());

  // First cancel occurs midway through quantum 0 (frame 64).
  constexpr double kFirstCancelTime = 64.0 / kSampleRate;

  // Case 1: Linear ramp. Quantum 0 applies the cancel at frame 64, holding
  // `expected_held_value` through the end of quantum 0. Before
  // CurrentSampleFrame advances, the main thread calls cancelAndHoldAtTime(0).
  // In quantum 1, the new cancel is clamped past kFirstCancelTime and must
  // keep holding `expected_held_value` instead of stepping up along the ramp.
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    handler.SetValueAtTime(0.0f, 0.0, exception_state);
    handler.LinearRampToValueAtTime(100.0f, 0.1, 0.0f, 0.0, exception_state);
    handler.CancelAndHoldAtTime(kFirstCancelTime, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    const float expected_held_value =
        static_cast<float>(100.0 * (kFirstCancelTime / 0.1));

    // Audio thread renders quantum 0 ([0, 128)), applying kFirstCancelTime.
    std::array<float, kRenderQuantumFrames> q0{};
    const float q0_last = handler.ValuesForFrameRange(
        0, kRenderQuantumFrames, 0.0f, q0, kSampleRate, kSampleRate,
        handler.MinValue(), handler.MaxValue(), kRenderQuantumFrames);
    EXPECT_NEAR(q0[64], expected_held_value, 1e-4f);
    EXPECT_NEAR(q0[127], expected_held_value, 1e-4f);

    // Main thread calls cancelAndHoldAtTime(currentTime) while CurrentTime is
    // still 0 (before AdvanceCurrentSampleFrame runs at the end of quantum 0).
    handler.CancelAndHoldAtTime(0.0, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    // Audio thread renders quantum 1 ([128, 256)). ClampNewEventsToCurrentTime
    // clamps the new cancel to 128 / 48000 (> kFirstCancelTime).
    std::array<float, kRenderQuantumFrames> q1{};
    handler.ValuesForFrameRange(kRenderQuantumFrames, kRenderQuantumFrames * 2,
                                q0_last, q1, kSampleRate, kSampleRate,
                                handler.MinValue(), handler.MaxValue(),
                                kRenderQuantumFrames);
    EXPECT_NEAR(q1[0], expected_held_value, 1e-4f);
    EXPECT_NEAR(q1[64], expected_held_value, 1e-4f);
    EXPECT_NEAR(q1[127], expected_held_value, 1e-4f);
  }

  // Case 2: Exponential ramp under the same realtime race.
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    handler.SetValueAtTime(10.0f, 0.0, exception_state);
    handler.ExponentialRampToValueAtTime(160.0f, 0.1, 10.0f, 0.0,
                                         exception_state);
    handler.CancelAndHoldAtTime(kFirstCancelTime, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    const float expected_held_value =
        static_cast<float>(10.0 * std::pow(16.0, kFirstCancelTime / 0.1));

    std::array<float, kRenderQuantumFrames> q0{};
    const float q0_last = handler.ValuesForFrameRange(
        0, kRenderQuantumFrames, 10.0f, q0, kSampleRate, kSampleRate,
        handler.MinValue(), handler.MaxValue(), kRenderQuantumFrames);
    EXPECT_NEAR(q0[64], expected_held_value, 1e-4f);
    EXPECT_NEAR(q0[127], expected_held_value, 1e-4f);

    handler.CancelAndHoldAtTime(0.0, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    std::array<float, kRenderQuantumFrames> q1{};
    handler.ValuesForFrameRange(kRenderQuantumFrames, kRenderQuantumFrames * 2,
                                q0_last, q1, kSampleRate, kSampleRate,
                                handler.MinValue(), handler.MaxValue(),
                                kRenderQuantumFrames);
    EXPECT_NEAR(q1[0], expected_held_value, 1e-4f);
    EXPECT_NEAR(q1[64], expected_held_value, 1e-4f);
    EXPECT_NEAR(q1[127], expected_held_value, 1e-4f);
  }

  // Case 3: Linear ramp under the same realtime race, followed by a new ramp
  // scheduled after the second cancel. Quantum 1 should start smoothly from
  // `expected_held_value` at the start of quantum 1.
  {
    OscillatorNode* osc = context->createOscillator(exception_state);
    ASSERT_FALSE(exception_state.HadException());
    AudioParamHandler& handler = osc->frequency()->Handler();

    handler.SetValueAtTime(0.0f, 0.0, exception_state);
    handler.LinearRampToValueAtTime(100.0f, 0.1, 0.0f, 0.0, exception_state);
    handler.CancelAndHoldAtTime(kFirstCancelTime, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    const float expected_held_value =
        static_cast<float>(100.0 * (kFirstCancelTime / 0.1));

    std::array<float, kRenderQuantumFrames> q0{};
    const float q0_last = handler.ValuesForFrameRange(
        0, kRenderQuantumFrames, 0.0f, q0, kSampleRate, kSampleRate,
        handler.MinValue(), handler.MaxValue(), kRenderQuantumFrames);
    EXPECT_NEAR(q0[127], expected_held_value, 1e-4f);

    const double q2_start_time =
        (kRenderQuantumFrames * 2) / double{kSampleRate};
    handler.CancelAndHoldAtTime(0.0, exception_state);
    handler.LinearRampToValueAtTime(expected_held_value + 10.0f, q2_start_time,
                                    0.0f, 0.0, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    std::array<float, kRenderQuantumFrames> q1{};
    handler.ValuesForFrameRange(kRenderQuantumFrames, kRenderQuantumFrames * 2,
                                q0_last, q1, kSampleRate, kSampleRate,
                                handler.MinValue(), handler.MaxValue(),
                                kRenderQuantumFrames);
    EXPECT_NEAR(q1[0], expected_held_value, 1e-4f);
    EXPECT_NEAR(q1[64], expected_held_value + 5.0f, 1e-3f);
    EXPECT_NEAR(q1[127], expected_held_value + 10.0f * (127.0f / 128.0f),
                1e-3f);
  }
}

// Verify that SetTarget, LinearRamp, and ExponentialRamp clamp the sample
// evaluation time when `current_frame / sample_rate` is slightly before `time1`
// while `time1 * sample_rate` still rounds to `current_frame`.
TEST(AudioParamHandlerTest, EvaluationTimeClampingOnSubFrameEvents) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  constexpr float kSampleRate = 48000;
  constexpr unsigned kRenderQuantumFrames = 128;
  DummyExceptionStateForTesting exception_state;
  auto* context = OfflineAudioContext::Create(page->GetFrame().DomWindow(), 1,
                                              1, kSampleRate, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  constexpr size_t kFrame = 2944;
  constexpr auto kFrameAsDouble = static_cast<double>(kFrame);
  constexpr double kSubnormalTimeConstant = 1.0e-320;
  constexpr double kFrameTime = kFrameAsDouble / kSampleRate;
  const double time1 =
      std::nextafter(kFrameTime, std::numeric_limits<double>::infinity());
  const double time2 =
      std::nextafter(time1, std::numeric_limits<double>::infinity());
  constexpr double kRampEndTime = (kFrameAsDouble + 4) / kSampleRate;
  ASSERT_GT(time1, kFrameTime);
  ASSERT_EQ(time1 * kSampleRate, kFrameAsDouble);
  ASSERT_GT(time2 * kSampleRate, kFrameAsDouble);
  ASSERT_EQ(kRampEndTime * kSampleRate, kFrameAsDouble + 4);
  static_assert(kSubnormalTimeConstant > 0.0);
  static_assert(kSubnormalTimeConstant < std::numeric_limits<double>::min());

  auto Render = [&](auto schedule) {
    std::array<float, kRenderQuantumFrames> values{};
    OscillatorNode* osc = context->createOscillator(exception_state);
    if (exception_state.HadException() || !osc) {
      ADD_FAILURE() << "Failed to create OscillatorNode";
      return values;
    }
    AudioParamHandler& handler = osc->frequency()->Handler();
    schedule(handler);
    if (exception_state.HadException()) {
      ADD_FAILURE() << "Unexpected exception while scheduling events";
      return values;
    }

    DenormalDisabler denormal_disabler;
    handler.ValuesForFrameRange(kFrame, kFrame + kRenderQuantumFrames, 0,
                                values, kSampleRate, kSampleRate,
                                handler.MinValue(), handler.MaxValue(),
                                kRenderQuantumFrames);
    return values;
  };

  // Case 1: SetTarget with a subnormal time constant must not evaluate a
  // negative elapsed time or divide 0.0 / 0.0 under `DenormalDisabler`.
  {
    const std::array<float, kRenderQuantumFrames> values =
        Render([&](AudioParamHandler& handler) {
          handler.SetValueAtTime(200, time1, exception_state);
          handler.SetTargetAtTime(300, time1, kSubnormalTimeConstant,
                                  exception_state);
        });
    EXPECT_FLOAT_EQ(values[0], 200.0f);
    EXPECT_FLOAT_EQ(values[1], 300.0f);
  }

  // Case 2: SetTarget followed by a 4-frame LinearRamp covers both
  // `ProcessSetTargetFollowedByRamp()` under `DenormalDisabler` and the x86
  // SIMD path of `ProcessLinearRamp()`.
  {
    const std::array<float, kRenderQuantumFrames> values =
        Render([&](AudioParamHandler& handler) {
          handler.SetValueAtTime(0.0f, time1, exception_state);
          handler.SetTargetAtTime(300, time1, kSubnormalTimeConstant,
                                  exception_state);
          handler.LinearRampToValueAtTime(1.0f, kRampEndTime, 0, 0,
                                          exception_state);
        });
    EXPECT_FLOAT_EQ(values[0], 0.0f);
    EXPECT_NEAR(values[1], 0.25f, 1e-6f);
    EXPECT_NEAR(values[2], 0.5f, 1e-6f);
    EXPECT_NEAR(values[3], 0.75f, 1e-6f);
    EXPECT_FLOAT_EQ(values[4], 1.0f);
  }

  // Case 3: LinearRamp across [`time1`, `time2`] (serial path) must not
  // extrapolate backwards at `kFrame`.
  {
    const std::array<float, kRenderQuantumFrames> values =
        Render([&](AudioParamHandler& handler) {
          handler.SetValueAtTime(100, time1, exception_state);
          handler.LinearRampToValueAtTime(400, time2, 0, 0, exception_state);
        });
    EXPECT_FLOAT_EQ(values[0], 100.0f);
    EXPECT_FLOAT_EQ(values[1], 400.0f);
  }

  // Case 4: ExponentialRamp across [`time1`, `time2`] must not extrapolate
  // backwards at `kFrame`.
  {
    const std::array<float, kRenderQuantumFrames> values =
        Render([&](AudioParamHandler& handler) {
          handler.SetValueAtTime(100, time1, exception_state);
          handler.ExponentialRampToValueAtTime(400, time2, 0, 0,
                                               exception_state);
        });
    EXPECT_FLOAT_EQ(values[0], 100.0f);
    EXPECT_FLOAT_EQ(values[1], 400.0f);
  }

  // Case 5: A degenerate ExponentialRamp (`value1 * value2 <= 0`) must advance
  // `current_frame` so a following LinearRamp in the same quantum does not
  // enter with a stale `current_frame` and jump backwards at the SIMD-to-tail
  // boundary.
  {
    constexpr double kExpEndOffset = 20.5;
    constexpr double kLinearEndOffset = 56.0;
    constexpr double kExpEndTime =
        (kFrameAsDouble + kExpEndOffset) / kSampleRate;
    constexpr double kLinearEndTime =
        (kFrameAsDouble + kLinearEndOffset) / kSampleRate;
    // 35 linear-ramp frames (frames 21..55): 32 x86 SIMD + 3 scalar tail.
    ASSERT_EQ(std::ceil(kExpEndTime * kSampleRate), kFrameAsDouble + 21.0);
    ASSERT_EQ(kLinearEndTime * kSampleRate, kFrameAsDouble + kLinearEndOffset);

    const std::array<float, kRenderQuantumFrames> values =
        Render([&](AudioParamHandler& handler) {
          handler.SetValueAtTime(0.0f, kFrameTime, exception_state);
          handler.ExponentialRampToValueAtTime(0.001f, kExpEndTime, 0, 0,
                                               exception_state);
          handler.LinearRampToValueAtTime(1.0f, kLinearEndTime, 0, 0,
                                          exception_state);
        });
    auto ExpectedLinearValue = [](double frame_offset) {
      return static_cast<float>(
          0.001 + (1.0 - 0.001) * ((frame_offset - kExpEndOffset) /
                                   (kLinearEndOffset - kExpEndOffset)));
    };
    EXPECT_FLOAT_EQ(values[20], 0.0f);
    EXPECT_NEAR(values[21], ExpectedLinearValue(21.0), 1e-5f);
    EXPECT_NEAR(values[52], ExpectedLinearValue(52.0), 1e-5f);
    EXPECT_NEAR(values[53], ExpectedLinearValue(53.0), 1e-5f);
    EXPECT_FLOAT_EQ(values[56], 1.0f);
  }
}

TEST(AudioParamHandlerTest, ExtremeValuesNoOverflow) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  static constexpr double kSampleRate = 48000.0;
  static constexpr unsigned kRenderQuantumFrames = 128;
  static constexpr size_t kNumFrames = 10;
  static constexpr size_t kRampFrames = 4;
  static constexpr float kLarge = std::numeric_limits<float>::max();
  static constexpr float kRelativeTolerance = 1.0e-4f;

  DummyExceptionStateForTesting context_exception_state;
  auto* context = OfflineAudioContext::Create(page->GetFrame().DomWindow(), 1,
                                              kRenderQuantumFrames, kSampleRate,
                                              context_exception_state);
  ASSERT_FALSE(context_exception_state.HadException());

  auto Render =
      [&](base::FunctionRef<void(AudioParamHandler&, ExceptionState&)> schedule,
          size_t start_frame) {
        DummyExceptionStateForTesting exception_state;
        AudioParam* param = AudioParam::Create(
            *context, String(),
            AudioParamHandler::AudioParamType::kParamTypeGainGain, 0.0,
            V8AutomationRate::Enum::kARate,
            AudioParamHandler::AutomationRateMode::kVariable);
        AudioParamHandler& handler = param->Handler();
        schedule(handler, exception_state);
        if (exception_state.HadException()) {
          ADD_FAILURE() << "Unexpected exception while scheduling events";
          return std::array<float, kNumFrames>{};
        }
        std::array<float, kNumFrames> values{};
        DenormalDisabler denormal_disabler;
        handler.ValuesForFrameRange(start_frame, start_frame + kNumFrames, 0.0f,
                                    values, kSampleRate, kSampleRate,
                                    handler.MinValue(), handler.MaxValue(),
                                    kRenderQuantumFrames);
        for (float value : values) {
          EXPECT_TRUE(std::isfinite(value));
        }
        return values;
      };

  // `ExponentialRamp` with `kEnd / kStart = 1.0e60 > FLT_MAX` overflows `float`
  // in `ProcessExponentialRamp()`.  Over 4 frames, the geometric step is 1e15
  // per frame (`1e-30`, `1e-15`, `1`, `1e15`, `1e30`).
  {
    static constexpr float kStart = 1.0e-30f;
    static constexpr float kEnd = 1.0e30f;
    const std::array<float, kNumFrames> values = Render(
        [&](AudioParamHandler& handler, ExceptionState& exception_state) {
          handler.SetValueAtTime(kStart, 0.0, exception_state);
          handler.ExponentialRampToValueAtTime(kEnd, kRampFrames / kSampleRate,
                                               0.0f, 0.0, exception_state);
        },
        0);
    EXPECT_NEAR(values[0], kStart, kStart * kRelativeTolerance);
    EXPECT_NEAR(values[1], 1.0e-15f, 1.0e-15f * kRelativeTolerance);
    EXPECT_NEAR(values[2], 1.0f, 1.0f * kRelativeTolerance);
    EXPECT_NEAR(values[3], 1.0e15f, 1.0e15f * kRelativeTolerance);
    EXPECT_FLOAT_EQ(values[4], kEnd);

    // Ramping to `kLarge` across a render quantum boundary must clamp
    // `accumulator` to `float` range rather than overflowing to `+Inf`.
    const std::array<float, kNumFrames> second_quantum = Render(
        [&](AudioParamHandler& handler, ExceptionState& exception_state) {
          handler.SetValueAtTime(std::nextafter(kLarge, 0.0f), 0.0,
                                 exception_state);
          handler.ExponentialRampToValueAtTime(
              kLarge, (2 * kRenderQuantumFrames - 1) / kSampleRate, 0.0f, 0.0,
              exception_state);
        },
        kRenderQuantumFrames);
    for (float sample : second_quantum) {
      EXPECT_FLOAT_EQ(sample, kLarge);
    }
  }

  // `ExponentialRamp` with `kStart * kEnd = 1.0e-46 < FLT_TRUE_MIN` underflows
  // `float` to `0.0f` in `ProcessExponentialRamp()`.  Over 4 frames, the
  // geometric step is 10 per frame (`1e-25`, `1e-24`, `1e-23`, `1e-22`,
  // `1e-21`).
  {
    static constexpr float kStart = 1.0e-25f;
    static constexpr float kEnd = 1.0e-21f;
    const std::array<float, kNumFrames> values = Render(
        [&](AudioParamHandler& handler, ExceptionState& exception_state) {
          handler.SetValueAtTime(kStart, 0.0, exception_state);
          handler.ExponentialRampToValueAtTime(kEnd, kRampFrames / kSampleRate,
                                               0.0f, 0.0, exception_state);
        },
        0);
    EXPECT_NEAR(values[0], kStart, kStart * kRelativeTolerance);
    EXPECT_NEAR(values[2], 1.0e-23f, 1.0e-23f * kRelativeTolerance);
    EXPECT_FLOAT_EQ(values[4], kEnd);
  }

  // `CancelAndHoldAtTime()` at the midpoint of an extreme `ExponentialRamp`
  // exercises `ExponentialRampAtTime()`.
  {
    static constexpr float kStart = 1.0e-30f;
    static constexpr float kEnd = 1.0e30f;
    const std::array<float, kNumFrames> values = Render(
        [&](AudioParamHandler& handler, ExceptionState& exception_state) {
          handler.SetValueAtTime(kStart, 0.0, exception_state);
          handler.ExponentialRampToValueAtTime(kEnd, kRampFrames / kSampleRate,
                                               0.0f, 0.0, exception_state);
          handler.CancelAndHoldAtTime((kRampFrames / 2) / kSampleRate,
                                      exception_state);
        },
        0);
    EXPECT_NEAR(values[2], 1.0f, 1.0f * kRelativeTolerance);
    EXPECT_NEAR(values[6], 1.0f, 1.0f * kRelativeTolerance);
  }
}

}  // namespace blink
