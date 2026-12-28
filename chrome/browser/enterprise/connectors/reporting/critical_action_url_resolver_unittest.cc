// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/critical_action_url_resolver.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_connectors {

namespace {

using Resolution = CriticalActionUrlResolution;

constexpr char kLoginUrl[] = "https://example.com/login";
constexpr char kLandingUrl[] = "https://example.com/account";

// A navigation ID for the tests in which it is not compared with a surface.
constexpr int64_t kNavigationId = 7;

// Returns an entry with `actor_task_id`, as the actor logs it.
critical_actions::CriticalActionEntry CreateEntry(
    const std::string& actor_task_id) {
  critical_actions::CriticalActionEntry entry;
  entry.action_type = critical_actions::ActionType::kGooglePasswordManager;
  entry.action_source = critical_actions::ActionSource::kActor;
  entry.actor_task_id = actor_task_id;
  return entry;
}

critical_actions::CriticalActionEntry CreateEntryForTask(
    actor::TaskId task_id) {
  return CreateEntry(base::NumberToString(task_id.value()));
}

}  // namespace

TEST(ClassifyUrlResolutionTest, ClassifiesMatchingNavigationAsResolved) {
  EXPECT_EQ(Resolution::kResolved,
            ClassifyUrlResolution(/*entry_navigation_id=*/7,
                                  /*surface_navigation_id=*/7));
}

TEST(ClassifyUrlResolutionTest, ClassifiesDifferentNavigationAsMismatch) {
  EXPECT_EQ(Resolution::kNavigationMismatch,
            ClassifyUrlResolution(/*entry_navigation_id=*/7,
                                  /*surface_navigation_id=*/8));
}

TEST(ClassifyUrlResolutionTest, ClassifiesMissingNavigationIdAsUnverified) {
  EXPECT_EQ(Resolution::kUnverified,
            ClassifyUrlResolution(/*entry_navigation_id=*/std::nullopt,
                                  /*surface_navigation_id=*/7));
  EXPECT_EQ(Resolution::kUnverified,
            ClassifyUrlResolution(/*entry_navigation_id=*/0,
                                  /*surface_navigation_id=*/7));
  // The navigation ID of a surface on its initial empty document is 0. That
  // does not match an entry without a navigation ID.
  EXPECT_EQ(Resolution::kUnverified,
            ClassifyUrlResolution(/*entry_navigation_id=*/0,
                                  /*surface_navigation_id=*/0));
}

class CriticalActionUrlResolverTest : public testing::Test {
 protected:
  CriticalActionUrlResolverTest() {
    actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
        &profile_, base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<actor::ActorKeyedServiceFake>(
              Profile::FromBrowserContext(context));
        }));
  }

  actor::ActorKeyedServiceFake* actor_service() {
    return static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedService::Get(&profile_));
  }

  // Returns a `WebContents` whose last committed navigation is to `url`.
  std::unique_ptr<content::WebContents> CreateWebContents(const GURL& url) {
    content::WebContents::CreateParams params(&profile_);
    // A task keeps the `WebContents` of its surfaces awake. That must not take
    // a real wake lock in a unit test.
    params.enable_wake_locks = false;
    std::unique_ptr<content::WebContents> web_contents = base::WrapUnique(
        content::WebContentsTester::CreateTestWebContents(params));
    content::WebContentsTester::For(web_contents.get())->NavigateAndCommit(url);
    return web_contents;
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
};

TEST_F(CriticalActionUrlResolverTest, NoTaskIdWhenEntryHasNone) {
  EXPECT_EQ(Resolution::kNoTaskId,
            ResolveCriticalActionPageUrl(actor_service(), CreateEntry(""),
                                         kNavigationId)
                .resolution);
  EXPECT_EQ(Resolution::kNoTaskId,
            ResolveCriticalActionPageUrl(
                actor_service(), CreateEntry("not-a-number"), kNavigationId)
                .resolution);
  // 0 is the null task ID.
  EXPECT_EQ(Resolution::kNoTaskId,
            ResolveCriticalActionPageUrl(actor_service(), CreateEntry("0"),
                                         kNavigationId)
                .resolution);
}

TEST_F(CriticalActionUrlResolverTest, TaskNotFoundWithoutService) {
  EXPECT_EQ(Resolution::kTaskNotFound,
            ResolveCriticalActionPageUrl(/*actor_service=*/nullptr,
                                         CreateEntry("1"), kNavigationId)
                .resolution);
}

TEST_F(CriticalActionUrlResolverTest, TaskNotFoundForUnknownId) {
  const actor::TaskId task_id = actor_service()->CreateTaskForTesting();
  const actor::TaskId unknown_task_id(task_id.value() + 1);
  ASSERT_FALSE(actor_service()->GetTask(unknown_task_id));

  EXPECT_EQ(
      Resolution::kTaskNotFound,
      ResolveCriticalActionPageUrl(
          actor_service(), CreateEntryForTask(unknown_task_id), kNavigationId)
          .resolution);
}

