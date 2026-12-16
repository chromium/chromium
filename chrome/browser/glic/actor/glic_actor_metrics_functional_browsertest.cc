// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/actor/glic_actor_metrics.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/actor/new_glic_actor_functional_browsertest.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/policy_constants.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace glic::actor {
namespace {
using ::actor::ActorObservationOutcome;
using ::actor::ActorTabObservationResult;
using ::actor::ScopedMockTabObservationResult;
using ::optimization_guide::proto::Actions;
using ::optimization_guide::proto::ClickAction;
using ::optimization_guide::proto::TabObservation;
using ::page_content_annotations::FetchPageContextResult;

class GlicActorMetricsFunctionalBrowserTest
    : public GlicActorTestClientFunctionalBrowserTestBase {
 public:
  GlicActorMetricsFunctionalBrowserTest() = default;
  ~GlicActorMetricsFunctionalBrowserTest() override = default;
};

IN_PROC_BROWSER_TEST_F(GlicActorMetricsFunctionalBrowserTest,
                       LogsActorTaskCreatedOnCreateTask) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  EXPECT_NE(task_id, TaskId());

  histogram_tester.ExpectUniqueSample("Actor.Task.Created", true, 1);
  histogram_tester.ExpectUniqueSample("Actor.Task.CreateFailedReason", 0, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorMetricsFunctionalBrowserTest,
                       LogsTaskIdMatchesCurrentOnMatchingTaskId) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  EXPECT_NE(task_id, TaskId());

  EXPECT_THAT(CancelActions(task_id),
              base::test::ValueIs(glic::mojom::CancelActionsResult::kSuccess));

  histogram_tester.ExpectUniqueSample("Glic.Actor.TaskIdMatchesCurrent", true,
                                      1);
  histogram_tester.ExpectTotalCount("Glic.Actor.TaskIdMismatch.Method", 0);
  histogram_tester.ExpectTotalCount("Glic.Actor.TaskIdMismatch.Reason", 0);

  StopActorTask(task_id, glic::mojom::ActorTaskStopReason::kTaskComplete);
}

IN_PROC_BROWSER_TEST_F(GlicActorMetricsFunctionalBrowserTest,
                       LogsTaskIdMismatchOnNullProvidedTaskId) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  EXPECT_NE(task_id, TaskId());

  EXPECT_THAT(
      CancelActions(TaskId(0)),
      base::test::ValueIs(glic::mojom::CancelActionsResult::kTaskNotFound));

  histogram_tester.ExpectUniqueSample("Glic.Actor.TaskIdMatchesCurrent", false,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Actor.TaskIdMismatch.Method",
      GlicActorTaskIdMismatchMethod::kCancelActions, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Actor.TaskIdMismatch.Reason",
      GlicActorTaskIdMismatchReason::kProvidedTaskIdNull, 1);

  StopActorTask(task_id, glic::mojom::ActorTaskStopReason::kTaskComplete);
}

IN_PROC_BROWSER_TEST_F(GlicActorMetricsFunctionalBrowserTest,
                       LogsTaskIdMismatchOnBothNull) {
  base::HistogramTester histogram_tester;

  EXPECT_THAT(
      CancelActions(TaskId(0)),
      base::test::ValueIs(glic::mojom::CancelActionsResult::kTaskNotFound));

  histogram_tester.ExpectUniqueSample("Glic.Actor.TaskIdMatchesCurrent", false,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Actor.TaskIdMismatch.Method",
      GlicActorTaskIdMismatchMethod::kCancelActions, 1);
  histogram_tester.ExpectUniqueSample("Glic.Actor.TaskIdMismatch.Reason",
                                      GlicActorTaskIdMismatchReason::kBothNull,
                                      1);
}

IN_PROC_BROWSER_TEST_F(GlicActorMetricsFunctionalBrowserTest,
                       LogsTaskIdMismatchOnDifferentTaskId) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  EXPECT_NE(task_id, TaskId());

  TaskId foreign_task_id(task_id.value() + 999);
  EXPECT_THAT(
      CancelActions(foreign_task_id),
      base::test::ValueIs(glic::mojom::CancelActionsResult::kTaskNotFound));

  histogram_tester.ExpectUniqueSample("Glic.Actor.TaskIdMatchesCurrent", false,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Actor.TaskIdMismatch.Method",
      GlicActorTaskIdMismatchMethod::kCancelActions, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Actor.TaskIdMismatch.Reason",
      GlicActorTaskIdMismatchReason::kTaskIdMismatch, 1);

  StopActorTask(task_id, glic::mojom::ActorTaskStopReason::kTaskComplete);
}

IN_PROC_BROWSER_TEST_F(GlicActorMetricsFunctionalBrowserTest,
                       LogsTaskIdMismatchOnNoCurrentTask) {
  base::HistogramTester histogram_tester;

  TaskId non_null_task_id(12345);
  EXPECT_THAT(
      CancelActions(non_null_task_id),
      base::test::ValueIs(glic::mojom::CancelActionsResult::kTaskNotFound));

  histogram_tester.ExpectUniqueSample("Glic.Actor.TaskIdMatchesCurrent", false,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Actor.TaskIdMismatch.Method",
      GlicActorTaskIdMismatchMethod::kCancelActions, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Actor.TaskIdMismatch.Reason",
      GlicActorTaskIdMismatchReason::kNoCurrentTask, 1);
}

