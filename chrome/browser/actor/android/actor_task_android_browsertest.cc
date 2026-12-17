// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/android/actor_task_android.h"

#include "base/android/android_info.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/actor/core/task_source_info.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {

class ActorTaskAndroidBrowserTest : public PlatformBrowserTest {
 public:
  ActorTaskAndroidBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlic, features::kGlicActor,
                              features::kGlicActorPolicyControlExemption},
        /*disabled_features=*/{features::kGlicWarming});
  }

  void SetUpOnMainThread() override {
    // TODO(crbug.com/517620369): Decouple test from Glic eligibility criteria.
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "Actor requires Android S+ to run";
    }
    PlatformBrowserTest::SetUpOnMainThread();
  }

 protected:
  tabs::TabInterface* active_tab() {
    return chrome_test_utils::GetActiveTab(this);
  }

  ActorKeyedService* actor_keyed_service() {
    return ActorKeyedService::Get(chrome_test_utils::GetProfile(this));
  }

  glic::GlicKeyedService* glic_keyed_service() {
    return glic::GlicKeyedService::Get(chrome_test_utils::GetProfile(this));
  }

 private:
  glic::GlicTestEnvironment glic_test_env_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskAndroidBrowserTest,
                       GetGlicPinnedTabs_NoGlicInstance_ReturnsEmpty) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator),
      NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);

  ActorTaskAndroid* task_android = ActorTaskAndroid::GetForTask(task);
  ASSERT_TRUE(task_android);
  EXPECT_TRUE(task_android->GetGlicPinnedTabs().empty());
}

IN_PROC_BROWSER_TEST_F(ActorTaskAndroidBrowserTest,
                       GetGlicPinnedTabs_ReturnsPinnedTabIds) {
  glic::GlicInvokeOptions options(
      glic::Target(*active_tab(), glic::ConversationId("conv-123")),
      glic::mojom::InvocationSource::kOsButton);
  options.fre_completion_wait_mode = glic::FreCompletionWaitMode::kNever;
  base::WeakPtr<glic::GlicInstance> instance =
      glic_keyed_service()->Invoke(std::move(options)).instance();
  ASSERT_TRUE(instance);
  glic::GlicSharingManager* sharing_manager = instance->GetSharingManager();
  ASSERT_TRUE(sharing_manager);
  sharing_manager->UnpinTabs({active_tab()->GetHandle()},
                             glic::GlicUnpinTrigger::kUnknown);
  ASSERT_TRUE(sharing_manager->GetPinnedTabs().empty());

  ASSERT_TRUE(sharing_manager->PinTabs({active_tab()->GetHandle()},
                                       glic::GlicPinTrigger::kTabPicker));

  TaskId task_id = actor_keyed_service()->CreateTask(
      TaskSourceInfo(
          TaskSourceInfo::Client::kGlic,
          TaskSourceInfo::Conversation{
              TaskSourceInfo::Conversation::Provider::kGemini, "conv-123"}),
      NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);

  ActorTaskAndroid* task_android = ActorTaskAndroid::GetForTask(task);
  ASSERT_TRUE(task_android);
  TabAndroid* tab_android = TabAndroid::FromTabInterface(active_tab());
  ASSERT_TRUE(tab_android);
  EXPECT_THAT(task_android->GetGlicPinnedTabs(),
              testing::ElementsAre(tab_android->GetAndroidId()));

  ASSERT_TRUE(sharing_manager->UnpinTabs({active_tab()->GetHandle()},
                                         glic::GlicUnpinTrigger::kTabPicker));
  EXPECT_TRUE(task_android->GetGlicPinnedTabs().empty());
}

IN_PROC_BROWSER_TEST_F(ActorTaskAndroidBrowserTest, HasHeadlessSurface) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);

  ActorTaskAndroid* task_android = ActorTaskAndroid::GetForTask(task);
  ASSERT_TRUE(task_android);
  EXPECT_FALSE(task_android->HasHeadlessSurface());

  AddTabToTask(*active_tab(), *task);
  EXPECT_FALSE(task_android->HasHeadlessSurface());

  ScopedHeadlessActorSurface headless =
      actor_keyed_service()->CreateHeadlessActorSurface();
  task->AddActorSurface(headless.actor_surface_handle(),
                        /*stop_task_on_detach=*/true, base::DoNothing());
  EXPECT_TRUE(task_android->HasHeadlessSurface());

  task->RemoveActorSurface(headless.actor_surface_handle());
  EXPECT_FALSE(task_android->HasHeadlessSurface());
}

}  // namespace actor
