// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"

#import <optional>
#import <vector>

#import "base/scoped_observation.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_constants.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/material_timing.h"
#import "testing/platform_test.h"

namespace {

// Bottom toolbar inset range used by keyboard forced-fullscreen tests.
constexpr CGFloat kMinBottomInset = 20.0;
constexpr CGFloat kMaxBottomInset = 96.0;

}  // namespace

// A test FullscreenBrowserAgentObserver.
class TestFullscreenBrowserAgentObserver
    : public FullscreenBrowserAgentObserver {
 public:
  void WillUpdateState(FullscreenBrowserAgent* agent) override {
    will_update_called_ = true;
    animation_duration_ = agent->animation_duration();
  }
  void DidUpdateState(FullscreenBrowserAgent* agent) override {
    did_update_called_ = true;
  }
  void DidUpdateInterpolatedProgress(FullscreenBrowserAgent* agent) override {
    interpolated_insets_updates_.push_back(agent->interpolated_insets());
  }
  void WillUpdateObscuredInsetRange(FullscreenBrowserAgent* agent) override {
    will_update_obscured_inset_range_called_ = true;
  }
  void DidUpdateObscuredInsetRange(FullscreenBrowserAgent* agent) override {
    did_update_obscured_inset_range_called_ = true;
  }
  void FullscreenDidTransition(FullscreenBrowserAgent* agent,
                               FullscreenTransition transition) override {
    did_transition_called_ = true;
    transition_ = transition;
  }
  void WillShutDown(FullscreenBrowserAgent* agent) override {
    will_shut_down_called_ = true;
    agent->RemoveObserver(this);
  }

  bool will_update_called_ = false;
  bool did_update_called_ = false;
  bool will_update_obscured_inset_range_called_ = false;
  bool did_update_obscured_inset_range_called_ = false;
  bool did_transition_called_ = false;
  bool will_shut_down_called_ = false;
  FullscreenTransition transition_ = FullscreenTransition::kEnterFullscreen;
  base::TimeDelta animation_duration_ = base::TimeDelta();
  std::vector<UIEdgeInsets> interpolated_insets_updates_;
};

// An observer that adds a specific obscured inset range when requested.
class RangeTestFullscreenBrowserAgentObserver
    : public FullscreenBrowserAgentObserver {
 public:
  RangeTestFullscreenBrowserAgentObserver(UIRectEdge edge,
                                          CGFloat min,
                                          CGFloat max)
      : edge_(edge), min_(min), max_(max) {}

  void SetRange(CGFloat min, CGFloat max) {
    min_ = min;
    max_ = max;
  }

  void WillUpdateObscuredInsetRange(FullscreenBrowserAgent* agent) override {
    agent->AddObscuredInsetRange(edge_, min_, max_);
  }

  void WillUpdateState(FullscreenBrowserAgent* agent) override {
    CGFloat progress = edge_ == UIRectEdgeBottom ? agent->bottom_progress()
                                                 : agent->top_progress();
    CGFloat current = min_ + (max_ - min_) * progress;
    agent->AddObscuredInset(edge_, current);
  }

  void DidUpdateState(FullscreenBrowserAgent* agent) override {
    did_update_called_ = true;
  }

  bool did_update_called_ = false;

 private:
  UIRectEdge edge_;
  CGFloat min_;
  CGFloat max_;
};

// An observer that re-enters the agent from DidUpdateState(), mimicking the
// overscroll actions fullscreen disabler that synchronously reacts to a
// viewport inset change.
class ReentrantFullscreenBrowserAgentObserver
    : public FullscreenBrowserAgentObserver {
 public:
  explicit ReentrantFullscreenBrowserAgentObserver(
      base::PassKey<FullscreenBrowserAgentTest> pass_key)
      : pass_key_(pass_key) {}

  void WillUpdateState(FullscreenBrowserAgent* agent) override {
    will_update_count_++;
  }

  void DidUpdateState(FullscreenBrowserAgent* agent) override {
    did_update_count_++;
    if (!reenter_on_did_update_) {
      return;
    }
    // Only re-enter once, so the nested update cannot recurse indefinitely if
    // the guard regresses.
    reenter_on_did_update_ = false;
    agent->ExitFullscreen(pass_key_,
                          FullscreenModeTransitionTrigger::kForcedByCode,
                          /*animated=*/false);
  }

  void DidUpdateInterpolatedProgress(FullscreenBrowserAgent* agent) override {
    if (!reenter_on_interpolated_progress_) {
      return;
    }
    reenter_on_interpolated_progress_ = false;
    agent->ExitFullscreen(pass_key_,
                          FullscreenModeTransitionTrigger::kForcedByCode,
                          /*animated=*/false);
  }

  bool reenter_on_did_update_ = false;
  bool reenter_on_interpolated_progress_ = false;
  int will_update_count_ = 0;
  int did_update_count_ = 0;

 private:
  base::PassKey<FullscreenBrowserAgentTest> pass_key_;
};

// Test fixture for testing FullscreenBrowserAgent class.
class FullscreenBrowserAgentTest : public PlatformTest {
 protected:
  FullscreenBrowserAgentTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
  }

  base::PassKey<FullscreenBrowserAgentTest> PassKey() {
    return base::PassKey<FullscreenBrowserAgentTest>();
  }

  void NotifyInterpolatedProgress(FullscreenBrowserAgent* agent,
                                  double eased_progress) {
    agent->NotifyObserversOfInterpolatedProgress(eased_progress);
  }

  // Creates `FullscreenBrowserAgent` on `browser_`, attaches a
  // `RangeTestFullscreenBrowserAgentObserver` for `edge` with [`min`, `max`],
  // and initializes its inset range.
  FullscreenBrowserAgent* SetUpAgentWithInsetRange(UIRectEdge edge,
                                                   CGFloat min,
                                                   CGFloat max) {
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    FullscreenBrowserAgent* agent =
        FullscreenBrowserAgent::FromBrowser(browser_.get());
    range_observation_.reset();
    range_observer_.emplace(edge, min, max);
    range_observation_.emplace(&*range_observer_);
    range_observation_->Observe(agent);
    agent->InvalidateInsetRange();
    return agent;
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  std::optional<RangeTestFullscreenBrowserAgentObserver> range_observer_;
  std::optional<base::ScopedObservation<FullscreenBrowserAgent,
                                        FullscreenBrowserAgentObserver>>
      range_observation_;
};

// Tests that the FullscreenBrowserAgent can be created.
TEST_F(FullscreenBrowserAgentTest, CreateForBrowser) {
  EXPECT_EQ(nullptr, FullscreenBrowserAgent::FromBrowser(browser_.get()));
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  EXPECT_NE(nullptr, FullscreenBrowserAgent::FromBrowser(browser_.get()));
}

