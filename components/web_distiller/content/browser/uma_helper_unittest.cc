// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/browser/uma_helper.h"

#include <memory>
#include <string>

#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/web_distiller/content/browser/distillability_driver.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace web_distiller {

class UMAHelperTest : public testing::Test {
 public:
  void FastForwardBy(int milliseconds) {
    task_environment_.FastForwardBy(base::Milliseconds(milliseconds));
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(UMAHelperTest, TestTimerBasics) {
  UMAHelper::DistillabilityDriverTimer timer;
  ASSERT_FALSE(timer.HasStarted());
  timer.Start(false);
  ASSERT_TRUE(timer.HasStarted());

  FastForwardBy(100);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 100);
  FastForwardBy(100);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 200);

  // After pausing, the timer should still be running (active), and the
  // value should be unchanged.
  timer.Pause();
  ASSERT_TRUE(timer.HasStarted());
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 200);
  // Paused timer shouldn't increase value when time changes.
  FastForwardBy(100);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 200);

  // Starting the timer again will cause it to move forward again as time
  // changes.
  timer.Start(false);
  ASSERT_TRUE(timer.HasStarted());
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 200);
  FastForwardBy(100);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 300);

  // Pause again, but this time continue with Resume instead of Start. This
  // should have the same effect.
  timer.Pause();
  FastForwardBy(100);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 300);
  timer.Resume();
  FastForwardBy(100);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 400);

  // Calling start or pause multiple times in a row does not break anything.
  timer.Start(false);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 400);
  FastForwardBy(100);
  timer.Start(false);
  timer.Start(false);
  timer.Resume();
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 500);
  timer.Pause();
  timer.Pause();
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 500);

  // Reset the timer.
  timer.Reset();
  ASSERT_FALSE(timer.HasStarted());
}

TEST_F(UMAHelperTest, TestTimerForDistilledPage) {
  UMAHelper::DistillabilityDriverTimer timer;

  timer.Start(true);
  ASSERT_TRUE(timer.HasStarted());
  FastForwardBy(100);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 100);
  timer.Start(true);
  ASSERT_EQ(timer.GetElapsedTime().InMilliseconds(), 100);
}

class UMAHelperWebContentsTest : public content::RenderViewHostTestHarness {
 public:
  UMAHelperWebContentsTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  UMAHelper::DistillabilityDriverTimer& GetTimer(
      content::WebContents* contents) {
    DistillabilityDriver::CreateForWebContents(contents);
    return DistillabilityDriver::FromWebContents(contents)->GetTimer();
  }
};

TEST_F(UMAHelperWebContentsTest, UpdateTimersPausesStartedOldContentsTimer) {
  std::unique_ptr<content::WebContents> old_contents = CreateTestWebContents();
  auto& old_timer = GetTimer(old_contents.get());
  old_timer.Start(/*is_distilled_page=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  UMAHelper::UpdateTimersOnContentsChange(web_contents(), old_contents.get());
  task_environment()->FastForwardBy(base::Milliseconds(200));

  EXPECT_EQ(base::Milliseconds(100), old_timer.GetElapsedTime());
}

TEST_F(UMAHelperWebContentsTest, UpdateTimersHandlesNullOldContents) {
  UMAHelper::UpdateTimersOnContentsChange(web_contents(), nullptr);
  EXPECT_FALSE(GetTimer(web_contents()).HasStarted());
}

TEST_F(UMAHelperWebContentsTest,
       UpdateTimersLeavesUnstartedNewContentsUnstarted) {
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);

  UMAHelper::UpdateTimersOnContentsChange(web_contents(), nullptr);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  auto& timer = GetTimer(web_contents());
  EXPECT_FALSE(timer.HasStarted());
  EXPECT_EQ(base::TimeDelta(), timer.GetElapsedTime());
}

TEST_F(UMAHelperWebContentsTest,
       UpdateTimersPausesStartedNewContentsWhenNotVisible) {
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  auto& timer = GetTimer(web_contents());
  timer.Start(/*is_distilled_page=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  web_contents()->WasHidden();
  UMAHelper::UpdateTimersOnContentsChange(web_contents(), nullptr);
  task_environment()->FastForwardBy(base::Milliseconds(200));

  EXPECT_EQ(base::Milliseconds(100), timer.GetElapsedTime());
}

TEST_F(UMAHelperWebContentsTest,
       UpdateTimersResumesPausedNewContentsWhenVisible) {
  auto& timer = GetTimer(web_contents());
  timer.Start(/*is_distilled_page=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  timer.Pause();
  task_environment()->FastForwardBy(base::Milliseconds(500));
  ASSERT_EQ(base::Milliseconds(100), timer.GetElapsedTime());

  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  UMAHelper::UpdateTimersOnContentsChange(web_contents(), nullptr);
  task_environment()->FastForwardBy(base::Milliseconds(250));

  EXPECT_EQ(base::Milliseconds(350), timer.GetElapsedTime());
}

}  // namespace web_distiller
