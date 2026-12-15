// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/views/frame/macos_glass_tint_observer.h"

#import <Foundation/Foundation.h>

#include <limits>
#include <memory>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

NSString* const kNSGlassTintAmountKey = @"NSGlassTintAmount";
NSString* const kNSGlassEffectDiffusionDidChangeNotification =
    @"NSGlassEffectDiffusionDidChangeNotification";

class MacOSGlassTintObserverTest : public testing::Test {
 protected:
  void SetUp() override {
    notification_center_ = [[NSNotificationCenter alloc] init];
    defaults_ = [NSMutableDictionary dictionary];
  }

  void TearDown() override {
    defaults_ = nil;
    notification_center_ = nil;
  }

  std::unique_ptr<MacOSGlassTintObserver> CreateObserver() {
    return MacOSGlassTintObserver::CreateForTesting(notification_center_,
                                                    defaults_);
  }

  void WriteTintValue(id value) {
    if (value) {
      defaults_[kNSGlassTintAmountKey] = value;
    } else {
      [defaults_ removeObjectForKey:kNSGlassTintAmountKey];
    }
  }

  void PostDiffusionDidChange() {
    [notification_center_
        postNotificationName:kNSGlassEffectDiffusionDidChangeNotification
                      object:nil];
  }

  void PostDiffusionDidChangeFromBackgroundThread() {
    base::Thread background_thread("GlassTintNotificationTestThread");
    ASSERT_TRUE(background_thread.Start());
    NSNotificationCenter* center = notification_center_;
    background_thread.task_runner()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](NSNotificationCenter* target_center) {
                         [target_center
                             postNotificationName:
                                 kNSGlassEffectDiffusionDidChangeNotification
                                           object:nil];
                       },
                       center));
    background_thread.Stop();
  }

  void SetTintValue(id value) {
    WriteTintValue(value);
    PostDiffusionDidChange();
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  NSNotificationCenter* __strong notification_center_;
  NSMutableDictionary* __strong defaults_;
};

TEST_F(MacOSGlassTintObserverTest, ReadsInitialValueAndNotifiesOnChange) {
  WriteTintValue(@0.25f);

  auto observer = CreateObserver();
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.25f);

  int notify_count = 0;
  auto subscription = observer->RegisterCallback(
      base::BindLambdaForTesting([&] { ++notify_count; }));

  // Uncommitted writes are ignored until the diffusion notification fires.
  WriteTintValue(@0.0f);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.25f);
  EXPECT_EQ(notify_count, 0);

  SetTintValue(@0.75f);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.75f);
  EXPECT_EQ(notify_count, 1);

  // Unchanged value does not trigger another notification.
  SetTintValue(@0.75f);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.75f);
  EXPECT_EQ(notify_count, 1);

  SetTintValue(@0.1f);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.1f);
  EXPECT_EQ(notify_count, 2);
}

TEST_F(MacOSGlassTintObserverTest, ClampsAndHandlesStringsAndInvalidValues) {
  auto observer = CreateObserver();
  EXPECT_FLOAT_EQ(observer->GetTintAmount(),
                  MacOSGlassTintObserver::kDefaultTintAmount);

  SetTintValue(@-0.5f);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.0f);

  SetTintValue(@2.5f);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 1.0f);

  SetTintValue(@"0.3");
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.3f);

  SetTintValue(@"1e100");
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 1.0f);

  SetTintValue(@"-1e100");
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.0f);

  SetTintValue(@"not-a-number");
  EXPECT_FLOAT_EQ(observer->GetTintAmount(),
                  MacOSGlassTintObserver::kDefaultTintAmount);

  SetTintValue(@0.2f);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.2f);

  SetTintValue(@(std::numeric_limits<float>::quiet_NaN()));
  EXPECT_FLOAT_EQ(observer->GetTintAmount(),
                  MacOSGlassTintObserver::kDefaultTintAmount);

  SetTintValue(@0.2f);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.2f);

  SetTintValue(nil);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(),
                  MacOSGlassTintObserver::kDefaultTintAmount);
}

TEST_F(MacOSGlassTintObserverTest, ScopedOverrideOverridesAndRestores) {
  WriteTintValue(@0.4f);
  auto observer = CreateObserver();
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.4f);

  int notify_count = 0;
  auto subscription = observer->RegisterCallback(
      base::BindLambdaForTesting([&] { ++notify_count; }));

  // Overriding to the already-reported value does not notify.
  {
    MacOSGlassTintObserver::ScopedTintAmountOverrideForTesting same_override(
        *observer, 0.4f);
    EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.4f);
    EXPECT_EQ(notify_count, 0);
  }
  EXPECT_EQ(notify_count, 0);

  {
    MacOSGlassTintObserver::ScopedTintAmountOverrideForTesting outer_override(
        *observer, 0.1f);
    EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.1f);
    EXPECT_EQ(notify_count, 1);

    // Underlying changes do not notify while override is active, though the
    // cached value updates for when the override ends.
    SetTintValue(@0.8f);
    EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.1f);
    EXPECT_EQ(notify_count, 1);

    {
      MacOSGlassTintObserver::ScopedTintAmountOverrideForTesting inner_override(
          *observer, 0.0f);
      EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.0f);
      EXPECT_EQ(notify_count, 2);
    }

    // Exiting a nested override restores the outer override.
    EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.1f);
    EXPECT_EQ(notify_count, 3);

    outer_override.SetTintAmount(0.2f);
    EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.2f);
    EXPECT_EQ(notify_count, 4);
  }

  // Restoring reverts to the latest underlying value and notifies.
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.8f);
  EXPECT_EQ(notify_count, 5);
}

TEST_F(MacOSGlassTintObserverTest, NotifiesOnUISequenceWhenPostedOffThread) {
  WriteTintValue(@0.25f);
  auto observer = CreateObserver();

  scoped_refptr<base::SequencedTaskRunner> ui_task_runner =
      base::SequencedTaskRunner::GetCurrentDefault();
  base::RunLoop run_loop;
  bool notified_on_ui_sequence = false;
  auto subscription =
      observer->RegisterCallback(base::BindLambdaForTesting([&] {
        notified_on_ui_sequence = ui_task_runner->RunsTasksInCurrentSequence();
        run_loop.Quit();
      }));

  WriteTintValue(@0.75f);
  PostDiffusionDidChangeFromBackgroundThread();
  // Task has been posted to the UI sequence and has not run inline yet.
  EXPECT_FALSE(notified_on_ui_sequence);

  run_loop.Run();
  EXPECT_TRUE(notified_on_ui_sequence);
  EXPECT_FLOAT_EQ(observer->GetTintAmount(), 0.75f);
}

TEST_F(MacOSGlassTintObserverTest,
       DropsPendingOffThreadNotificationAfterDestruction) {
  WriteTintValue(@0.25f);
  auto observer = CreateObserver();

  bool notified = false;
  auto subscription = observer->RegisterCallback(
      base::BindLambdaForTesting([&] { notified = true; }));

  WriteTintValue(@0.75f);
  PostDiffusionDidChangeFromBackgroundThread();
  observer.reset();

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(notified);
}

TEST_F(MacOSGlassTintObserverTest, IgnoresNotificationAfterDestruction) {
  WriteTintValue(@0.25f);
  auto observer = CreateObserver();

  bool notified = false;
  auto subscription = observer->RegisterCallback(
      base::BindLambdaForTesting([&] { notified = true; }));

  observer.reset();
  SetTintValue(@0.75f);
  EXPECT_FALSE(notified);
}

}  // namespace