// Tests that the FullscreenBrowserAgent can add and remove observers.
TEST_F(FullscreenBrowserAgentTest, Observers) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver observer;
  agent->AddObserver(&observer);
  agent->RemoveObserver(&observer);
}

// Tests the cycle of invalidating inset ranges and calculating the new min and
// max insets.
TEST_F(FullscreenBrowserAgentTest, InvalidateInsetRange) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver base_observer;
  RangeTestFullscreenBrowserAgentObserver observer1(UIRectEdgeTop, 10.0, 50.0);
  RangeTestFullscreenBrowserAgentObserver observer2(UIRectEdgeTop, 5.0, 15.0);
  RangeTestFullscreenBrowserAgentObserver observer3(UIRectEdgeBottom, 20.0,
                                                    80.0);

  agent->AddObserver(&base_observer);
  agent->AddObserver(&observer1);
  agent->AddObserver(&observer2);
  agent->AddObserver(&observer3);

  agent->InvalidateInsetRange();

  EXPECT_TRUE(base_observer.will_update_obscured_inset_range_called_);
  EXPECT_TRUE(base_observer.did_update_obscured_inset_range_called_);

  EXPECT_EQ(15.0, agent->min_insets().top);
  EXPECT_EQ(65.0, agent->max_insets().top);
  EXPECT_EQ(20.0, agent->min_insets().bottom);
  EXPECT_EQ(80.0, agent->max_insets().bottom);

  // Calling `InvalidateInsetRange()` again when ranges are unchanged queries
  // observers via `WillUpdateObscuredInsetRange`, but does not notify
  // `DidUpdateObscuredInsetRange`.
  base_observer.will_update_obscured_inset_range_called_ = false;
  base_observer.did_update_obscured_inset_range_called_ = false;
  agent->InvalidateInsetRange();
  EXPECT_TRUE(base_observer.will_update_obscured_inset_range_called_);
  EXPECT_FALSE(base_observer.did_update_obscured_inset_range_called_);

  // Changing the reported range notifies `DidUpdateObscuredInsetRange`.
  observer3.SetRange(25.0, 85.0);
  base_observer.will_update_obscured_inset_range_called_ = false;
  base_observer.did_update_obscured_inset_range_called_ = false;
  agent->InvalidateInsetRange();
  EXPECT_TRUE(base_observer.will_update_obscured_inset_range_called_);
  EXPECT_TRUE(base_observer.did_update_obscured_inset_range_called_);
  EXPECT_EQ(25.0, agent->min_insets().bottom);
  EXPECT_EQ(85.0, agent->max_insets().bottom);

  agent->RemoveObserver(&base_observer);
  agent->RemoveObserver(&observer1);
  agent->RemoveObserver(&observer2);
  agent->RemoveObserver(&observer3);
}

// Tests that a state update requested from within a DidUpdateState()
// notification is deferred until the in-flight notification finishes, instead
// of iterating the observer list while an outer iteration is live.
TEST_F(FullscreenBrowserAgentTest, DeferReentrantUpdateFromDidUpdateState) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  RangeTestFullscreenBrowserAgentObserver range_observer(UIRectEdgeTop, 10.0,
                                                         50.0);
  ReentrantFullscreenBrowserAgentObserver reentrant_observer(PassKey());
  agent->AddObserver(&range_observer);
  agent->AddObserver(&reentrant_observer);

  // Establish the inset range. The initial expanded state maps to the max
  // inset, so collapsing below will change the insets and trigger
  // DidUpdateState().
  agent->InvalidateInsetRange();
  ASSERT_EQ(50.0, agent->insets().top);

  reentrant_observer.will_update_count_ = 0;
  reentrant_observer.did_update_count_ = 0;
  reentrant_observer.reenter_on_did_update_ = true;

  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/false);

  // The collapse is broadcast first, then the ExitFullscreen() requested from
  // DidUpdateState() is replayed, so observers end up in sync with the
  // committed progress instead of rendering the collapsed insets.
  EXPECT_EQ(2, reentrant_observer.will_update_count_);
  EXPECT_EQ(2, reentrant_observer.did_update_count_);
  EXPECT_EQ(1.0, agent->top_progress());
  EXPECT_EQ(50.0, agent->insets().top);

  agent->RemoveObserver(&range_observer);
  agent->RemoveObserver(&reentrant_observer);
}

// Tests that SetKeyboardObscuredInset updates content_insets() while leaving
// toolbar insets (min_insets, max_insets, insets) unaffected.
TEST_F(FullscreenBrowserAgentTest, SetKeyboardObscuredInset) {
  constexpr CGFloat kMinBottomToolbarInset = 20.0;
  constexpr CGFloat kMaxBottomToolbarInset = 80.0;
  constexpr CGFloat kLargeKeyboardInset = 100.0;
  constexpr CGFloat kMediumKeyboardInset = 50.0;

  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver base_observer;
  RangeTestFullscreenBrowserAgentObserver observer1(
      UIRectEdgeBottom, kMinBottomToolbarInset, kMaxBottomToolbarInset);

  agent->AddObserver(&base_observer);
  agent->AddObserver(&observer1);

  // Initialize ranges.
  agent->InvalidateInsetRange();

  EXPECT_EQ(kMinBottomToolbarInset, agent->min_insets().bottom);
  EXPECT_EQ(kMaxBottomToolbarInset, agent->max_insets().bottom);
  EXPECT_EQ(kMaxBottomToolbarInset, agent->insets().bottom);
  EXPECT_EQ(kMaxBottomToolbarInset, agent->content_insets().bottom);

  base_observer.will_update_obscured_inset_range_called_ = false;
  base_observer.did_update_obscured_inset_range_called_ = false;
  base_observer.did_update_called_ = false;

  // Set keyboard inset larger than max toolbar inset.
  agent->SetKeyboardObscuredInset(kLargeKeyboardInset);

  // Inset ranges and toolbar insets must remain unaffected by the keyboard.
  EXPECT_FALSE(base_observer.will_update_obscured_inset_range_called_);
  EXPECT_FALSE(base_observer.did_update_obscured_inset_range_called_);
  EXPECT_TRUE(base_observer.did_update_called_);
  EXPECT_EQ(kMinBottomToolbarInset, agent->min_insets().bottom);
  EXPECT_EQ(kMaxBottomToolbarInset, agent->max_insets().bottom);
  EXPECT_EQ(kMaxBottomToolbarInset, agent->insets().bottom);
  EXPECT_EQ(kLargeKeyboardInset, agent->content_insets().bottom);

  // Set keyboard inset between min and max toolbar insets.
  base_observer.did_update_called_ = false;
  agent->SetKeyboardObscuredInset(kMediumKeyboardInset);

  EXPECT_TRUE(base_observer.did_update_called_);
  EXPECT_EQ(kMinBottomToolbarInset, agent->min_insets().bottom);
  EXPECT_EQ(kMaxBottomToolbarInset, agent->max_insets().bottom);
  EXPECT_EQ(kMaxBottomToolbarInset, agent->insets().bottom);
  // While expanded, content_insets().bottom reflects
  // std::max(kMaxBottomToolbarInset, kMediumKeyboardInset).
  EXPECT_EQ(kMaxBottomToolbarInset, agent->content_insets().bottom);

  // When collapsed, content_insets().bottom reflects
  // std::max(kMinBottomToolbarInset, kMediumKeyboardInset).
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/false);
  EXPECT_EQ(kMinBottomToolbarInset, agent->insets().bottom);
  EXPECT_EQ(kMediumKeyboardInset, agent->content_insets().bottom);

  // Set keyboard inset to 0 while collapsed.
  base_observer.did_update_called_ = false;
  agent->SetKeyboardObscuredInset(0.0);

  EXPECT_TRUE(base_observer.did_update_called_);
  EXPECT_EQ(kMinBottomToolbarInset, agent->min_insets().bottom);
  EXPECT_EQ(kMaxBottomToolbarInset, agent->max_insets().bottom);
  EXPECT_EQ(kMinBottomToolbarInset, agent->insets().bottom);
  EXPECT_EQ(kMinBottomToolbarInset, agent->content_insets().bottom);

  agent->RemoveObserver(&base_observer);
  agent->RemoveObserver(&observer1);
}

