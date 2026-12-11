// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offscreen_rendering/android/offscreen_frame_rate_throttler.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_features.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace offscreen_rendering {

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

struct ThrottleUpdate {
  std::set<content::GlobalRenderFrameHostId> frames;
  base::TimeDelta interval;
};

// Initializes feature flags and site isolation before `BrowserTaskEnvironment`
// spawns threads, and tears them down after `BrowserTaskEnvironment` stops.
struct ScopedTestConfig {
  ScopedTestConfig() = default;
  ScopedTestConfig(std::optional<std::string> interval_param,
                   bool isolate_all_sites) {
    if (isolate_all_sites) {
      content::IsolateAllSitesForTesting(
          scoped_command_line.GetProcessCommandLine());
    }
    if (interval_param.has_value()) {
      scoped_feature_list.InitAndEnableFeatureWithParameters(
          actor::kActorThrottleOffscreenFrameRate,
          {{actor::kActorOffscreenFrameInterval.name, *interval_param}});
    } else {
      scoped_feature_list.InitAndEnableFeature(
          actor::kActorThrottleOffscreenFrameRate);
    }
  }

  base::test::ScopedCommandLine scoped_command_line;
  base::test::ScopedFeatureList scoped_feature_list;
};

class OffscreenFrameRateThrottlerTestBase : public testing::Test {
 public:
  OffscreenFrameRateThrottlerTestBase() = default;

  void SetUp() override {
    profile_ = TestingProfile::Builder().Build();
    throttler_ = OffscreenFrameRateThrottler::CreateForTesting(
        base::BindRepeating(&OffscreenFrameRateThrottlerTestBase::OnUpdate,
                            base::Unretained(this)));
  }

  void TearDown() override { throttler_.reset(); }

  std::unique_ptr<content::WebContents> CreateTestWebContents() {
    auto web_contents = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    content::WebContentsTester::For(web_contents.get())
        ->NavigateAndCommit(GURL("https://example.com"));
    return web_contents;
  }

  OffscreenFrameRateThrottler* throttler() { return throttler_.get(); }
  const std::vector<ThrottleUpdate>& updates() const { return updates_; }

 protected:
  OffscreenFrameRateThrottlerTestBase(std::optional<std::string> interval_param,
                                      bool isolate_all_sites)
      : test_config_(std::move(interval_param), isolate_all_sites) {}

  void OnUpdate(const std::set<content::GlobalRenderFrameHostId>& frames,
                base::TimeDelta interval) {
    updates_.push_back({frames, interval});
  }

  ScopedTestConfig test_config_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::vector<ThrottleUpdate> updates_;
  std::unique_ptr<OffscreenFrameRateThrottler> throttler_;
};

class OffscreenFrameRateThrottlerZeroIntervalTest
    : public OffscreenFrameRateThrottlerTestBase {
 public:
  OffscreenFrameRateThrottlerZeroIntervalTest()
      : OffscreenFrameRateThrottlerTestBase(/*interval_param=*/"0ms",
                                            /*isolate_all_sites=*/false) {}
};

class OffscreenFrameRateThrottlerTest
    : public OffscreenFrameRateThrottlerTestBase {
 public:
  OffscreenFrameRateThrottlerTest()
      : OffscreenFrameRateThrottlerTestBase(/*interval_param=*/std::nullopt,
                                            /*isolate_all_sites=*/true) {}
};

TEST_F(OffscreenFrameRateThrottlerTestBase, DisabledByDefault) {
  EXPECT_FALSE(
      base::FeatureList::IsEnabled(actor::kActorThrottleOffscreenFrameRate));

  auto web_contents = CreateTestWebContents();
  throttler()->SetThrottled(web_contents.get(), /*should_throttle=*/true);
  EXPECT_FALSE(throttler()->IsThrottledForTesting(web_contents.get()));
  EXPECT_THAT(throttler()->throttled_frames_for_testing(), IsEmpty());
  EXPECT_THAT(updates(), IsEmpty());
}

TEST_F(OffscreenFrameRateThrottlerZeroIntervalTest,
       NonPositiveFrameIntervalDisablesThrottling) {
  auto web_contents = CreateTestWebContents();
  throttler()->SetThrottled(web_contents.get(), /*should_throttle=*/true);
  EXPECT_FALSE(throttler()->IsThrottledForTesting(web_contents.get()));
  EXPECT_THAT(throttler()->throttled_frames_for_testing(), IsEmpty());
  EXPECT_THAT(updates(), IsEmpty());
}

