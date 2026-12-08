// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webid/federated_identity_auto_reauthn_permission_context.h"

#include "base/test/bind.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/ui/test_support/mock_event_dispatcher.h"
#include "chrome/browser/password_manager/factories/password_manager_settings_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/webid/federated_identity_auto_reauthn_permission_context_factory.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace {

class FederatedIdentityAutoReauthnPermissionContextTest
    : public InProcessBrowserTest {
 public:
  FederatedIdentityAutoReauthnPermissionContextTest() = default;
  FederatedIdentityAutoReauthnPermissionContextTest(
      const FederatedIdentityAutoReauthnPermissionContextTest&) = delete;
  FederatedIdentityAutoReauthnPermissionContextTest& operator=(
      const FederatedIdentityAutoReauthnPermissionContextTest&) = delete;

  ~FederatedIdentityAutoReauthnPermissionContextTest() override = default;
};

// Tests PasswordManagerSettingsService correctly hooks itself as a cyclic
// dependency. Regression test for crbug.com/428112191.
IN_PROC_BROWSER_TEST_F(FederatedIdentityAutoReauthnPermissionContextTest,
                       AutoReauthnSettingEnabledByDefault) {
  // Force PasswordManagerSettingsService instantiation.
  PasswordManagerSettingsServiceFactory::GetForProfile(browser()->GetProfile());

  EXPECT_TRUE(
      FederatedIdentityAutoReauthnPermissionContextFactory::GetForProfile(
          browser()->GetProfile())
          ->IsAutoReauthnSettingEnabled());
}

// Tests that `IsAutoReauthnDisabledByEmbedder()` returns `true` for a tab with
// an attached actor task (including while interrupted or paused), without
// affecting other tabs.
IN_PROC_BROWSER_TEST_F(FederatedIdentityAutoReauthnPermissionContextTest,
                       AutoReauthnBlockedByActor) {
  auto* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), /*index=*/1,
                   /*foreground=*/false);
  content::WebContents* const other_web_contents =
      browser()->tab_strip_model()->GetWebContentsAt(1);
  ASSERT_TRUE(other_web_contents);
  ASSERT_NE(other_web_contents, web_contents);

  // Create actor task and attach it to the current tab.
  auto* actor_service = actor::ActorKeyedService::Get(browser()->GetProfile());
  actor::TaskId task_id = actor_service->CreateTask(
      actor::TestTaskSourceInfo(), actor::NoEnterprisePolicyChecker());

  // Perform an arbitrary action in a tab to put the task into
  // UnderActorControl state and add the tab to the task.
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  CHECK(tab);
  auto click = actor::MakeClickRequest(*tab, gfx::Point(1, 1));
  actor::PerformActionsFuture future;
  actor_service->PerformActions(task_id, ToRequestList(std::move(click)),
                                actor::ActorTaskMetadata(),
                                future.GetCallback());
  EXPECT_TRUE(future.Wait());

  auto* permission_context =
      FederatedIdentityAutoReauthnPermissionContextFactory::GetForProfile(
          browser()->GetProfile());
  EXPECT_TRUE(
      permission_context->IsAutoReauthnDisabledByEmbedder(web_contents));
  EXPECT_FALSE(
      permission_context->IsAutoReauthnDisabledByEmbedder(other_web_contents));

  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  task->Interrupt(/*retain_user_control=*/true);
  EXPECT_FALSE(task->IsUnderActorControl());
  EXPECT_TRUE(
      permission_context->IsAutoReauthnDisabledByEmbedder(web_contents));
  EXPECT_FALSE(
      permission_context->IsAutoReauthnDisabledByEmbedder(other_web_contents));

  task->Pause(/*from_actor=*/false);
  EXPECT_FALSE(task->IsUnderActorControl());
  EXPECT_TRUE(
      permission_context->IsAutoReauthnDisabledByEmbedder(web_contents));
  EXPECT_FALSE(
      permission_context->IsAutoReauthnDisabledByEmbedder(other_web_contents));

  actor_service->StopTask(task_id,
                          actor::ActorTask::StoppedReason::kTaskComplete);
  EXPECT_FALSE(
      permission_context->IsAutoReauthnDisabledByEmbedder(web_contents));
  EXPECT_FALSE(
      permission_context->IsAutoReauthnDisabledByEmbedder(other_web_contents));
}

}  // namespace