// Tests that IncrementalScroll calculates progress correctly and clamps values.
TEST_F(FullscreenBrowserAgentTest, IncrementalScroll) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver base_observer;
  RangeTestFullscreenBrowserAgentObserver observer1(UIRectEdgeTop, 10.0, 50.0);
  RangeTestFullscreenBrowserAgentObserver observer2(UIRectEdgeBottom, 20.0,
                                                    80.0);

  agent->AddObserver(&base_observer);
  agent->AddObserver(&observer1);
  agent->AddObserver(&observer2);

  // Initialize ranges. Top delta = 40, Bottom delta = 60.
  agent->InvalidateInsetRange();

  EXPECT_EQ(1.0, agent->top_progress());
  EXPECT_EQ(1.0, agent->bottom_progress());
  EXPECT_TRUE(base_observer.will_update_called_);
  EXPECT_TRUE(base_observer.did_update_called_);

  // Reset observer flags.
  base_observer.will_update_called_ = false;
  base_observer.did_update_called_ = false;

  // Scroll down partially.
  agent->IncrementalScroll(20.0, 0.0, PassKey());

  EXPECT_EQ(0.5, agent->top_progress());
  EXPECT_NEAR(0.6666, agent->bottom_progress(), 0.001);
  EXPECT_EQ(30.0, agent->insets().top);
  EXPECT_NEAR(60.0, agent->insets().bottom, 0.001);

  EXPECT_TRUE(base_observer.will_update_called_);
  EXPECT_TRUE(base_observer.did_update_called_);

  // Fast scroll down to check 0.0 bounds clamping.
  agent->IncrementalScroll(200.0, 0.0, PassKey());

  EXPECT_EQ(0.0, agent->top_progress());
  EXPECT_EQ(0.0, agent->bottom_progress());
  EXPECT_EQ(10.0, agent->insets().top);
  EXPECT_EQ(20.0, agent->insets().bottom);

  // Fast scroll up to check 1.0 bounds clamping.
  agent->IncrementalScroll(-500.0, 0.0, PassKey());

  EXPECT_EQ(1.0, agent->top_progress());
  EXPECT_EQ(1.0, agent->bottom_progress());
  EXPECT_EQ(50.0, agent->insets().top);
  EXPECT_EQ(80.0, agent->insets().bottom);

  agent->RemoveObserver(&base_observer);
  agent->RemoveObserver(&observer1);
  agent->RemoveObserver(&observer2);
}

// Tests that IncrementalScroll synchronizes progress when only the bottom inset
// has a non-zero range (e.g. bottom omnibox), and ignores scroll while
// animating.
TEST_F(FullscreenBrowserAgentTest, IncrementalScrollBottomOnly) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver base_observer;
  RangeTestFullscreenBrowserAgentObserver top_observer(UIRectEdgeTop, 50.0,
                                                       50.0);
  RangeTestFullscreenBrowserAgentObserver bottom_observer(UIRectEdgeBottom,
                                                          20.0, 80.0);

  agent->AddObserver(&base_observer);
  agent->AddObserver(&top_observer);
  agent->AddObserver(&bottom_observer);

  // Initialize ranges. Top delta = 0, Bottom delta = 60.
  agent->InvalidateInsetRange();

  EXPECT_EQ(1.0, agent->top_progress());
  EXPECT_EQ(1.0, agent->bottom_progress());

  // Scroll down partially (amount = 30 out of 60).
  agent->IncrementalScroll(30.0, 0.0, PassKey());

  EXPECT_EQ(0.5, agent->top_progress());
  EXPECT_EQ(0.5, agent->bottom_progress());
  EXPECT_EQ(50.0, agent->insets().top);
  EXPECT_EQ(50.0, agent->insets().bottom);

  // Scroll down to fully collapse.
  agent->IncrementalScroll(30.0, 0.0, PassKey());

  EXPECT_EQ(0.0, agent->top_progress());
  EXPECT_EQ(0.0, agent->bottom_progress());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  // Start animated exit fullscreen.
  agent->ExitFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
      /*animated=*/true);
  EXPECT_TRUE(agent->is_animating());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->settled_state());

  // IncrementalScroll while animating must be ignored.
  agent->IncrementalScroll(15.0, 0.0, PassKey());
  EXPECT_EQ(1.0, agent->top_progress());
  EXPECT_EQ(1.0, agent->bottom_progress());

  agent->RemoveObserver(&base_observer);
  agent->RemoveObserver(&top_observer);
  agent->RemoveObserver(&bottom_observer);
}

// Tests that EnterFullscreen and ExitFullscreen correctly update progress.
TEST_F(FullscreenBrowserAgentTest, EnterExitFullscreen) {
  base::HistogramTester histogram_tester;
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver base_observer;
  agent->AddObserver(&base_observer);

  // Initialize ranges. Top delta = 40.
  RangeTestFullscreenBrowserAgentObserver observer1(UIRectEdgeTop, 10.0, 50.0);
  agent->AddObserver(&observer1);
  agent->InvalidateInsetRange();

  EXPECT_EQ(1.0, agent->top_progress());

  // Reset observer flags.
  base_observer.will_update_called_ = false;
  base_observer.did_update_called_ = false;

  // Enter Fullscreen.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/false);
  EXPECT_EQ(0.0, agent->top_progress());
  EXPECT_EQ(10.0, agent->insets().top);
  EXPECT_TRUE(base_observer.will_update_called_);
  EXPECT_TRUE(base_observer.did_update_called_);
  histogram_tester.ExpectUniqueSample(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByCode, 1);

  base_observer.will_update_called_ = false;
  base_observer.did_update_called_ = false;

  // Exit Fullscreen.
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);
  EXPECT_EQ(1.0, agent->top_progress());
  EXPECT_EQ(50.0, agent->insets().top);
  EXPECT_TRUE(base_observer.will_update_called_);
  EXPECT_TRUE(base_observer.did_update_called_);
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByCode, 1);

  agent->RemoveObserver(&base_observer);
  agent->RemoveObserver(&observer1);
}