class GlicActorMetricsFunctionalBrowserTestWithoutPolicyExemption
    : public GlicActorMetricsFunctionalBrowserTest {
 public:
  GlicActorMetricsFunctionalBrowserTestWithoutPolicyExemption() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicActor},
        /*disabled_features=*/{::features::kGlicActorPolicyControlExemption});
  }
  ~GlicActorMetricsFunctionalBrowserTestWithoutPolicyExemption() override =
      default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicActorMetricsFunctionalBrowserTestWithoutPolicyExemption,
    LogsActorTaskFailedOnCreateTask) {
  base::HistogramTester histogram_tester;

  base::expected<TaskId, std::string> result = CreateTask();
  EXPECT_FALSE(result.has_value());

  histogram_tester.ExpectUniqueSample("Actor.Task.Created", false, 1);
  histogram_tester.ExpectTotalCount("Actor.Task.CreateFailedReason", 1);
}

class GlicActorMetricsFunctionalBrowserTestWithDisabledPolicy
    : public GlicActorMetricsFunctionalBrowserTestWithoutPolicyExemption {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    glic_test_environment().SetForceSigninAndModelExecutionCapability(true);
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
    policy::ManagementServiceFactory::GetForPlatform()
        ->SetManagementAuthoritiesForTesting(
            policy::EnterpriseManagementAuthority::CLOUD);
    GlicActorMetricsFunctionalBrowserTestWithoutPolicyExemption::
        SetUpInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    policy::ManagementServiceFactory::GetForProfile(GetProfile())
        ->SetManagementAuthoritiesForTesting(
            policy::EnterpriseManagementAuthority::CLOUD);
    GlicActorMetricsFunctionalBrowserTestWithoutPolicyExemption::
        SetUpOnMainThread();
    policy::PolicyMap policies;
    // Set GeminiActOnWebSettings to Disabled (1)
    policies.Set(policy::key::kGeminiActOnWebSettings,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_ENTERPRISE_DEFAULT, base::Value(1),
                 nullptr);
    policy_provider_.UpdateChromePolicy(policies);

    GlicTestEnvironment::GetService(GetProfile())
        ->SetModelExecutionCapability(true);
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

IN_PROC_BROWSER_TEST_F(GlicActorMetricsFunctionalBrowserTestWithDisabledPolicy,
                       LogsActorTaskFailedOnCreateTaskPolicyDisabled) {
  base::HistogramTester histogram_tester;

  base::expected<TaskId, std::string> result = CreateTask();
  EXPECT_FALSE(result.has_value());

  histogram_tester.ExpectUniqueSample("Actor.Task.Created", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Actor.Task.CreateFailedReason",
      GlicActorPolicyChecker::CannotActReason::kDisabledByPolicy, 1);
}

class GlicActorPageContextMetricsFunctionalBrowserTest
    : public GlicActorTestClientFunctionalBrowserTestBase {
 public:
  GlicActorPageContextMetricsFunctionalBrowserTest() = default;
  ~GlicActorPageContextMetricsFunctionalBrowserTest() override = default;

  using ResultCallback =
      base::RepeatingCallback<void(size_t /*fetch_num*/,
                                   TabObservation*,
                                   const FetchPageContextResult&)>;
  void RunTestWithPageContextResult(ResultCallback result_callback) {
    ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
    ASSERT_NE(task_id, TaskId());

    // Perform an arbitrary action.
    Actions action =
        ::actor::MakeClick(active_tab()->GetHandle(), gfx::Point(1, 1),
                           ClickAction::LEFT, ClickAction::SINGLE, task_id);

    // Each test case provides its own faked/mocked result for the
    // TabObservation.
    ScopedMockTabObservationResult mock_result(base::BindLambdaForTesting(
        [&, this](TabObservation* observation,
                  const FetchPageContextResult& fetch_result) {
          ++num_fetches_;
          result_callback.Run(num_fetches_, observation, fetch_result);
        }));

    auto result = PerformActions(action);

    ASSERT_TRUE(result.has_value());
  }

  void SuccessfulObservation(TabObservation* observation) {
    observation->set_result(TabObservation::TAB_OBSERVATION_OK);
    observation->set_annotated_page_content_result(
        TabObservation::ANNOTATED_PAGE_CONTENT_OK);
    observation->set_screenshot_result(TabObservation::SCREENSHOT_OK);
  }

  size_t num_fetches() const { return num_fetches_; }

 private:
  size_t num_fetches_ = 0;
};

IN_PROC_BROWSER_TEST_F(GlicActorPageContextMetricsFunctionalBrowserTest,
                       ObservationOutcomeMetrics_Success) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        SuccessfulObservation(observation);
      }));

  ASSERT_EQ(num_fetches(), 1ul);

  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextObservationOutcome,
      ActorObservationOutcome::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorPageContextMetricsFunctionalBrowserTest,
                       ObservationOutcomeMetrics_SuccessAfterRetry) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        if (fetch_num == 1) {
          observation->set_result(TabObservation::TAB_OBSERVATION_FETCH_ERROR);
          observation->set_annotated_page_content_result(
              TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
        } else {
          SuccessfulObservation(observation);
        }
      }));

  ASSERT_EQ(num_fetches(), 2ul);

  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextObservationOutcome,
      ActorObservationOutcome::kSuccessAfterRetry, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorPageContextMetricsFunctionalBrowserTest,
                       ObservationOutcomeMetrics_Failure) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        observation->set_result(TabObservation::TAB_OBSERVATION_FETCH_ERROR);
        observation->set_annotated_page_content_result(
            TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
      }));

  ASSERT_EQ(num_fetches(), 2ul);

  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextObservationOutcome,
      ActorObservationOutcome::kFailureAfterRetry, 1);
}