TEST_F(OffscreenFrameRateThrottlerTest, StartIdempotentDuplicateAndStop) {
  EXPECT_FALSE(throttler()->IsThrottledForTesting(nullptr));

  auto web_contents = CreateTestWebContents();
  const content::GlobalRenderFrameHostId frame_id =
      web_contents->GetPrimaryMainFrame()->GetGlobalId();

  throttler()->SetThrottled(web_contents.get(), /*should_throttle=*/true);
  throttler()->SetThrottled(web_contents.get(), /*should_throttle=*/true);
  EXPECT_TRUE(throttler()->IsThrottledForTesting(web_contents.get()));
  EXPECT_THAT(throttler()->throttled_frames_for_testing(),
              ElementsAre(frame_id));
  ASSERT_EQ(updates().size(), 1u);
  EXPECT_THAT(updates().back().frames, ElementsAre(frame_id));
  EXPECT_EQ(updates().back().interval,
            actor::kActorOffscreenFrameInterval.Get());

  throttler()->SetThrottled(web_contents.get(), /*should_throttle=*/false);
  throttler()->SetThrottled(web_contents.get(), /*should_throttle=*/false);
  EXPECT_FALSE(throttler()->IsThrottledForTesting(web_contents.get()));
  EXPECT_THAT(throttler()->throttled_frames_for_testing(), IsEmpty());
  ASSERT_EQ(updates().size(), 2u);
  EXPECT_THAT(updates().back().frames, IsEmpty());
  EXPECT_EQ(updates().back().interval, base::TimeDelta());
}

TEST_F(OffscreenFrameRateThrottlerTest,
       MultipleWebContentsOptOutAndThrottlerDestruction) {
  auto web_contents_a = CreateTestWebContents();
  auto web_contents_b = CreateTestWebContents();
  auto unthrottled_contents = CreateTestWebContents();
  const content::GlobalRenderFrameHostId frame_id_a =
      web_contents_a->GetPrimaryMainFrame()->GetGlobalId();
  const content::GlobalRenderFrameHostId frame_id_b =
      web_contents_b->GetPrimaryMainFrame()->GetGlobalId();

  throttler()->SetThrottled(web_contents_a.get(), /*should_throttle=*/true);
  throttler()->SetThrottled(web_contents_b.get(), /*should_throttle=*/true);
  throttler()->SetThrottled(unthrottled_contents.get(),
                            /*should_throttle=*/false);
  EXPECT_FALSE(throttler()->IsThrottledForTesting(unthrottled_contents.get()));
  EXPECT_THAT(throttler()->throttled_frames_for_testing(),
              UnorderedElementsAre(frame_id_a, frame_id_b));
  ASSERT_EQ(updates().size(), 2u);
  EXPECT_THAT(updates().back().frames,
              UnorderedElementsAre(frame_id_a, frame_id_b));
  EXPECT_EQ(updates().back().interval,
            actor::kActorOffscreenFrameInterval.Get());

  // Unthrottling A leaves B throttled.
  throttler()->SetThrottled(web_contents_a.get(), /*should_throttle=*/false);
  EXPECT_FALSE(throttler()->IsThrottledForTesting(web_contents_a.get()));
  EXPECT_TRUE(throttler()->IsThrottledForTesting(web_contents_b.get()));
  EXPECT_THAT(throttler()->throttled_frames_for_testing(),
              ElementsAre(frame_id_b));
  ASSERT_EQ(updates().size(), 3u);
  EXPECT_THAT(updates().back().frames, ElementsAre(frame_id_b));
  EXPECT_EQ(updates().back().interval,
            actor::kActorOffscreenFrameInterval.Get());

  // Destroying the throttler clears throttling and stops observing remaining
  // tracked WebContents so subsequent navigations and teardown are safe.
  throttler_.reset();
  ASSERT_EQ(updates().size(), 4u);
  EXPECT_THAT(updates().back().frames, IsEmpty());
  EXPECT_EQ(updates().back().interval, base::TimeDelta());

  content::WebContentsTester::For(web_contents_b.get())
      ->NavigateAndCommit(GURL("https://after-destroy.example.com"));
  web_contents_b.reset();
  EXPECT_EQ(updates().size(), 4u);
}