// Tests that `EnterFullscreen()` is a no-op when fullscreen is disabled: no
// progress/state change, no observer broadcast, and no metrics recorded.
TEST_F(FullscreenBrowserAgentTest, EnterFullscreenWhenDisabled) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver base_observer;
  RangeTestFullscreenBrowserAgentObserver range_observer(UIRectEdgeTop, 10.0,
                                                         50.0);
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      base_observation(&base_observer);
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      range_observation(&range_observer);
  base_observation.Observe(agent);
  range_observation.Observe(agent);
  agent->InvalidateInsetRange();

  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  ASSERT_FALSE(agent->IsEnabled());

  // Advance time so timing histograms would be recorded if `EnterFullscreen()`
  // were not guarded.
  task_environment_.FastForwardBy(base::Seconds(5));

  base_observer.will_update_called_ = false;
  base_observer.did_update_called_ = false;
  base_observer.did_transition_called_ = false;
  base::HistogramTester histogram_tester;

  for (bool animated : {false, true}) {
    SCOPED_TRACE(animated);
    agent->EnterFullscreen(
        PassKey(), FullscreenModeTransitionTrigger::kForcedByCode, animated);
    EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
    EXPECT_EQ(FullscreenState::kUIExpanded, agent->settled_state());
    EXPECT_FALSE(agent->is_animating());
    EXPECT_EQ(50.0, agent->insets().top);
    EXPECT_FALSE(base_observer.will_update_called_);
    EXPECT_FALSE(base_observer.did_update_called_);
    EXPECT_FALSE(base_observer.did_transition_called_);
  }

  histogram_tester.ExpectTotalCount(
      kEnterFullscreenModeTransitionTriggerHistogram, 0);
  histogram_tester.ExpectTotalCount(kTimeNotInFullscreenHistogram, 0);

  // Adding a nested disabler while already expanded does not reset the
  // `TimeNotInFullscreen` clock.
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  task_environment_.FastForwardBy(base::Seconds(3));

  // Re-enabling allows entering fullscreen again.
  agent->DecrementDisabledCounter(PassKey());
  agent->DecrementDisabledCounter(PassKey());
  ASSERT_TRUE(agent->IsEnabled());
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/false);
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  EXPECT_EQ(10.0, agent->insets().top);
  EXPECT_TRUE(base_observer.did_update_called_);
  EXPECT_TRUE(base_observer.did_transition_called_);
  histogram_tester.ExpectUniqueSample(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByCode, 1);
  histogram_tester.ExpectUniqueTimeSample(kTimeNotInFullscreenHistogram,
                                          base::Seconds(8), 1);
}

// Tests that `IncrementDisabledCounter()` exits fullscreen on the first
// disabler, keeps an in-flight animated exit running for a nested animated
// disabler, and settles immediately when a non-animated disabler is added.
TEST_F(FullscreenBrowserAgentTest, IncrementDisabledCounterExpandsToolbars) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver observer;
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      observation(&observer);
  observation.Observe(agent);

  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/false);
  ASSERT_EQ(FullscreenState::kUICollapsed, agent->State());

  base::HistogramTester histogram_tester;

  // First disabler starts an animated exit.
  observer.did_transition_called_ = false;
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/true);
  EXPECT_EQ(1u, agent->disabled_count());
  EXPECT_FALSE(agent->IsEnabled());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  ASSERT_TRUE(agent->is_animating());
  ASSERT_FALSE(observer.did_transition_called_);

  // A nested animated disabler does not interrupt the in-flight animation.
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByBubble,
      /*animated=*/true);
  EXPECT_EQ(2u, agent->disabled_count());
  ASSERT_TRUE(agent->is_animating());
  ASSERT_FALSE(observer.did_transition_called_);

  // A subsequent non-animated disabler interrupts the in-flight animation and
  // settles immediately to expanded without double-recording exit metrics.
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByInfobar,
      /*animated=*/false);
  EXPECT_EQ(3u, agent->disabled_count());
  EXPECT_FALSE(agent->IsEnabled());
  EXPECT_FALSE(agent->is_animating());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  EXPECT_TRUE(observer.did_transition_called_);
  EXPECT_EQ(FullscreenTransition::kExitFullscreen, observer.transition_);
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kDisabledByOverlay, 1);
}

// Tests that the disabled counter increments and decrements correctly.
TEST_F(FullscreenBrowserAgentTest, DisabledCounter) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  EXPECT_EQ(0u, agent->disabled_count());
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay, true);
  EXPECT_EQ(1u, agent->disabled_count());
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay, false);
  EXPECT_EQ(2u, agent->disabled_count());
  agent->DecrementDisabledCounter(PassKey());
  EXPECT_EQ(1u, agent->disabled_count());
  agent->DecrementDisabledCounter(PassKey());
  EXPECT_EQ(0u, agent->disabled_count());
  agent->DecrementDisabledCounter(PassKey());  // Should not go below zero.
  EXPECT_EQ(0u, agent->disabled_count());
}

// Tests that FullscreenDidTransition is called correctly.
TEST_F(FullscreenBrowserAgentTest, FullscreenDidTransition) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver observer;
  agent->AddObserver(&observer);

  // Enter Fullscreen (non-animated).
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/false);
  EXPECT_TRUE(observer.did_transition_called_);
  EXPECT_EQ(FullscreenTransition::kEnterFullscreen, observer.transition_);

  observer.did_transition_called_ = false;

  // Exit Fullscreen (non-animated).
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);
  EXPECT_TRUE(observer.did_transition_called_);
  EXPECT_EQ(FullscreenTransition::kExitFullscreen, observer.transition_);

  agent->RemoveObserver(&observer);
}

// Tests that the settled state is committed as soon as an animated transition
// starts, so that it cannot contradict the progress if the animation is later
// interrupted.
TEST_F(FullscreenBrowserAgentTest, SettledStateCommittedWhenAnimationStarts) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  ASSERT_EQ(FullscreenState::kUIExpanded, agent->settled_state());

  agent->EnterFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
      /*animated=*/true);

  // The progress is committed synchronously, so the settled state must be too.
  EXPECT_TRUE(agent->is_animating());
  EXPECT_EQ(0.0, agent->top_progress());
  EXPECT_EQ(0.0, agent->bottom_progress());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->settled_state());
}