TEST_F(CriticalActionUrlResolverTest, NoSurfaceForTaskWithoutSurface) {
  const actor::TaskId task_id = actor_service()->CreateTaskForTesting();

  EXPECT_EQ(Resolution::kNoSurface,
            ResolveCriticalActionPageUrl(
                actor_service(), CreateEntryForTask(task_id), kNavigationId)
                .resolution);
}

TEST_F(CriticalActionUrlResolverTest, ResolvesUrlOfTaskTab) {
  const actor::TaskId task_id = actor_service()->CreateTaskForTesting();
  std::unique_ptr<content::WebContents> web_contents =
      CreateWebContents(GURL(kLoginUrl));
  actor::TestTabState tab_state(web_contents.get());
  actor::AddTabToTask(tab_state.tab, *actor_service()->GetTask(task_id));
  const int64_t navigation_id =
      web_contents->GetPrimaryMainFrame()->GetNavigationId();
  ASSERT_NE(0, navigation_id);

  const CriticalActionPageUrl page_url = ResolveCriticalActionPageUrl(
      actor_service(), CreateEntryForTask(task_id), navigation_id);

  EXPECT_EQ(Resolution::kResolved, page_url.resolution);
  EXPECT_EQ(GURL(kLoginUrl), page_url.url);
}

// A headless surface is a page without a tab. Its page is found through the
// surface.
TEST_F(CriticalActionUrlResolverTest, ResolvesUrlOfHeadlessSurface) {
  const actor::TaskId task_id = actor_service()->CreateTaskForTesting();
  // The actor service makes the page of a headless surface itself. Unlike the
  // pages of `CreateWebContents()`, it is not a test page and keeps wake locks
  // enabled; a test cannot change that.
  const actor::ScopedHeadlessActorSurface headless =
      actor_service()->CreateHeadlessActorSurface();
  const actor::ActorSurfaceHandle surface_handle =
      headless.actor_surface_handle();
  const actor::ActorSurface* surface = surface_handle.Get();
  ASSERT_TRUE(surface);
  ASSERT_FALSE(surface->IsTab());
  content::WebContents* web_contents = surface->GetWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents,
                                                             GURL(kLoginUrl));
  actor::ActorTask* task = actor_service()->GetTask(task_id);
  task->AddActorSurface(surface_handle, /*stop_task_on_detach=*/true,
                        base::DoNothing());
  ASSERT_EQ(surface_handle, task->GetLastActuatedActorSurface());
  const int64_t navigation_id =
      web_contents->GetPrimaryMainFrame()->GetNavigationId();
  ASSERT_NE(0, navigation_id);

  const CriticalActionPageUrl page_url = ResolveCriticalActionPageUrl(
      actor_service(), CreateEntryForTask(task_id), navigation_id);

  EXPECT_EQ(Resolution::kResolved, page_url.resolution);
  EXPECT_EQ(GURL(kLoginUrl), page_url.url);
}

// After a login the surface usually shows the next page. The URL of that page
// is not the URL of the action, so it is not returned.
TEST_F(CriticalActionUrlResolverTest, ReturnsNoUrlAfterSurfaceNavigated) {
  const actor::TaskId task_id = actor_service()->CreateTaskForTesting();
  std::unique_ptr<content::WebContents> web_contents =
      CreateWebContents(GURL(kLoginUrl));
  const int64_t action_navigation_id =
      web_contents->GetPrimaryMainFrame()->GetNavigationId();
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL(kLandingUrl));
  actor::TestTabState tab_state(web_contents.get());
  actor::AddTabToTask(tab_state.tab, *actor_service()->GetTask(task_id));

  const CriticalActionPageUrl page_url = ResolveCriticalActionPageUrl(
      actor_service(), CreateEntryForTask(task_id), action_navigation_id);

  EXPECT_EQ(Resolution::kNavigationMismatch, page_url.resolution);
  EXPECT_TRUE(page_url.url.is_empty());
}

// Without a navigation ID nothing shows that the surface is still on the page
// of the action, so its URL is not returned.
TEST_F(CriticalActionUrlResolverTest, ReturnsNoUrlWithoutNavigationId) {
  const actor::TaskId task_id = actor_service()->CreateTaskForTesting();
  std::unique_ptr<content::WebContents> web_contents =
      CreateWebContents(GURL(kLoginUrl));
  actor::TestTabState tab_state(web_contents.get());
  actor::AddTabToTask(tab_state.tab, *actor_service()->GetTask(task_id));

  const CriticalActionPageUrl page_url =
      ResolveCriticalActionPageUrl(actor_service(), CreateEntryForTask(task_id),
                                   /*navigation_id=*/std::nullopt);

  EXPECT_EQ(Resolution::kUnverified, page_url.resolution);
  EXPECT_TRUE(page_url.url.is_empty());
}

}  // namespace enterprise_connectors