IN_PROC_BROWSER_TEST_F(
    GlicActorPageContextMetricsFunctionalBrowserTest,
    ObservationOutcomeMetrics_PageContextNotEligibleFailure) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        observation->set_result(
            TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
      }));

  ASSERT_EQ(num_fetches(), 1ul);

  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextObservationOutcome,
      ActorObservationOutcome::kFailure, 1);
  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextTabObservationResult,
      ActorTabObservationResult::kPageContextNotEligible, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorPageContextMetricsFunctionalBrowserTest,
                       TabObservationResult_Success) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        SuccessfulObservation(observation);
      }));

  ASSERT_EQ(num_fetches(), 1ul);

  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextTabObservationResult,
      ActorTabObservationResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorPageContextMetricsFunctionalBrowserTest,
                       TabObservationResult_APCFailure) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        if (fetch_num == 1) {
          observation->set_result(TabObservation::TAB_OBSERVATION_FETCH_ERROR);
          observation->set_annotated_page_content_result(
              TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
          observation->set_screenshot_result(TabObservation::SCREENSHOT_OK);
        } else {
          SuccessfulObservation(observation);
        }
      }));

  ASSERT_EQ(num_fetches(), 2ul);

  // Ensure we record the final outcome (success).
  histogram_tester.ExpectTotalCount(
      ::actor::kActorPageContextTabObservationResult, 1);
  histogram_tester.ExpectBucketCount(
      ::actor::kActorPageContextTabObservationResult,
      ActorTabObservationResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorPageContextMetricsFunctionalBrowserTest,
                       TabObservationResult_RepeatedAPCFailure) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        observation->set_result(TabObservation::TAB_OBSERVATION_FETCH_ERROR);
        observation->set_annotated_page_content_result(
            TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
        observation->set_screenshot_result(TabObservation::SCREENSHOT_OK);
      }));

  ASSERT_EQ(num_fetches(), 2ul);

  // The final outcome is recorded.
  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextTabObservationResult,
      ActorTabObservationResult::kApcError, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorPageContextMetricsFunctionalBrowserTest,
                       TabObservationResult_APCAndScreenshotFailure) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        observation->set_result(TabObservation::TAB_OBSERVATION_FETCH_ERROR);
        observation->set_annotated_page_content_result(
            TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
        observation->set_screenshot_result(TabObservation::SCREENSHOT_ERROR);
      }));

  ASSERT_EQ(num_fetches(), 2ul);

  // Since both APC and screenshot had failures ensure the combined bucket is
  // used.
  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextTabObservationResult,
      ActorTabObservationResult::kApcAndScreenshotNotOk, 1);
}

IN_PROC_BROWSER_TEST_F(GlicActorPageContextMetricsFunctionalBrowserTest,
                       TabObservationResult_MultipleFailures) {
  base::HistogramTester histogram_tester;

  RunTestWithPageContextResult(base::BindLambdaForTesting(
      [&](size_t fetch_num, TabObservation* observation,
          const FetchPageContextResult&) {
        if (fetch_num == 1) {
          observation->set_result(TabObservation::TAB_OBSERVATION_FETCH_ERROR);
          observation->set_annotated_page_content_result(
              TabObservation::ANNOTATED_PAGE_CONTENT_TIMEOUT);
          observation->set_screenshot_result(TabObservation::SCREENSHOT_OK);
        } else {
          observation->set_result(
              TabObservation::TAB_OBSERVATION_WEB_CONTENTS_CHANGED);
        }
      }));

  ASSERT_EQ(num_fetches(), 2ul);

  // Ensure we record the final outcome (failure).
  histogram_tester.ExpectTotalCount(
      ::actor::kActorPageContextTabObservationResult, 1);
  histogram_tester.ExpectBucketCount(
      ::actor::kActorPageContextTabObservationResult,
      ActorTabObservationResult::kWebContentsChanged, 1);
}

}  // namespace
}  // namespace glic::actor