// Tests that a non-animated transition requested while an animation towards the
// same target is in flight still settles the state and releases the animating
// flag. Regression test for the app being backgrounded mid-animation, where the
// background handler requests a non-animated exit while an animated exit is
// already running.
TEST_F(FullscreenBrowserAgentTest, NonAnimatedTransitionInterruptsAnimation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kFullscreenEasedTransitions);

  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/false);
  ASSERT_EQ(FullscreenState::kUICollapsed, agent->settled_state());

  // Start an animated exit. The progress reaches the target immediately, while
  // the animation is still running.
  agent->ExitFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
      /*animated=*/true);
  ASSERT_TRUE(agent->is_animating());
  ASSERT_EQ(1.0, agent->top_progress());

  // The backgrounding handler requests the same target without animation.
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);

  EXPECT_FALSE(agent->is_animating());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->settled_state());

  // Scrolling must still be handled: a stuck animating flag would drop it.
  agent->IncrementalScroll(kEasedTransitionScrollDistance / 2.0, 0.0,
                           PassKey());
  EXPECT_LT(agent->top_progress(), 1.0);
}

// Tests that the completion of an animation that was superseded by a newer
// transition does not clobber the state owned by that newer transition.
TEST_F(FullscreenBrowserAgentTest, SupersededAnimationDoesNotClobberState) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver observer;
  agent->AddObserver(&observer);

  agent->EnterFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
      /*animated=*/true);
  ASSERT_TRUE(agent->is_animating());

  // Supersede the enter animation before it completes.
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/true);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->settled_state());

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return !agent->is_animating();
      }));

  EXPECT_EQ(1.0, agent->top_progress());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->settled_state());
  EXPECT_TRUE(observer.did_transition_called_);
  EXPECT_EQ(FullscreenTransition::kExitFullscreen, observer.transition_);

  agent->RemoveObserver(&observer);
}

// Tests that IsEnabled() returns correct values.
TEST_F(FullscreenBrowserAgentTest, IsEnabled) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  EXPECT_TRUE(agent->IsEnabled());

  // Disable fullscreen.
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  EXPECT_FALSE(agent->IsEnabled());

  // Re-enable.
  agent->DecrementDisabledCounter(PassKey());
  EXPECT_TRUE(agent->IsEnabled());
}

// Tests that the animation duration is set correctly during animated
// transitions.
TEST_F(FullscreenBrowserAgentTest, AnimationDuration) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver observer;
  agent->AddObserver(&observer);

  // Initialize ranges.
  RangeTestFullscreenBrowserAgentObserver observer1(UIRectEdgeTop, 10.0, 50.0);
  agent->AddObserver(&observer1);
  agent->InvalidateInsetRange();

  // Enter Fullscreen with animation.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/true);

  EXPECT_EQ(base::Seconds(kMaterialDuration1), observer.animation_duration_);

  agent->RemoveObserver(&observer);
  agent->RemoveObserver(&observer1);
}

// Tests that State() returns correct values.
TEST_F(FullscreenBrowserAgentTest, State) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());

  // Enter Fullscreen.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/false);
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  // Disable fullscreen (which also exits fullscreen).
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
}

// Tests that WillShutDown is called correctly.
TEST_F(FullscreenBrowserAgentTest, WillShutDown) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  TestFullscreenBrowserAgentObserver observer;
  agent->AddObserver(&observer);

  EXPECT_FALSE(observer.will_shut_down_called_);

  // Destroy the browser, which destroys the agent.
  browser_.reset();

  EXPECT_TRUE(observer.will_shut_down_called_);
}

// Test forcing fullscreen mode for a single feature.
TEST_F(FullscreenBrowserAgentTest, ForceFullscreenSingleFeature) {
  base::HistogramTester histogram_tester;
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kHideToolbars);
  EXPECT_TRUE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  histogram_tester.ExpectBucketCount(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByHideToolbars, 1);

  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kHideToolbars);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByCode, 1);

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kFindInPage);
  EXPECT_TRUE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  histogram_tester.ExpectBucketCount(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByFindInPage, 1);

  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kFindInPage);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByFindInPage, 1);

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  EXPECT_TRUE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  histogram_tester.ExpectBucketCount(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByKeyboard, 1);

  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  histogram_tester.ExpectBucketCount(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByKeyboard, 1);
}

// Test forcing fullscreen mode with multiple features.
TEST_F(FullscreenBrowserAgentTest, ForceFullscreenMultipleFeatures) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kHideToolbars);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kFindInPage);
  EXPECT_TRUE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kHideToolbars);
  EXPECT_TRUE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kFindInPage);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
}

// Tests that forcing fullscreen solely for `ForceFullscreenFeature::kKeyboard`
// collapses progress and notifies `DidUpdateState()`, while preserving
// `insets()` and `interpolated_insets()` across keyboard show/hide and still
// updating `content_insets()` for the keyboard height.
TEST_F(FullscreenBrowserAgentTest, ForceFullscreenKeyboardPreservesInsets) {
  constexpr CGFloat kKeyboardHeight = 300.0;

  FullscreenBrowserAgent* agent = SetUpAgentWithInsetRange(
      UIRectEdgeBottom, kMinBottomInset, kMaxBottomInset);
  ASSERT_EQ(kMaxBottomInset, agent->insets().bottom);

  // Entering keyboard-forced fullscreen collapses progress and broadcasts
  // `DidUpdateState()`, but keeps `insets()` and `interpolated_insets()` at the
  // expanded height across animation frames.
  range_observer_->did_update_called_ = false;
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  NotifyInterpolatedProgress(agent, 0.5);
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  EXPECT_TRUE(range_observer_->did_update_called_);
  EXPECT_EQ(kMaxBottomInset, agent->insets().bottom);
  EXPECT_EQ(kMaxBottomInset, agent->interpolated_insets().bottom);

  // `SetKeyboardObscuredInset()` updates `content_insets().bottom` without
  // mutating `insets()`.
  agent->SetKeyboardObscuredInset(kKeyboardHeight);
  EXPECT_EQ(kMaxBottomInset, agent->insets().bottom);
  EXPECT_EQ(kKeyboardHeight, agent->content_insets().bottom);

  // Releasing `kKeyboard` restores expanded progress and clears the keyboard
  // content inset without ever changing `insets()`.
  agent->SetKeyboardObscuredInset(0.0);
  range_observer_->did_update_called_ = false;
  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);
  NotifyInterpolatedProgress(agent, 0.5);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  EXPECT_TRUE(range_observer_->did_update_called_);
  EXPECT_EQ(kMaxBottomInset, agent->insets().bottom);
  EXPECT_EQ(kMaxBottomInset, agent->interpolated_insets().bottom);
  EXPECT_EQ(kMaxBottomInset, agent->content_insets().bottom);

  // Entering `kKeyboard` from already-collapsed preserves collapsed insets.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  ASSERT_EQ(kMinBottomInset, agent->insets().bottom);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  EXPECT_EQ(kMinBottomInset, agent->insets().bottom);
}

