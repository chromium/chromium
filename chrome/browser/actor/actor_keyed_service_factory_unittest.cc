// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_keyed_service_factory.h"

#include <algorithm>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/task_ui/buildflags.h"
#include "chrome/browser/browser_actuator/browser_actuator_log_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/dependency_graph.h"
#include "components/keyed_service/core/dependency_node.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_ACTOR_TASK_UI_FAKE_SCENARIO)
#include "base/scoped_observation.h"
#include "base/test/scoped_command_line.h"
#include "base/time/time.h"
#include "chrome/browser/actor/task_ui/test/fake_scripted_actor_task_ui_model.h"  // nogncheck
#endif

namespace actor {
namespace {

class ActorKeyedServiceFactoryTest : public testing::Test {
 protected:
  ActorKeyedServiceFactoryTest() : feature_list_(features::kGlicActor) {}

  // Declared before `task_environment_` so feature state is initialized before
  // thread-pool workers start.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(ActorKeyedServiceFactoryTest, NoSwitchInstallsDefaultTaskUiModel) {
  TestingProfile profile;

  ActorKeyedService* service =
      ActorKeyedServiceFactory::GetActorKeyedService(&profile);
  ASSERT_NE(service, nullptr);
  ASSERT_NE(service->GetActorTaskUiModel(), nullptr);
  EXPECT_TRUE(service->GetActorTaskUiModel()->GetTasks().empty());
}

TEST_F(ActorKeyedServiceFactoryTest, ShutsDownBeforeBrowserActuatorLogService) {
  auto* actor_factory = ActorKeyedServiceFactory::GetInstance();
  auto* log_factory =
      browser_actuator::BrowserActuatorLogServiceFactory::GetInstance();

  DependencyGraph& graph = BrowserContextDependencyManager::GetInstance()
                               ->GetDependencyGraphForTesting();
  std::vector<raw_ptr<DependencyNode, DanglingUntriaged>> destruction_order;
  ASSERT_TRUE(graph.GetDestructionOrder(&destruction_order));
  auto actor_it = std::ranges::find(destruction_order, actor_factory);
  auto log_it = std::ranges::find(destruction_order, log_factory);
  ASSERT_NE(actor_it, destruction_order.end());
  ASSERT_NE(log_it, destruction_order.end());
  EXPECT_LT(actor_it, log_it);
}

#if BUILDFLAG(ENABLE_ACTOR_TASK_UI_FAKE_SCENARIO)

class NoOpObserver : public ActorTaskUiModel::Observer {};

class ActorKeyedServiceFactoryDisabledTest : public testing::Test {
 protected:
  ActorKeyedServiceFactoryDisabledTest() {
    feature_list_.InitAndDisableFeature(features::kGlicActor);
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(ActorKeyedServiceFactoryTest,
       ValidScenarioSwitchInstallsDeferredScriptedModel) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      kActorTaskUiFakeScenarioSwitch, "success");
  TestingProfile profile;

  ActorKeyedService* service =
      ActorKeyedServiceFactory::GetActorKeyedService(&profile);
  ASSERT_NE(service, nullptr);
  ActorTaskUiModel* model = service->GetActorTaskUiModel();
  ASSERT_NE(model, nullptr);

  // Playback waits until the first observer attaches so short scenarios do not
  // finish before a UI surface opens.
  task_environment_.FastForwardBy(base::Seconds(30));
  EXPECT_TRUE(model->GetTasks().empty());

  NoOpObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(model);

  // `AddObserver()` posts playback instead of firing synchronously.
  EXPECT_TRUE(model->GetTasks().empty());

  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model->GetTasks().size(), 1u);
  EXPECT_EQ(model->GetTasks()[0].lifecycle,
            ActorTaskUiModel::Lifecycle::kStarting);

  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_EQ(model->GetTasks().size(), 1u);
  EXPECT_EQ(model->GetTasks()[0].lifecycle,
            ActorTaskUiModel::Lifecycle::kSucceeded);
}

TEST_F(ActorKeyedServiceFactoryTest,
       UnknownScenarioSwitchKeepsDefaultTaskUiModel) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      kActorTaskUiFakeScenarioSwitch, "does-not-exist");
  TestingProfile profile;

  ActorKeyedService* service =
      ActorKeyedServiceFactory::GetActorKeyedService(&profile);
  ASSERT_NE(service, nullptr);
  ASSERT_NE(service->GetActorTaskUiModel(), nullptr);
  EXPECT_TRUE(service->GetActorTaskUiModel()->GetTasks().empty());
}

TEST_F(ActorKeyedServiceFactoryDisabledTest,
       FeatureDisabledReturnsNullService) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      kActorTaskUiFakeScenarioSwitch, "success");
  TestingProfile profile;

  EXPECT_EQ(ActorKeyedServiceFactory::GetActorKeyedService(&profile), nullptr);
}

#endif  // BUILDFLAG(ENABLE_ACTOR_TASK_UI_FAKE_SCENARIO)

}  // namespace
}  // namespace actor