TEST_F(OffscreenFrameRateThrottlerTest,
       CrossOriginNavigationUpdatesThrottledFrameHostId) {
  auto web_contents = CreateTestWebContents();
  throttler()->SetThrottled(web_contents.get(), /*should_throttle=*/true);
  EXPECT_TRUE(throttler()->IsThrottledForTesting(web_contents.get()));

  const content::GlobalRenderFrameHostId initial_rfh_id =
      web_contents->GetPrimaryMainFrame()->GetGlobalId();
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://other-site.test"));
  const content::GlobalRenderFrameHostId new_rfh_id =
      web_contents->GetPrimaryMainFrame()->GetGlobalId();
  ASSERT_NE(new_rfh_id, initial_rfh_id);
  EXPECT_TRUE(throttler()->IsThrottledForTesting(web_contents.get()));
  EXPECT_THAT(throttler()->throttled_frames_for_testing(),
              ElementsAre(new_rfh_id));
  ASSERT_FALSE(updates().empty());
  EXPECT_THAT(updates().back().frames, ElementsAre(new_rfh_id));
  EXPECT_EQ(updates().back().interval,
            actor::kActorOffscreenFrameInterval.Get());
}

TEST_F(OffscreenFrameRateThrottlerTest,
       RenderFrameCreatedForcesReapplicationForPrimaryMainFrame) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), nullptr);
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  const content::GlobalRenderFrameHostId frame_id = main_frame->GetGlobalId();

  throttler()->SetThrottled(web_contents.get(), /*should_throttle=*/true);
  ASSERT_EQ(updates().size(), 1u);
  EXPECT_THAT(updates().back().frames, ElementsAre(frame_id));
  EXPECT_EQ(updates().back().interval,
            actor::kActorOffscreenFrameInterval.Get());

  // Initializing the render frame fires RenderFrameCreated for the same
  // GlobalRenderFrameHostId and must force re-application.
  content::RenderFrameHostTester::For(main_frame)
      ->InitializeRenderFrameIfNeeded();
  ASSERT_EQ(web_contents->GetPrimaryMainFrame()->GetGlobalId(), frame_id);
  ASSERT_EQ(updates().size(), 2u);
  EXPECT_THAT(updates().back().frames, ElementsAre(frame_id));
  EXPECT_EQ(updates().back().interval,
            actor::kActorOffscreenFrameInterval.Get());

  // Creating a subframe should not trigger a redundant update.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_frame)->AppendChild("subframe");
  content::RenderFrameHostTester::For(subframe)
      ->InitializeRenderFrameIfNeeded();
  EXPECT_EQ(updates().size(), 2u);
}

TEST_F(OffscreenFrameRateThrottlerTest,
       WebContentsDestroyedWhileTrackedCleansUpSafely) {
  auto web_contents_a = CreateTestWebContents();
  auto web_contents_b = CreateTestWebContents();
  const content::GlobalRenderFrameHostId frame_id_b =
      web_contents_b->GetPrimaryMainFrame()->GetGlobalId();
  throttler()->SetThrottled(web_contents_a.get(), /*should_throttle=*/true);
  throttler()->SetThrottled(web_contents_b.get(), /*should_throttle=*/true);
  const size_t updates_before_destroy = updates().size();

  web_contents_a.reset();
  EXPECT_TRUE(throttler()->IsThrottledForTesting(web_contents_b.get()));
  EXPECT_THAT(throttler()->throttled_frames_for_testing(),
              ElementsAre(frame_id_b));
  ASSERT_EQ(updates().size(), updates_before_destroy + 1);
  EXPECT_THAT(updates().back().frames, ElementsAre(frame_id_b));
  EXPECT_EQ(updates().back().interval,
            actor::kActorOffscreenFrameInterval.Get());

  web_contents_b.reset();
  EXPECT_THAT(throttler()->throttled_frames_for_testing(), IsEmpty());
  ASSERT_EQ(updates().size(), updates_before_destroy + 2);
  EXPECT_THAT(updates().back().frames, IsEmpty());
  EXPECT_EQ(updates().back().interval, base::TimeDelta());
}

}  // namespace

}  // namespace offscreen_rendering