// Tests that `ForceFullscreenFeature::kKeyboard` resyncs `insets()` when inset
// preservation ends via another forcing feature, `ClearForceFullscreen()`,
// `InvalidateInsetRange()`, disablers, or releasing `kKeyboard` back to a
// previously collapsed state after a disabler expanded insets.
TEST_F(FullscreenBrowserAgentTest,
       ForceFullscreenKeyboardResyncsInsetsWhenPreservationEnds) {
  FullscreenBrowserAgent* agent = SetUpAgentWithInsetRange(
      UIRectEdgeBottom, kMinBottomInset, kMaxBottomInset);

  // Adding another forcing feature while `kKeyboard` is active immediately
  // unfreezes and updates `insets()` to the collapsed height.
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  ASSERT_EQ(kMaxBottomInset, agent->insets().bottom);

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kFindInPage);
  EXPECT_EQ(kMinBottomInset, agent->insets().bottom);

  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kFindInPage);
  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);
  ASSERT_EQ(kMaxBottomInset, agent->insets().bottom);

  // `ClearForceFullscreen(kKeyboard)` unfreezes and syncs collapsed insets.
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  ASSERT_EQ(kMaxBottomInset, agent->insets().bottom);
  agent->ClearForceFullscreen(PassKey(), ForceFullscreenFeature::kKeyboard);
  EXPECT_EQ(kMinBottomInset, agent->insets().bottom);

  // `InvalidateInsetRange()` updates insets even while `kKeyboard` is active.
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  ASSERT_EQ(kMaxBottomInset, agent->insets().bottom);
  agent->InvalidateInsetRange();
  EXPECT_EQ(kMinBottomInset, agent->insets().bottom);

  // Disablers take precedence over `kKeyboard` and update insets to expanded.
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  EXPECT_EQ(kMaxBottomInset, agent->insets().bottom);
  agent->DecrementDisabledCounter(PassKey());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  EXPECT_EQ(kMaxBottomInset, agent->insets().bottom);
  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);

  // If toolbars were collapsed before `kKeyboard` and a disabler expanded and
  // re-entered `kKeyboard` (preserving expanded insets), releasing `kKeyboard`
  // keeps toolbars collapsed and resyncs `insets()` back to collapsed.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  ASSERT_EQ(kMinBottomInset, agent->insets().bottom);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  ASSERT_EQ(kMaxBottomInset, agent->insets().bottom);
  agent->DecrementDisabledCounter(PassKey());
  ASSERT_EQ(FullscreenState::kUICollapsed, agent->State());
  ASSERT_EQ(kMaxBottomInset, agent->insets().bottom);
  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  EXPECT_EQ(kMinBottomInset, agent->insets().bottom);
}

// Tests that releasing forced fullscreen keeps toolbars collapsed if they were
// already collapsed before forced fullscreen began, including across
// overlapping forced features, without recording spurious transition triggers.
TEST_F(FullscreenBrowserAgentTest, ForceFullscreenRestoresCollapsedState) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  ASSERT_EQ(FullscreenState::kUICollapsed, agent->State());

  base::HistogramTester histogram_tester;

  // Single forcing feature.
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  // Overlapping forcing features stay collapsed until all are released.
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kFindInPage);
  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);
  EXPECT_TRUE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kFindInPage);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  histogram_tester.ExpectTotalCount(
      kEnterFullscreenModeTransitionTriggerHistogram, 0);
  histogram_tester.ExpectTotalCount(
      kExitFullscreenModeTransitionTriggerHistogram, 0);
}

// Tests that explicit exits (`ExitFullscreen()` while forced,
// `ExitForceFullscreen()`) and entering forced fullscreen from partial scroll
// (`kInProgress`) expand toolbars instead of staying collapsed.
TEST_F(FullscreenBrowserAgentTest,
       ExitFullscreenWhileForcedClearsSavedCollapsedState) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  // Partial scroll (`kInProgress`) expands on release.
  RangeTestFullscreenBrowserAgentObserver observer(UIRectEdgeTop, 0.0, 100.0);
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      observation(&observer);
  observation.Observe(agent);
  agent->InvalidateInsetRange();
  agent->IncrementalScroll(50.0, 0.0, PassKey());
  ASSERT_EQ(FullscreenState::kInProgress, agent->State());

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  observation.Reset();

  // `ExitFullscreen()` while forced clears saved state so release expands.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kKeyboard);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());

  // `ExitForceFullscreen()` always expands immediately.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kKeyboard);
  agent->ExitForceFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserTappedCollapsedToolbar);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
}

// Tests exiting forced fullscreen mode for all features as well as exiting
// non-forced fullscreen, verifying that the passed transition trigger is
// recorded.
TEST_F(FullscreenBrowserAgentTest, ExitForceFullscreen) {
  base::HistogramTester histogram_tester;
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kHideToolbars);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kFindInPage);
  EXPECT_TRUE(agent->IsForceFullscreen());
  histogram_tester.ExpectUniqueSample(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByHideToolbars, 1);

  agent->ExitForceFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserTappedCollapsedToolbar);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kUserTappedCollapsedToolbar, 1);

  // Calling `ExitForceFullscreen()` when fullscreen was not forced still exits
  // regular fullscreen and records the passed trigger.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  agent->ExitForceFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserTappedCollapsedToolbar);
  EXPECT_FALSE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());
  histogram_tester.ExpectUniqueSample(
      kExitFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kUserTappedCollapsedToolbar, 2);
}

// Test interaction between disabled counter and forced fullscreen mode.
TEST_F(FullscreenBrowserAgentTest, ForceFullscreenWithDisabledCounter) {
  base::HistogramTester histogram_tester;
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  EXPECT_FALSE(agent->IsEnabled());

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kHideToolbars);
  EXPECT_TRUE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());

  agent->DecrementDisabledCounter(PassKey());
  EXPECT_TRUE(agent->IsEnabled());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  histogram_tester.ExpectUniqueSample(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByHideToolbars, 1);

  // Adding a disabler while forced fullscreen is active must expand toolbars,
  // and releasing it must re-enter forced fullscreen.
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  EXPECT_FALSE(agent->IsEnabled());
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());

  agent->DecrementDisabledCounter(PassKey());
  EXPECT_TRUE(agent->IsEnabled());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  histogram_tester.ExpectBucketCount(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByHideToolbars, 2);

  // `kFindInPage` re-enters with `kForcedByFindInPage`.
  agent->ForceFullscreen(PassKey(), /*enable=*/false,
                         ForceFullscreenFeature::kHideToolbars);
  agent->IncrementDisabledCounter(
      PassKey(), FullscreenModeTransitionTrigger::kDisabledByOverlay,
      /*animated=*/false);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kFindInPage);
  agent->DecrementDisabledCounter(PassKey());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
  histogram_tester.ExpectBucketCount(
      kEnterFullscreenModeTransitionTriggerHistogram,
      FullscreenModeTransitionTrigger::kForcedByFindInPage, 1);
}

// Tests that `TimeInFullscreen` is discarded on non-`kForcedByCode` code
// triggers (such as `kForcedByFindInPage`) and recorded on user-driven exit
// triggers (such as `kUserTappedCollapsedToolbar`).
TEST_F(FullscreenBrowserAgentTest,
       TimeInFullscreenDependsOnIsForcedByCodeTransitionTrigger) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  base::HistogramTester histogram_tester;
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  task_environment_.FastForwardBy(base::Seconds(5));
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByFindInPage,
                        /*animated=*/false);
  histogram_tester.ExpectTotalCount(kTimeInFullscreenHistogram, 0);

  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  task_environment_.FastForwardBy(base::Seconds(5));
  agent->ExitFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserTappedCollapsedToolbar,
      /*animated=*/false);
  histogram_tester.ExpectUniqueTimeSample(kTimeInFullscreenHistogram,
                                          base::Seconds(5), 1);
}

// Tests that `ClearForceFullscreen()` clears the specified feature without
// clearing other forced features so subsequent `ExitFullscreen()` exits only
// when no other forced features remain active.
TEST_F(FullscreenBrowserAgentTest, ClearForceFullscreen) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kHideToolbars);
  EXPECT_TRUE(agent->IsForceFullscreen());
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());

  agent->ClearForceFullscreen(PassKey(), ForceFullscreenFeature::kHideToolbars);
  EXPECT_FALSE(agent->IsForceFullscreen());
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);
  EXPECT_EQ(FullscreenState::kUIExpanded, agent->State());

  // Non-manual forced features (e.g. Find in Page) remain active.
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kFindInPage);
  agent->ForceFullscreen(PassKey(), /*enable=*/true,
                         ForceFullscreenFeature::kHideToolbars);
  agent->ClearForceFullscreen(PassKey(), ForceFullscreenFeature::kHideToolbars);
  EXPECT_TRUE(agent->IsForceFullscreen());
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);
  EXPECT_EQ(FullscreenState::kUICollapsed, agent->State());
}

// Test that TimeInFullscreen and TimeNotInFullscreen histograms are recorded
// correctly on transitions, and that forced exits discard TimeInFullscreen.
TEST_F(FullscreenBrowserAgentTest, FullscreenTimingHistograms) {
  base::HistogramTester histogram_tester;
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  // Advance time while not in fullscreen.
  task_environment_.FastForwardBy(base::Seconds(5));

  // Enter fullscreen.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  histogram_tester.ExpectTotalCount(kTimeNotInFullscreenHistogram, 1);
  histogram_tester.ExpectTimeBucketCount(kTimeNotInFullscreenHistogram,
                                         base::Seconds(5), 1);
  histogram_tester.ExpectTotalCount(kTimeInFullscreenHistogram, 0);

  // Advance time while in fullscreen.
  task_environment_.FastForwardBy(base::Seconds(10));

  // Exit fullscreen via user action.
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kUserControlled,
                        /*animated=*/false);
  histogram_tester.ExpectTotalCount(kTimeInFullscreenHistogram, 1);
  histogram_tester.ExpectTimeBucketCount(kTimeInFullscreenHistogram,
                                         base::Seconds(10), 1);

  // Advance time while not in fullscreen again.
  task_environment_.FastForwardBy(base::Seconds(4));

  // Enter fullscreen again.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  histogram_tester.ExpectTotalCount(kTimeNotInFullscreenHistogram, 2);
  histogram_tester.ExpectTimeBucketCount(kTimeNotInFullscreenHistogram,
                                         base::Seconds(4), 1);

  // Advance time in fullscreen.
  task_environment_.FastForwardBy(base::Seconds(8));

  // Exit fullscreen via forced exit (e.g. navigation or code-driven).
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);
  // TimeInFullscreen should NOT be recorded for forced exits.
  histogram_tester.ExpectTotalCount(kTimeInFullscreenHistogram, 1);

  // Advance time after forced exit.
  task_environment_.FastForwardBy(base::Seconds(12));

  // Enter fullscreen again.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kUserControlled,
                         /*animated=*/false);
  // Timer should have reset at forced exit, recording 12s.
  histogram_tester.ExpectTotalCount(kTimeNotInFullscreenHistogram, 3);
  histogram_tester.ExpectTimeBucketCount(kTimeNotInFullscreenHistogram,
                                         base::Seconds(12), 1);
}

// Test that TimeInFullscreen and TimeNotInFullscreen histograms are recorded
// correctly on incremental scrolls.
TEST_F(FullscreenBrowserAgentTest, IncrementalScrollTimingHistograms) {
  base::HistogramTester histogram_tester;
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  RangeTestFullscreenBrowserAgentObserver observer1(UIRectEdgeTop, 10.0, 50.0);
  RangeTestFullscreenBrowserAgentObserver observer2(UIRectEdgeBottom, 20.0,
                                                    80.0);
  agent->AddObserver(&observer1);
  agent->AddObserver(&observer2);
  agent->InvalidateInsetRange();

  // Advance time before scrolling.
  task_environment_.FastForwardBy(base::Seconds(7));

  // Scroll down completely into fullscreen mode.
  agent->IncrementalScroll(200.0, 0.0, PassKey());
  EXPECT_EQ(0.0, agent->top_progress());
  EXPECT_EQ(0.0, agent->bottom_progress());

  histogram_tester.ExpectTotalCount(kTimeNotInFullscreenHistogram, 1);
  histogram_tester.ExpectTimeBucketCount(kTimeNotInFullscreenHistogram,
                                         base::Seconds(7), 1);
  histogram_tester.ExpectTotalCount(kTimeInFullscreenHistogram, 0);

  // Advance time while in fullscreen mode.
  task_environment_.FastForwardBy(base::Seconds(12));

  // Scroll up completely out of fullscreen mode.
  agent->IncrementalScroll(-500.0, 0.0, PassKey());
  EXPECT_EQ(1.0, agent->top_progress());
  EXPECT_EQ(1.0, agent->bottom_progress());

  histogram_tester.ExpectTotalCount(kTimeInFullscreenHistogram, 1);
  histogram_tester.ExpectTimeBucketCount(kTimeInFullscreenHistogram,
                                         base::Seconds(12), 1);

  agent->RemoveObserver(&observer1);
  agent->RemoveObserver(&observer2);
}

// Tests that `ExitFullscreen`'s `animate_alongside` block runs after observers
// update state when a transition occurs (inside the UIKit animation block when
// animated), and is skipped when already expanded or forced fullscreen.
TEST_F(FullscreenBrowserAgentTest, ExitFullscreenAnimateAlongside) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  RangeTestFullscreenBrowserAgentObserver observer(UIRectEdgeBottom, 0.0, 60.0);
  RangeTestFullscreenBrowserAgentObserver* observer_ptr = &observer;
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      observation(&observer);
  observation.Observe(agent);
  agent->InvalidateInsetRange();

  __block bool ran = false;
  for (bool animated : {false, true}) {
    SCOPED_TRACE(animated ? "animated" : "non_animated");
    agent->EnterFullscreen(PassKey(),
                           FullscreenModeTransitionTrigger::kUserControlled,
                           /*animated=*/false);
    ASSERT_EQ(agent->insets().bottom, 0.0);

    ran = false;
    observer.did_update_called_ = false;
    __block bool did_update_when_run = false;
    __block NSTimeInterval animation_duration = -1.0;
    agent->ExitFullscreen(
        PassKey(), FullscreenModeTransitionTrigger::kBottomReached, animated, ^{
          ran = true;
          did_update_when_run = observer_ptr->did_update_called_;
          animation_duration = [UIView inheritedAnimationDuration];
        });
    EXPECT_TRUE(ran);
    EXPECT_TRUE(did_update_when_run);
    EXPECT_EQ(animation_duration > 0.0, animated);
  }

  // Already expanded: no transition occurs, so `animate_alongside` is skipped.
  ran = false;
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kBottomReached,
                        /*animated=*/true, ^{
                          ran = true;
                        });
  EXPECT_FALSE(ran);

  // Forced fullscreen: exit is ignored, so `animate_alongside` is skipped.
  agent->ForceFullscreen(PassKey(), true, ForceFullscreenFeature::kFindInPage);
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kBottomReached,
                        /*animated=*/true, ^{
                          ran = true;
                        });
  EXPECT_FALSE(ran);
}

// Tests that `interpolated_insets()` interpolates diverging top/bottom insets,
// retargets mid-animation, snaps on non-animated interruption, clamps overshoot
// to non-negative edges, and snaps when `InvalidateInsetRange()` runs.
TEST_F(FullscreenBrowserAgentTest,
       InterpolatedInsetsOvershootRetargetAndInterrupt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kFullscreenEasedTransitions);

  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  RangeTestFullscreenBrowserAgentObserver top_observer(UIRectEdgeTop, 0.0,
                                                       40.0);
  RangeTestFullscreenBrowserAgentObserver bottom_observer(UIRectEdgeBottom, 0.0,
                                                          80.0);
  TestFullscreenBrowserAgentObserver observer;
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      top_observation(&top_observer);
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      bottom_observation(&bottom_observer);
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      observation(&observer);
  top_observation.Observe(agent);
  bottom_observation.Observe(agent);
  observation.Observe(agent);
  agent->InvalidateInsetRange();

  // Scroll 40pt so top reaches 0.0 while bottom is at 0.5 (40pt), then enter
  // fullscreen: bottom must still interpolate smoothly despite top being at 0.
  agent->IncrementalScroll(40.0, 0.0, PassKey());
  agent->EnterFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
      /*animated=*/true);
  ASSERT_TRUE(agent->is_animating());

  NotifyInterpolatedProgress(agent, 0.5);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsMake(0.0, 0, 20.0, 0),
                                            agent->interpolated_insets()));

  // Retargeting mid-animation starts from current `interpolated_insets()`.
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/true);
  NotifyInterpolatedProgress(agent, 0.5);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsMake(20.0, 0, 50.0, 0),
                                            agent->interpolated_insets()));

  // Non-animated exit to the same target interrupts and settles observers.
  observer.interpolated_insets_updates_.clear();
  agent->ExitFullscreen(PassKey(),
                        FullscreenModeTransitionTrigger::kForcedByCode,
                        /*animated=*/false);
  EXPECT_FALSE(agent->is_animating());
  ASSERT_EQ(1u, observer.interpolated_insets_updates_.size());
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsMake(40.0, 0, 80.0, 0),
                                    observer.interpolated_insets_updates_[0]));

  // Overshoot (`eased_progress > 1.0`) clamps edges to non-negative, and
  // `InvalidateInsetRange()` mid-animation snaps the interpolation baseline.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/true);
  NotifyInterpolatedProgress(agent, 1.5);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsZero,
                                            agent->interpolated_insets()));
  top_observer.SetRange(10.0, 60.0);
  bottom_observer.SetRange(0.0, 0.0);
  agent->InvalidateInsetRange();
  NotifyInterpolatedProgress(agent, 0.5);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsMake(10.0, 0, 0.0, 0),
                                            agent->interpolated_insets()));
}

// Tests that a reentrant non-animated `ExitFullscreen()` from `DidUpdateState`
// or `DidUpdateInterpolatedProgress` during an animated `EnterFullscreen()`
// settles with fresh expanded insets without nesting observer broadcasts.
TEST_F(FullscreenBrowserAgentTest,
       ReentrantNonAnimatedExitDuringAnimatedEnterSettlesFreshInsets) {
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());

  RangeTestFullscreenBrowserAgentObserver range_observer(UIRectEdgeTop, 10.0,
                                                         50.0);
  ReentrantFullscreenBrowserAgentObserver reentrant_observer(PassKey());
  TestFullscreenBrowserAgentObserver observer;
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      range_observation(&range_observer);
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      reentrant_observation(&reentrant_observer);
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      observation(&observer);
  range_observation.Observe(agent);
  reentrant_observation.Observe(agent);
  observation.Observe(agent);
  agent->InvalidateInsetRange();

  reentrant_observer.reenter_on_did_update_ = true;
  observer.interpolated_insets_updates_.clear();
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/true);

  EXPECT_FALSE(agent->is_animating());
  EXPECT_DOUBLE_EQ(50.0, agent->interpolated_insets().top);
  ASSERT_EQ(1u, observer.interpolated_insets_updates_.size());
  EXPECT_DOUBLE_EQ(50.0, observer.interpolated_insets_updates_[0].top);

  // Re-entering from a display-link tick must also defer the nested transition
  // until the outer frame broadcast completes, then settle expanded insets.
  agent->EnterFullscreen(PassKey(),
                         FullscreenModeTransitionTrigger::kForcedByCode,
                         /*animated=*/true);
  ASSERT_TRUE(agent->is_animating());
  reentrant_observer.reenter_on_interpolated_progress_ = true;
  observer.interpolated_insets_updates_.clear();
  observer.did_transition_called_ = false;
  NotifyInterpolatedProgress(agent, 0.5);

  EXPECT_FALSE(agent->is_animating());
  EXPECT_TRUE(observer.did_transition_called_);
  EXPECT_DOUBLE_EQ(50.0, agent->interpolated_insets().top);
  ASSERT_EQ(2u, observer.interpolated_insets_updates_.size());
  EXPECT_DOUBLE_EQ(10.0, observer.interpolated_insets_updates_[0].top);
  EXPECT_DOUBLE_EQ(50.0, observer.interpolated_insets_updates_[1].top);
}
