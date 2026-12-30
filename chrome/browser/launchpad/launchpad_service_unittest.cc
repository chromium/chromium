// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/launchpad_service.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/power_monitor_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/test_support/mock_glic_instance.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/launchpad/features.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/personal_context/core/context_memory_error.h"
#include "components/personal_context/core/mock_personal_context_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace launchpad {

namespace {

using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::AllOf;
using ::testing::AnyNumber;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::FieldsAre;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::VariantWith;

MATCHER_P(HasAutoTodosFetchMode, expected_mode, "") {
  if (arg.GetTypeName() !=
      personal_context::proto::AutoTodosRequest::default_instance()
          .GetTypeName()) {
    *result_listener << "unexpected proto type: " << arg.GetTypeName();
    return false;
  }
  const auto& request =
      static_cast<const personal_context::proto::AutoTodosRequest&>(arg);
  if (request.fetch_mode() != expected_mode) {
    *result_listener << "whose fetch_mode is "
                     << static_cast<int>(request.fetch_mode());
    return false;
  }
  return true;
}

MATCHER_P2(HasTaskStatusMutation, expected_task_id, expected_status, "") {
  if (arg.GetTypeName() !=
      personal_context::proto::MutateAutoTodosRequest::default_instance()
          .GetTypeName()) {
    *result_listener << "unexpected proto type: " << arg.GetTypeName();
    return false;
  }
  const auto& request =
      static_cast<const personal_context::proto::MutateAutoTodosRequest&>(arg);
  if (request.status_mutations_size() != 1) {
    *result_listener << "whose status_mutations size is "
                     << request.status_mutations_size();
    return false;
  }
  const personal_context::proto::TaskStatusMutation& mutation =
      request.status_mutations(0);
  if (mutation.task_id() != expected_task_id ||
      mutation.status() != expected_status) {
    *result_listener << "whose mutation is {task_id=" << mutation.task_id()
                     << ", status=" << static_cast<int>(mutation.status())
                     << "}";
    return false;
  }
  return true;
}

auto TaskWithStatus(std::string_view id, LaunchpadTask::Status status) {
  return AllOf(Field(&LaunchpadTask::id, std::string(id)),
               Field(&LaunchpadTask::status, status));
}

personal_context::ContextMemoryError GenericError() {
  return personal_context::ContextMemoryError::FromExecutionError(
      personal_context::ContextMemoryError::ExecutionError::kGenericFailure);
}

personal_context::MutateContextResult MutateSuccess() {
  return personal_context::MutateContextResult(
      base::ok(personal_context::proto::Any()));
}

personal_context::MutateContextResult MutateFailure() {
  return personal_context::MutateContextResult(
      base::unexpected(GenericError()));
}

class MockLaunchpadServiceObserver : public LaunchpadService::Observer {
 public:
  MOCK_METHOD(void,
              OnTasksChanged,
              (base::span<const LaunchpadTask>),
              (override));
  MOCK_METHOD(void,
              OnTasksGenerationStateChanged,
              (const TasksGenerationMetadata&),
              (override));
  MOCK_METHOD(void,
              OnTaskFeedbacksChanged,
              (base::span<const TaskFeedback>),
              (override));
};

personal_context::FetchContextResult MakeTasksResult(
    const std::string& task_id,
    std::optional<base::Time> last_generation_time = std::nullopt,
    personal_context::proto::AutoTodoItem::Status status =
        personal_context::proto::AutoTodoItem::STATUS_UNSPECIFIED) {
  personal_context::proto::AutoTodosResponse response;
  personal_context::proto::AutoTodoItem* todo = response.add_todos();
  todo->set_id(task_id);
  if (status != personal_context::proto::AutoTodoItem::STATUS_UNSPECIFIED) {
    todo->set_status(status);
  }
  if (last_generation_time.has_value()) {
    const base::TimeDelta since_epoch =
        *last_generation_time - base::Time::UnixEpoch();
    const int64_t seconds = since_epoch.InSeconds();
    const int32_t nanos =
        (since_epoch - base::Seconds(seconds)).InNanoseconds();
    response.mutable_last_generation_time()->set_seconds(seconds);
    response.mutable_last_generation_time()->set_nanos(nanos);
  }
  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());
  return personal_context::FetchContextResult(
      base::ok(std::move(any_response)));
}

personal_context::FetchContextResult MakeErrorResult() {
  return personal_context::FetchContextResult(base::unexpected(GenericError()));
}

personal_context::FetchContextResult MakeErrorResult(
    personal_context::ContextMemoryError::ExecutionError error) {
  return personal_context::FetchContextResult(base::unexpected(
      personal_context::ContextMemoryError::FromExecutionError(error)));
}

personal_context::FetchContextResult MakeNonRetryableErrorResult() {
  return MakeErrorResult(
      personal_context::ContextMemoryError::ExecutionError::kNonRetryableError);
}

template <typename... Args>
base::OnceCallback<void(Args...)> MakeLifetimeTrackingCallback(
    bool* invoked,
    bool* destroyed) {
  return base::BindOnce(
      [](bool* invoked_out, base::ScopedClosureRunner /*on_destroy*/, Args...) {
        *invoked_out = true;
      },
      invoked,
      base::ScopedClosureRunner(
          base::BindLambdaForTesting([destroyed]() { *destroyed = true; })));
}

base::test::ScopedFeatureList MakeLaunchpadFeatureList(
    bool enable_launchpad,
    const base::FieldTrialParams& params) {
  base::test::ScopedFeatureList feature_list;
  if (enable_launchpad) {
    // Disable client-side background generation by default so it does not
    // issue `FetchContext()` calls on `LaunchpadService` creation.
    base::FieldTrialParams params_with_defaults = params;
    params_with_defaults.try_emplace(features::kBackgroundTaskGeneration.name,
                                     "false");
    feature_list.InitAndEnableFeatureWithParameters(features::kLaunchpad,
                                                    params_with_defaults);
  } else {
    feature_list.InitAndDisableFeature(features::kLaunchpad);
  }
  return feature_list;
}

class LaunchpadServiceTest : public testing::Test {
 public:
  LaunchpadServiceTest() : LaunchpadServiceTest(/*enable_launchpad=*/false) {}
  ~LaunchpadServiceTest() override = default;

 protected:
  explicit LaunchpadServiceTest(bool enable_launchpad,
                                const base::FieldTrialParams& params = {})
      : scoped_feature_list_(
            MakeLaunchpadFeatureList(enable_launchpad, params)),
        service_(&profile_,
                 &mock_personal_context_service_,
                 identity_test_environment_.identity_manager()) {}

  std::vector<LaunchpadTask> GetAllTasksSync() {
    base::test::TestFuture<std::vector<LaunchpadTask>> future;
    service_.GetAllTasks(future.GetCallback());
    return future.Take();
  }

  auto& ExpectFetch(personal_context::proto::AutoTodosRequest::FetchMode mode) {
    return EXPECT_CALL(
        mock_personal_context_service_,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     HasAutoTodosFetchMode(mode), _, _));
  }

  void SeedTasks(
      std::initializer_list<
          std::pair<std::string_view,
                    personal_context::proto::AutoTodoItem::Status>> tasks,
      LaunchpadService* target = nullptr) {
    personal_context::proto::AutoTodosResponse response;
    for (const auto& [id, status] : tasks) {
      auto* todo = response.add_todos();
      todo->set_id(std::string(id));
      todo->set_title(std::string(id));
      todo->set_status(status);
    }
    personal_context::proto::Any any_response;
    response.SerializeToString(any_response.mutable_value());

    ExpectFetch(
        personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
        .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
            base::ok(std::move(any_response)))));

    base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
        gen_future;
    (target ? target : &service_)->GenerateTasks(gen_future.GetCallback());
    ASSERT_TRUE(gen_future.Get().has_value());
  }

  std::vector<LaunchpadTask> GetCachedTasks(
      LaunchpadService* target = nullptr) {
    base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
    (target ? target : &service_)->GetAllTasks(get_future.GetCallback());
    return get_future.Take();
  }

  auto& ExpectMutateStatus(
      std::string_view task_id,
      personal_context::proto::AutoTodoItem::Status expected_status) {
    return EXPECT_CALL(
        mock_personal_context_service_,
        MutateContext(
            personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
            HasTaskStatusMutation(std::string(task_id), expected_status), _,
            _));
  }

  void ExpectMutateStatusSuccess(
      std::string_view task_id,
      personal_context::proto::AutoTodoItem::Status expected_status) {
    ExpectMutateStatus(task_id, expected_status)
        .WillOnce(RunOnceCallback<3>(MutateSuccess()));
  }

  void ExpectDeferredMutateStatus(
      std::string_view task_id,
      personal_context::proto::AutoTodoItem::Status expected_status,
      personal_context::MutateContextCallback* out_callback) {
    ExpectMutateStatus(task_id, expected_status)
        .WillOnce(MoveArg<3>(out_callback));
  }

  // Baseline catch-all declared before specific `Expect*MutateStatus*`
  // expectations so GMock LIFO matching fails any unexpected `MutateContext()`.
  void DisallowUnexpectedMutations() {
    EXPECT_CALL(mock_personal_context_service_, MutateContext(_, _, _, _))
        .Times(0);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
  signin::IdentityTestEnvironment identity_test_environment_;
  personal_context::MockPersonalContextService mock_personal_context_service_;
  LaunchpadService service_;
};

class LaunchpadServiceCooldownDisabledTest : public LaunchpadServiceTest {
 public:
  LaunchpadServiceCooldownDisabledTest()
      : LaunchpadServiceTest(
            /*enable_launchpad=*/true,
            {{features::kEnableFetchTasksCooldown.name, "false"}}) {}
};

class LaunchpadServiceCooldownEnabledTest : public LaunchpadServiceTest {
 public:
  LaunchpadServiceCooldownEnabledTest()
      : LaunchpadServiceTest(
            /*enable_launchpad=*/true,
            {{features::kEnableFetchTasksCooldown.name, "true"}}) {}

 protected:
  std::unique_ptr<LaunchpadService> CreateServiceWithUnloadedRefreshTokens() {
    identity_test_environment_.MakePrimaryAccountAvailable(
        "user@example.com", signin::ConsentLevel::kSignin);
    identity_test_environment_.ResetToAccountsNotYetLoadedFromDiskState();
    return std::make_unique<LaunchpadService>(
        &profile_, &mock_personal_context_service_,
        identity_test_environment_.identity_manager());
  }
};

class LaunchpadServiceCustomCooldownTest : public LaunchpadServiceTest {
 public:
  LaunchpadServiceCustomCooldownTest()
      : LaunchpadServiceTest(
            /*enable_launchpad=*/true,
            {{features::kEnableFetchTasksCooldown.name, "true"},
             {features::kFetchTasksCooldown.name, "10s"}}) {}
};

class LaunchpadServiceBackgroundTest : public testing::Test {
 protected:
  LaunchpadServiceBackgroundTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kLaunchpad,
        {{features::kEnableFetchTasksCooldown.name, "true"}});
  }

  auto& ExpectFetch(personal_context::MockPersonalContextService&
                        mock_personal_context_service,
                    personal_context::proto::AutoTodosRequest::FetchMode mode) {
    return EXPECT_CALL(
        mock_personal_context_service,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     HasAutoTodosFetchMode(mode), _, _));
  }

  void SetUp() override {
    if (SignInByDefault()) {
      primary_account_info_ =
          identity_test_environment_.MakePrimaryAccountAvailable(
              "test@example.com", signin::ConsentLevel::kSignin);
    }
  }

  // Most background tests need a signed-in primary account with loaded
  // refresh tokens for background generation to run.
  virtual bool SignInByDefault() const { return true; }

  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
  signin::IdentityTestEnvironment identity_test_environment_;
  AccountInfo primary_account_info_;
};

// Starts signed out, for tests covering sign-in transitions or the absence of
// a primary account.
class LaunchpadServiceBackgroundSignedOutTest
    : public LaunchpadServiceBackgroundTest {
 protected:
  bool SignInByDefault() const override { return false; }
};

TEST_F(LaunchpadServiceTest,
       GenerateTasks_MapsTargetSurfacesAndFailsClosedOnUnknown) {
  personal_context::proto::AutoTodosResponse response;

  auto* unset_todo = response.add_todos();
  unset_todo->set_id("unset");

  auto* ntp_todo = response.add_todos();
  ntp_todo->set_id("ntp");
  ntp_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_NTP);

  auto* context_hub_todo = response.add_todos();
  context_hub_todo->set_id("context_hub");
  context_hub_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_CONTEXT_HUB);

  auto* both_todo = response.add_todos();
  both_todo->set_id("both");
  both_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_UNSPECIFIED);
  both_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_NTP);
  both_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_CONTEXT_HUB);

  auto* unknown_todo = response.add_todos();
  unknown_todo->set_id("unknown");
  unknown_todo->add_target_surfaces(
      static_cast<personal_context::proto::AutoTodoItem::Surface>(999));

  auto* unspecified_and_unknown_todo = response.add_todos();
  unspecified_and_unknown_todo->set_id("unspecified_and_unknown");
  unspecified_and_unknown_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_UNSPECIFIED);
  unspecified_and_unknown_todo->add_target_surfaces(
      static_cast<personal_context::proto::AutoTodoItem::Surface>(999));

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());
  const auto& tasks = *future.Get();
  ASSERT_EQ(tasks.size(), 6u);
  EXPECT_TRUE(tasks[0].target_surfaces.empty());
  EXPECT_THAT(tasks[1].target_surfaces, ElementsAre(TaskSurface::kNtp));
  EXPECT_THAT(tasks[2].target_surfaces, ElementsAre(TaskSurface::kContextHub));
  EXPECT_THAT(tasks[3].target_surfaces,
              ElementsAre(TaskSurface::kNtp, TaskSurface::kContextHub));
  EXPECT_THAT(tasks[4].target_surfaces, ElementsAre(TaskSurface::kUnknown));
  EXPECT_THAT(tasks[5].target_surfaces, ElementsAre(TaskSurface::kUnknown));
}

TEST_F(LaunchpadServiceTest, GenerateTasks_ServiceSuccess) {
  personal_context::proto::AutoTodosResponse expected_response;
  auto* todo = expected_response.add_todos();
  todo->set_id("task_1");
  todo->set_title("Test Todo");
  todo->set_description("Test Description");
  todo->set_importance_score(0.85f);
  todo->set_status(personal_context::proto::AutoTodoItem::STATUS_COMPLETED);

  personal_context::proto::SourceReference* ref_gmail =
      todo->add_source_references();
  ref_gmail->mutable_gmail()->mutable_message_urls()->set_desktop_web_url(
      "https://mail.google.com/mail/u/0/#inbox/123");
  ref_gmail->mutable_gmail()->set_subject("Subject 1");

  personal_context::proto::SourceReference* ref_history =
      todo->add_source_references();
  ref_history->mutable_chrome_history_entry()->set_url(
      "https://example.com/history");
  ref_history->mutable_chrome_history_entry()->set_title("History Title");
  ref_history->mutable_chrome_history_entry()
      ->mutable_visit_timestamp()
      ->set_seconds(1700000000);
  ref_history->mutable_chrome_history_entry()
      ->mutable_visit_timestamp()
      ->set_nanos(500000000);

  auto* human_action = todo->add_actions();
  human_action->set_label("  Pay bill  ");
  human_action->mutable_human_action()->set_target_url(
      "https://example.com/action");

  auto* view_refs_action = todo->add_actions();
  view_refs_action->set_label("Open sources");
  *view_refs_action->mutable_view_references_action()->add_references() =
      *ref_gmail;
  *view_refs_action->mutable_view_references_action()->add_references() =
      *ref_history;

  auto* browser_task_action = todo->add_actions();
  browser_task_action->set_label("Fill form");
  browser_task_action->mutable_browser_task_action()->set_target_url(
      "https://example.com/rsvp");
  browser_task_action->mutable_browser_task_action()->set_action_prompt(
      "  Complete the RSVP form  ");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());

  auto result = future.Get();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->size(), 1u);
  EXPECT_EQ(result->at(0).id, "task_1");
  EXPECT_EQ(result->at(0).title, "Test Todo");
  EXPECT_EQ(result->at(0).description, "Test Description");
  EXPECT_FLOAT_EQ(result->at(0).importance_score, 0.85f);
  EXPECT_EQ(result->at(0).status, LaunchpadTask::Status::kCompleted);
  ASSERT_EQ(result->at(0).source_references.size(), 2u);
  EXPECT_THAT(
      result->at(0).source_references[0],
      VariantWith<GmailReference>(FieldsAre(
          GURL("https://mail.google.com/mail/u/0/#inbox/123"), "Subject 1")));
  EXPECT_THAT(result->at(0).source_references[1],
              VariantWith<ChromeHistoryEntry>(FieldsAre(
                  GURL("https://example.com/history"), "History Title",
                  base::Time::UnixEpoch() + base::Seconds(1700000000) +
                      base::Nanoseconds(500000000))));

  ASSERT_EQ(result->at(0).actions.size(), 3u);
  EXPECT_EQ(result->at(0).actions[0].label, "Pay bill");
  EXPECT_THAT(
      result->at(0).actions[0].payload,
      VariantWith<HumanAction>(FieldsAre(GURL("https://example.com/action"))));
  EXPECT_EQ(result->at(0).actions[1].label, "Open sources");
  const auto* view_refs =
      std::get_if<ViewReferencesAction>(&result->at(0).actions[1].payload);
  ASSERT_TRUE(view_refs);
  ASSERT_EQ(view_refs->references.size(), 2u);
  EXPECT_THAT(
      view_refs->references[0],
      VariantWith<GmailReference>(FieldsAre(
          GURL("https://mail.google.com/mail/u/0/#inbox/123"), "Subject 1")));
  EXPECT_THAT(view_refs->references[1],
              VariantWith<ChromeHistoryEntry>(FieldsAre(
                  GURL("https://example.com/history"), "History Title",
                  base::Time::UnixEpoch() + base::Seconds(1700000000) +
                      base::Nanoseconds(500000000))));
  EXPECT_EQ(result->at(0).actions[2].label, "Fill form");
  EXPECT_THAT(result->at(0).actions[2].payload,
              VariantWith<BrowserTaskAction>(FieldsAre(
                  GURL("https://example.com/rsvp"), "Complete the RSVP form")));

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  std::vector<LaunchpadTask> cached_tasks = get_future.Take();
  ASSERT_EQ(cached_tasks.size(), 1u);
  EXPECT_EQ(cached_tasks[0].id, "task_1");
  EXPECT_EQ(cached_tasks[0].title, "Test Todo");
  EXPECT_EQ(cached_tasks[0].status, LaunchpadTask::Status::kCompleted);
  ASSERT_EQ(cached_tasks[0].actions.size(), 3u);
}

TEST_F(LaunchpadServiceTest, GenerateTasks_FiltersEmptyIdAndInvalidUrls) {
  personal_context::proto::AutoTodosResponse expected_response;

  // Task with empty ID should be dropped by `TasksStore` and omitted from the
  // `GenerateTasks` callback.
  auto* empty_id_todo = expected_response.add_todos();
  empty_id_todo->set_title("Missing ID");

  // Task with valid ID, non-HTTP(S) URLs, invalid actions, and sub-second Unix
  // timestamp.
  auto* todo = expected_response.add_todos();
  todo->set_id("task_valid");
  todo->set_title("Valid Task");
  todo->set_status(personal_context::proto::AutoTodoItem::STATUS_DISMISSED);

  auto* bad_human_action = todo->add_actions();
  bad_human_action->set_label("Bad link");
  bad_human_action->mutable_human_action()->set_target_url(
      "javascript:alert(1)");

  auto* empty_view_refs_action = todo->add_actions();
  empty_view_refs_action->set_label("Bad refs");
  empty_view_refs_action->mutable_view_references_action()
      ->add_references()
      ->mutable_chrome_history_entry()
      ->set_url("chrome://settings");

  auto* empty_prompt_action = todo->add_actions();
  empty_prompt_action->set_label("No prompt");
  empty_prompt_action->mutable_browser_task_action()->set_target_url(
      "https://example.com/ok");
  empty_prompt_action->mutable_browser_task_action()->set_action_prompt("   ");

  auto* bad_url_browser_task_action = todo->add_actions();
  bad_url_browser_task_action->set_label("Bad AB URL");
  bad_url_browser_task_action->mutable_browser_task_action()->set_target_url(
      "file:///etc/passwd");
  bad_url_browser_task_action->mutable_browser_task_action()->set_action_prompt(
      "Run something");

  auto* unset_action = todo->add_actions();
  unset_action->set_label("Unset oneof");

  // Valid ViewReferencesAction containing one bad ref and one valid ref should
  // keep only the valid ref.
  auto* mixed_view_refs_action = todo->add_actions();
  mixed_view_refs_action->set_label("   ");
  mixed_view_refs_action->mutable_view_references_action()
      ->add_references()
      ->mutable_chrome_history_entry()
      ->set_url("file:///etc/passwd");
  auto* valid_action_ref =
      mixed_view_refs_action->mutable_view_references_action()
          ->add_references();
  valid_action_ref->mutable_chrome_history_entry()->set_url(
      "https://example.com/valid-ref");
  valid_action_ref->mutable_chrome_history_entry()->set_title("Valid Ref");

  auto* bad_gmail = todo->add_source_references();
  bad_gmail->mutable_gmail()->mutable_message_urls()->set_desktop_web_url(
      "chrome://settings");
  bad_gmail->mutable_gmail()->set_subject("Bad Gmail");

  auto* bad_history = todo->add_source_references();
  bad_history->mutable_chrome_history_entry()->set_url("file:///etc/passwd");
  bad_history->mutable_chrome_history_entry()->set_title("Bad History");

  auto* valid_history = todo->add_source_references();
  valid_history->mutable_chrome_history_entry()->set_url(
      "https://example.com/subsecond");
  valid_history->mutable_chrome_history_entry()->set_title("Subsecond History");
  valid_history->mutable_chrome_history_entry()
      ->mutable_visit_timestamp()
      ->set_seconds(0);
  valid_history->mutable_chrome_history_entry()
      ->mutable_visit_timestamp()
      ->set_nanos(500000000);

  // Gmail reference with only legacy `message_url` populated should fall back
  // to `message_url`.
  auto* legacy_gmail = todo->add_source_references();
  legacy_gmail->mutable_gmail()->set_message_url(
      "https://mail.google.com/mail/u/0/#inbox/legacy");
  legacy_gmail->mutable_gmail()->set_subject("Legacy Gmail");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());

  auto result = future.Get();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->size(), 1u);
  EXPECT_EQ(result->at(0).id, "task_valid");
  EXPECT_EQ(result->at(0).status, LaunchpadTask::Status::kDismissed);
  ASSERT_EQ(result->at(0).actions.size(), 1u);
  EXPECT_EQ(result->at(0).actions[0].label, "");
  const auto* view_refs =
      std::get_if<ViewReferencesAction>(&result->at(0).actions[0].payload);
  ASSERT_TRUE(view_refs);
  ASSERT_EQ(view_refs->references.size(), 1u);
  EXPECT_THAT(
      view_refs->references[0],
      VariantWith<ChromeHistoryEntry>(FieldsAre(
          GURL("https://example.com/valid-ref"), "Valid Ref", base::Time())));
  ASSERT_EQ(result->at(0).source_references.size(), 2u);
  EXPECT_THAT(result->at(0).source_references[0],
              VariantWith<ChromeHistoryEntry>(FieldsAre(
                  GURL("https://example.com/subsecond"), "Subsecond History",
                  base::Time::UnixEpoch() + base::Nanoseconds(500000000))));
  EXPECT_THAT(result->at(0).source_references[1],
              VariantWith<GmailReference>(FieldsAre(
                  GURL("https://mail.google.com/mail/u/0/#inbox/legacy"),
                  "Legacy Gmail")));

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  std::vector<LaunchpadTask> cached_tasks = get_future.Take();
  ASSERT_EQ(cached_tasks.size(), 1u);
  EXPECT_EQ(cached_tasks[0].id, "task_valid");
}

TEST_F(LaunchpadServiceTest, GenerateTasks_ReplacesPreviouslyCachedTasks) {
  personal_context::proto::AutoTodosResponse first_response;
  first_response.add_todos()->set_id("task_1");
  personal_context::proto::Any first_any;
  first_response.SerializeToString(first_any.mutable_value());

  personal_context::proto::AutoTodosResponse second_response;
  second_response.add_todos()->set_id("task_2");
  personal_context::proto::Any second_any;
  second_response.SerializeToString(second_any.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(std::move(first_any)))))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(second_any)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      first_future;
  service_.GenerateTasks(first_future.GetCallback());
  ASSERT_TRUE(first_future.Get().has_value());

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      second_future;
  service_.GenerateTasks(second_future.GetCallback());
  ASSERT_TRUE(second_future.Get().has_value());

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  std::vector<LaunchpadTask> cached_tasks = get_future.Take();
  ASSERT_EQ(cached_tasks.size(), 1u);
  EXPECT_EQ(cached_tasks[0].id, "task_2");
}

TEST_F(LaunchpadServiceTest, GenerateTasks_TracksIsGeneratingTasksState) {
  personal_context::FetchContextCallback saved_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(MoveArg<3>(&saved_callback));

  EXPECT_FALSE(service_.IsGeneratingTasks());

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future_1;
  service_.GenerateTasks(future_1.GetCallback());
  EXPECT_TRUE(service_.IsGeneratingTasks());

  // While a request is in flight, a second call coalesces onto the active
  // request without sending another RPC, and both callbacks receive the result.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future_2;
  service_.GenerateTasks(future_2.GetCallback());
  EXPECT_FALSE(future_2.IsReady());
  EXPECT_TRUE(service_.IsGeneratingTasks());

  personal_context::proto::AutoTodosResponse response;
  response.add_todos()->set_id("task_1");
  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());
  std::move(saved_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(std::move(any_response))));

  EXPECT_FALSE(service_.IsGeneratingTasks());
  ASSERT_TRUE(future_1.Get().has_value());
  ASSERT_EQ(future_1.Get()->size(), 1u);
  EXPECT_EQ(future_1.Get()->at(0).id, "task_1");
  ASSERT_TRUE(future_2.Get().has_value());
  ASSERT_EQ(future_2.Get()->size(), 1u);
  EXPECT_EQ(future_2.Get()->at(0).id, "task_1");
}

TEST_F(LaunchpadServiceTest, GenerateTasks_ServiceErrorPreservesCache) {
  personal_context::proto::AutoTodosResponse initial_response;
  initial_response.add_todos()->set_id("task_1");
  personal_context::proto::Any initial_any;
  initial_response.SerializeToString(initial_any.mutable_value());

  personal_context::ContextMemoryError expected_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(initial_any)))))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(expected_error))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      initial_future;
  service_.GenerateTasks(initial_future.GetCallback());
  ASSERT_TRUE(initial_future.Get().has_value());

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      error_future;
  service_.GenerateTasks(error_future.GetCallback());
  EXPECT_FALSE(error_future.Get().has_value());
  EXPECT_FALSE(service_.IsGeneratingTasks());

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  std::vector<LaunchpadTask> cached_tasks = get_future.Take();
  ASSERT_EQ(cached_tasks.size(), 1u);
  EXPECT_EQ(cached_tasks[0].id, "task_1");
}

TEST_F(LaunchpadServiceTest, GenerateTasks_ParseError) {
  personal_context::proto::Any any_response;
  any_response.set_value("corrupted proto data");

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
  EXPECT_FALSE(service_.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceTest,
       GetAllTasksWithMetadata_ReturnsCurrentTasksAndMetadata) {
  const base::Time expected_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000900);
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(
          MakeTasksResult("task_1", expected_generation_time)));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service_.GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_THAT(get_future.Get<0>(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_EQ(get_future.Get<1>().last_generation_time, expected_generation_time);
  EXPECT_FALSE(get_future.Get<1>().has_error);
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_DroppedCallbackResetsStateAndNotifiesError) {
  personal_context::FetchContextCallback dropped_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&dropped_callback))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_recovered")));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(service_.IsGeneratingTasks());
  ASSERT_TRUE(dropped_callback);

  // Simulate PersonalContextManager dropping the callback without invoking it.
  dropped_callback.Reset();

  EXPECT_FALSE(gen_future.Get().has_value());
  EXPECT_FALSE(service_.IsGeneratingTasks());
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);

  // Subsequent generation recovers cleanly.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      retry_future;
  service_.GenerateTasks(retry_future.GetCallback());
  ASSERT_TRUE(retry_future.Get().has_value());
  EXPECT_THAT(*retry_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "task_recovered")));
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_ServiceDestroyedInObserverDropsGenerateCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksChanged(_)).WillOnce([&]() {
    observation.Reset();
    service.reset();
  });

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &callback_invoked, &callback_destroyed));
  ASSERT_TRUE(generate_callback);

  std::move(generate_callback).Run(MakeTasksResult("task_new"));
  EXPECT_FALSE(service);
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_ServiceDestroyedInFirstCallbackDropsRemainingCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  bool first_invoked = false;
  bool second_invoked = false;
  bool second_destroyed = false;
  service->GenerateTasks(base::BindLambdaForTesting(
      [&](const std::optional<std::vector<LaunchpadTask>>&) {
        first_invoked = true;
        service.reset();
      }));
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &second_invoked, &second_destroyed));
  ASSERT_TRUE(generate_callback);

  std::move(generate_callback).Run(MakeTasksResult("task_new"));
  EXPECT_FALSE(service);
  EXPECT_TRUE(first_invoked);
  EXPECT_TRUE(second_destroyed);
  EXPECT_FALSE(second_invoked);
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_ServiceDestroyedInStartNotificationSkipsFetch) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  EXPECT_CALL(mock_personal_context_service_, FetchContext(_, _, _, _))
      .Times(0);

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).WillOnce([&]() {
    observation.Reset();
    service.reset();
  });

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &callback_invoked, &callback_destroyed));

  EXPECT_FALSE(service);
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_ShutdownInStartNotificationSkipsFetch) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  EXPECT_CALL(mock_personal_context_service_, FetchContext(_, _, _, _))
      .Times(0);

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).WillOnce([&]() {
    service->Shutdown();
  });

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &callback_invoked, &callback_destroyed));

  EXPECT_FALSE(service->IsGeneratingTasks());
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);
  observation.Reset();
}

TEST_F(
    LaunchpadServiceTest,
    GenerateTasks_ReentrantGenerateTasksInOnTasksChangedSkipsDuplicateState) {
  personal_context::FetchContextCallback first_callback;
  personal_context::FetchContextCallback second_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&first_callback))
      .WillOnce(MoveArg<3>(&second_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, true)))
      .Times(1);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      first_future;
  service_.GenerateTasks(first_future.GetCallback());
  ASSERT_TRUE(first_callback);
  testing::Mock::VerifyAndClearExpectations(&observer);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      second_future;
  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksChanged(
                              ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
        .WillOnce(
            [&]() { service_.GenerateTasks(second_future.GetCallback()); });
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)))
        .Times(1);
  }

  std::move(first_callback).Run(MakeTasksResult("task_1"));
  ASSERT_TRUE(first_future.Get().has_value());
  ASSERT_TRUE(second_callback);
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer,
              OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, false)));
  std::move(second_callback).Run(MakeTasksResult("task_2"));
  ASSERT_TRUE(second_future.Get().has_value());
}

TEST_F(
    LaunchpadServiceTest,
    GenerateTasks_ReentrantSynchronousFailureInOnTasksChangedSkipsDuplicateState) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      second_future;
  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)))
        .Times(1);
    EXPECT_CALL(observer, OnTasksChanged(
                              ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
        .WillOnce(
            [&]() { service_.GenerateTasks(second_future.GetCallback()); });
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)))
        .Times(1);
    EXPECT_CALL(observer,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::has_error, true))))
        .Times(1);
  }

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      first_future;
  service_.GenerateTasks(first_future.GetCallback());
  ASSERT_TRUE(first_future.Get().has_value());
  EXPECT_FALSE(second_future.Get().has_value());
  EXPECT_FALSE(service_.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceTest,
       Shutdown_DropsPendingCallbacksAndSuppressesGuardsDuringTeardown) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, true)))
      .Times(1);

  bool gen_invoked = false;
  bool gen_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &gen_invoked, &gen_destroyed));
  ASSERT_TRUE(generate_callback);
  EXPECT_TRUE(service->IsGeneratingTasks());

  // No further observer notifications must fire during Shutdown() or after
  // dependency teardown drops the in-flight FetchContext callback.
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(0);

  service->Shutdown();
  EXPECT_FALSE(service->IsGeneratingTasks());
  EXPECT_TRUE(gen_destroyed);
  EXPECT_FALSE(gen_invoked);

  // Simulate PersonalContextServiceImpl::Shutdown() clearing active fetchers.
  generate_callback.Reset();

  // Subsequent calls after Shutdown() are safe no-ops and drop callbacks.
  bool post_get_invoked = false;
  bool post_get_destroyed = false;
  service->GetAllTasks(MakeLifetimeTrackingCallback<std::vector<LaunchpadTask>>(
      &post_get_invoked, &post_get_destroyed));
  EXPECT_TRUE(post_get_destroyed);
  EXPECT_FALSE(post_get_invoked);

  bool post_get_metadata_invoked = false;
  bool post_get_metadata_destroyed = false;
  service->GetAllTasksWithMetadata(
      MakeLifetimeTrackingCallback<const std::vector<LaunchpadTask>&,
                                   const TasksGenerationMetadata&>(
          &post_get_metadata_invoked, &post_get_metadata_destroyed));
  EXPECT_TRUE(post_get_metadata_destroyed);
  EXPECT_FALSE(post_get_metadata_invoked);

  bool post_gen_invoked = false;
  bool post_gen_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &post_gen_invoked, &post_gen_destroyed));
  EXPECT_TRUE(post_gen_destroyed);
  EXPECT_FALSE(post_gen_invoked);

  base::test::TestFuture<bool> status_future;
  service->UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            status_future.GetCallback());
  EXPECT_FALSE(status_future.Get());
  EXPECT_FALSE(service->RunTask("Run task", /*browser_window=*/nullptr));
  observation.Reset();
}

TEST_F(LaunchpadServiceTest, GetAllTasks_DoesNotFetchWhenLaunchpadDisabled) {
  EXPECT_CALL(mock_personal_context_service_, FetchContext(_, _, _, _))
      .Times(0);

  EXPECT_TRUE(GetAllTasksSync().empty());
}

TEST_F(LaunchpadServiceCooldownDisabledTest,
       GetAllTasks_DoesNotFetchWhenCooldownDisabled) {
  EXPECT_CALL(mock_personal_context_service_, FetchContext(_, _, _, _))
      .Times(0);

  EXPECT_TRUE(GetAllTasksSync().empty());
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ColdStartFetchesAndCoalesces) {
  personal_context::FetchContextCallback saved_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&saved_callback));

  // Cold start triggers a server fetch and waits for it without returning
  // empty from the client cache.
  base::test::TestFuture<std::vector<LaunchpadTask>> future_1;
  service_.GetAllTasks(future_1.GetCallback());
  EXPECT_FALSE(future_1.IsReady());
  EXPECT_FALSE(service_.IsGeneratingTasks());
  ASSERT_TRUE(saved_callback);

  // Calling GetAllTasks again while the fetch is in flight coalesces onto
  // the active fetch without firing a duplicate request.
  base::test::TestFuture<std::vector<LaunchpadTask>> future_2;
  service_.GetAllTasks(future_2.GetCallback());
  EXPECT_FALSE(future_2.IsReady());

  std::move(saved_callback).Run(MakeTasksResult("task_1"));

  EXPECT_THAT(future_1.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_THAT(future_2.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  // Subsequent read within cooldown returns the cached tasks without fetching.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ColdStartErrorReturnsEmptyAndAllowsImmediateRetry) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  EXPECT_TRUE(GetAllTasksSync().empty());
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_FALSE(service_.GetGenerationMetadata().has_error);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_DefersFetchUntilRefreshTokensLoaded) {
  std::unique_ptr<LaunchpadService> service =
      CreateServiceWithUnloadedRefreshTokens();
  ASSERT_FALSE(
      identity_test_environment_.identity_manager()->AreRefreshTokensLoaded());

  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service->GetAllTasksWithMetadata(get_future.GetCallback());
  base::test::TestFuture<std::vector<LaunchpadTask>> coalesced_future;
  service->GetAllTasks(coalesced_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());
  EXPECT_FALSE(coalesced_future.IsReady());
  EXPECT_FALSE(fetch_callback);

  identity_test_environment_.ReloadAccountsFromDisk();
  ASSERT_TRUE(fetch_callback);
  std::move(fetch_callback).Run(MakeTasksResult("task_loaded"));

  EXPECT_THAT(get_future.Get<0>(),
              ElementsAre(Field(&LaunchpadTask::id, "task_loaded")));
  EXPECT_FALSE(get_future.Get<1>().has_error);
  EXPECT_THAT(coalesced_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_loaded")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ShutdownWhileWaitingForRefreshTokensDropsCallbacks) {
  std::unique_ptr<LaunchpadService> service =
      CreateServiceWithUnloadedRefreshTokens();

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .Times(0);

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GetAllTasks(MakeLifetimeTrackingCallback<std::vector<LaunchpadTask>>(
      &callback_invoked, &callback_destroyed));
  EXPECT_FALSE(callback_invoked);
  EXPECT_FALSE(callback_destroyed);

  service->Shutdown();
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);

  identity_test_environment_.ReloadAccountsFromDisk();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_SignOutWhileWaitingForRefreshTokensResolvesEmpty) {
  std::unique_ptr<LaunchpadService> service =
      CreateServiceWithUnloadedRefreshTokens();

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .Times(0);

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service->GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());

  identity_test_environment_.ClearPrimaryAccount();
  EXPECT_TRUE(get_future.Get<0>().empty());
  EXPECT_FALSE(get_future.Get<1>().has_error);

  identity_test_environment_.ReloadAccountsFromDisk();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_GenerateTasksWhileWaitingForRefreshTokensSupersedes) {
  std::unique_ptr<LaunchpadService> service =
      CreateServiceWithUnloadedRefreshTokens();

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .Times(0);
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service->GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service->GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(generate_callback);

  std::move(generate_callback).Run(MakeTasksResult("task_generated"));
  ASSERT_TRUE(gen_future.Get().has_value());
  EXPECT_THAT(get_future.Get<0>(),
              ElementsAre(Field(&LaunchpadTask::id, "task_generated")));
  EXPECT_FALSE(get_future.Get<1>().has_error);

  identity_test_environment_.ReloadAccountsFromDisk();
}

TEST_F(
    LaunchpadServiceCooldownEnabledTest,
    OnRefreshTokensLoaded_ServiceDestroyedDuringDeferredFetchSkipsBackground) {
  service_.Shutdown();
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kLaunchpad,
      {{features::kEnableFetchTasksCooldown.name, "true"},
       {features::kBackgroundTaskGeneration.name, "true"}});

  std::unique_ptr<LaunchpadService> service =
      CreateServiceWithUnloadedRefreshTokens();

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .Times(0);

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(
                            Field(&TasksGenerationMetadata::has_error, true)))
      .WillOnce([&]() {
        observation.Reset();
        service.reset();
      });

  service->GetAllTasks(base::DoNothing());
  identity_test_environment_.ReloadAccountsFromDisk();
  EXPECT_FALSE(service);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       OnRefreshTokensLoaded_AsyncDeferredFetchDefersBackgroundGeneration) {
  service_.Shutdown();
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kLaunchpad,
      {{features::kEnableFetchTasksCooldown.name, "true"},
       {features::kBackgroundTaskGeneration.name, "true"}});

  std::unique_ptr<LaunchpadService> service =
      CreateServiceWithUnloadedRefreshTokens();

  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback background_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&background_callback));

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service->GetAllTasks(get_future.GetCallback());
  identity_test_environment_.ReloadAccountsFromDisk();
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(fetch_callback);
  EXPECT_FALSE(background_callback);

  std::move(fetch_callback).Run(MakeTasksResult("task_loaded"));
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_loaded")));

  task_environment_.RunUntilIdle();
  ASSERT_TRUE(background_callback);
  std::move(background_callback).Run(MakeTasksResult("task_background"));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       OnRefreshTokensLoaded_WithoutLoadedTokensResolvesFromCache) {
  std::unique_ptr<LaunchpadService> service =
      CreateServiceWithUnloadedRefreshTokens();

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .Times(0);

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service->GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());

  static_cast<signin::IdentityManager::Observer*>(service.get())
      ->OnRefreshTokensLoaded();
  EXPECT_TRUE(get_future.Get<0>().empty());
  EXPECT_FALSE(get_future.Get<1>().has_error);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       UpdateTaskStatus_RejectedWhileWaitingForRefreshTokens) {
  std::unique_ptr<LaunchpadService> service =
      CreateServiceWithUnloadedRefreshTokens();
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .Times(0);
  EXPECT_CALL(mock_personal_context_service_, MutateContext(_, _, _, _))
      .Times(0);

  service->GetAllTasks(base::DoNothing());
  base::test::TestFuture<bool> status_future;
  service->UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            status_future.GetCallback());
  EXPECT_FALSE(status_future.Get());

  service->Shutdown();
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_SignedOutWithUnloadedTokensFetchesImmediately) {
  identity_test_environment_.ResetToAccountsNotYetLoadedFromDiskState();
  ASSERT_FALSE(
      identity_test_environment_.identity_manager()->AreRefreshTokensLoaded());

  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  ASSERT_TRUE(fetch_callback);

  std::move(fetch_callback).Run(MakeTasksResult("task_1"));
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ReturnsCachedAndFetchesAfterCooldown) {
  personal_context::FetchContextCallback second_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(MoveArg<3>(&second_callback));

  // Initial read fetches from server and populates cache.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  // Just before the 3-minute cooldown elapses, reads hit cache with no fetch.
  task_environment_.FastForwardBy(base::Minutes(2) + base::Seconds(59));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_FALSE(second_callback);

  // At >= 3 minutes, read bypasses stale client cache and fetches from server.
  task_environment_.FastForwardBy(base::Seconds(1));
  base::test::TestFuture<std::vector<LaunchpadTask>> future;
  service_.GetAllTasks(future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(second_callback);

  std::move(second_callback).Run(MakeTasksResult("task_2"));

  EXPECT_THAT(future.Take(), ElementsAre(Field(&LaunchpadTask::id, "task_2")));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ErrorPreservesCacheAndAllowsRetry) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));

  // Cold start succeeds.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  // Advance past cooldown; fetch fails, falling back to preserved task_1 and
  // allowing an immediate retry.
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  // Next read retries immediately without waiting another 3 minutes.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GenerateTasks_BypassesCooldownAndResetsTimer) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));

  // Initial read populates cache.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  // Within the 3-minute cooldown, manual GenerateTasks still fetches.
  task_environment_.FastForwardBy(base::Minutes(1));
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());
  EXPECT_THAT(*gen_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));

  // Two more minutes (3 minutes since initial fetch, only 2 minutes since
  // manual GenerateTasks) should still hit the cache without a read fetch.
  task_environment_.FastForwardBy(base::Minutes(2));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GenerateTasks_CancelsInFlightFetch) {
  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  // Start fetch via read.
  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  // Manual regeneration starts while fetch is in flight.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(service_.IsGeneratingTasks());
  ASSERT_TRUE(generate_callback);

  // Manual generation completes first with task_new and resolves both callers.
  std::move(generate_callback).Run(MakeTasksResult("task_new"));
  ASSERT_TRUE(gen_future.Get().has_value());
  EXPECT_THAT(*gen_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "task_new")));
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_new")));

  // Stale fetch completes afterwards; it must be ignored.
  std::move(fetch_callback).Run(MakeTasksResult("task_stale"));

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_new")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GenerateTasks_FailureResolvesCanceledFetchWithCachedTasks) {
  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  // Populate cache on cold start.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  // Advance past cooldown and start a new fetch.
  task_environment_.FastForwardBy(base::Minutes(3));
  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  // Manual generation cancels the in-flight fetch.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(generate_callback);

  // Generation fails: waiting GetAllTasks caller still resolves with the
  // preserved cached tasks, and the stale fetch response is ignored.
  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);

  std::move(generate_callback).Run(MakeErrorResult());
  EXPECT_FALSE(gen_future.Get().has_value());
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  std::move(fetch_callback).Run(MakeTasksResult("task_stale"));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_DoesNotFetchWhileGenerateTasksInFlight) {
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_cached")));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_cached")));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(generate_callback);

  // Read while GenerateTasks is in flight serves cached tasks without fetching.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_cached")));

  std::move(generate_callback).Run(MakeTasksResult("task_1"));
  ASSERT_TRUE(gen_future.Get().has_value());
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasksWithMetadata_ReturnsPostGenerationMetadataWhenSuperseded) {
  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service_.GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(generate_callback);

  const base::Time expected_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000900);
  std::move(generate_callback)
      .Run(MakeTasksResult("task_new", expected_generation_time));
  ASSERT_TRUE(gen_future.Get().has_value());
  EXPECT_THAT(get_future.Get<0>(),
              ElementsAre(Field(&LaunchpadTask::id, "task_new")));
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_EQ(get_future.Get<1>().last_generation_time, expected_generation_time);
  EXPECT_FALSE(get_future.Get<1>().has_error);

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(0);

  std::move(fetch_callback).Run(MakeTasksResult("task_stale"));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_new")));
}

TEST_F(
    LaunchpadServiceCooldownEnabledTest,
    GetAllTasksWithMetadata_ReturnsErrorMetadataWhenSupersededGenerationFails) {
  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service_.GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(generate_callback);

  std::move(generate_callback).Run(MakeErrorResult());
  EXPECT_FALSE(gen_future.Get().has_value());
  EXPECT_TRUE(get_future.Get<0>().empty());
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_FALSE(get_future.Get<1>().last_generation_time.has_value());
  EXPECT_TRUE(get_future.Get<1>().has_error);

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(0);

  std::move(fetch_callback).Run(MakeTasksResult("task_stale"));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_DroppedFetchCallbackResolvesWaitingCallersAndAllowsRetry) {
  personal_context::FetchContextCallback dropped_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_cached")))
      .WillOnce(MoveArg<3>(&dropped_callback))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_fresh")));

  // Populate cache, then advance past cooldown.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_cached")));
  task_environment_.FastForwardBy(base::Minutes(3));

  base::test::TestFuture<std::vector<LaunchpadTask>> future_1;
  base::test::TestFuture<std::vector<LaunchpadTask>> future_2;
  service_.GetAllTasks(future_1.GetCallback());
  service_.GetAllTasks(future_2.GetCallback());
  EXPECT_FALSE(future_1.IsReady());
  EXPECT_FALSE(future_2.IsReady());
  ASSERT_TRUE(dropped_callback);

  // Simulate PersonalContextManager dropping the callback without invoking it.
  dropped_callback.Reset();

  EXPECT_THAT(future_1.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_cached")));
  EXPECT_THAT(future_2.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_cached")));
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);

  // Subsequent read retries the fetch cleanly instead of staying stranded.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_fresh")));
  EXPECT_FALSE(service_.GetGenerationMetadata().has_error);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GenerateTasks_DroppedCallbackWhileSupersedingFetchResolvesAllCallers) {
  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_cached")))
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_recovered")));

  // Populate cache, then advance past cooldown.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_cached")));
  task_environment_.FastForwardBy(base::Minutes(3));

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  // Manual generation supersedes the in-flight fetch, then its FetchContext
  // callback is dropped without being invoked.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(generate_callback);

  generate_callback.Reset();

  EXPECT_FALSE(gen_future.Get().has_value());
  EXPECT_FALSE(service_.IsGeneratingTasks());
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_cached")));

  // Stale superseded fetch arriving afterwards is ignored.
  std::move(fetch_callback).Run(MakeTasksResult("task_stale"));

  // Subsequent generation recovers cleanly.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      retry_future;
  service_.GenerateTasks(retry_future.GetCallback());
  ASSERT_TRUE(retry_future.Get().has_value());
  EXPECT_THAT(*retry_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "task_recovered")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasksWithMetadata_ServiceDestroyedMidFetchDropsCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GetAllTasksWithMetadata(
      MakeLifetimeTrackingCallback<const std::vector<LaunchpadTask>&,
                                   const TasksGenerationMetadata&>(
          &callback_invoked, &callback_destroyed));
  ASSERT_TRUE(fetch_callback);
  EXPECT_FALSE(callback_destroyed);

  service.reset();
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);

  // Late reply or drop after service destruction must be a safe no-op.
  std::move(fetch_callback).Run(MakeTasksResult("task_late"));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasksWithMetadata_ServiceDestroyedInOnTasksChangedDropsCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GetAllTasksWithMetadata(
      MakeLifetimeTrackingCallback<const std::vector<LaunchpadTask>&,
                                   const TasksGenerationMetadata&>(
          &callback_invoked, &callback_destroyed));
  ASSERT_TRUE(fetch_callback);

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksChanged(_)).WillOnce([&]() {
    observation.Reset();
    service.reset();
  });

  service->GenerateTasks(base::DoNothing());
  ASSERT_TRUE(generate_callback);

  std::move(generate_callback).Run(MakeTasksResult("task_new"));
  EXPECT_FALSE(service);
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);

  std::move(fetch_callback).Run(MakeTasksResult("task_stale"));
}

TEST_F(
    LaunchpadServiceCooldownEnabledTest,
    GetAllTasksWithMetadata_ServiceDestroyedInFetchStateNotificationDropsCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  {
    testing::InSequence s;
    EXPECT_CALL(
        observer,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))));
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).WillOnce([&]() {
      observation.Reset();
      service.reset();
    });
  }

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GetAllTasksWithMetadata(
      MakeLifetimeTrackingCallback<const std::vector<LaunchpadTask>&,
                                   const TasksGenerationMetadata&>(
          &callback_invoked, &callback_destroyed));
  ASSERT_TRUE(fetch_callback);

  const base::Time fetch_time =
      base::Time::UnixEpoch() + base::Seconds(1700000900);
  std::move(fetch_callback).Run(MakeTasksResult("task_1", fetch_time));
  EXPECT_FALSE(service);
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);
}

TEST_F(
    LaunchpadServiceCooldownEnabledTest,
    GetAllTasksWithMetadata_ServiceDestroyedInFetchErrorNotificationDropsCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(
                            Field(&TasksGenerationMetadata::has_error, true)))
      .WillOnce([&]() {
        observation.Reset();
        service.reset();
      });

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GetAllTasksWithMetadata(
      MakeLifetimeTrackingCallback<const std::vector<LaunchpadTask>&,
                                   const TasksGenerationMetadata&>(
          &callback_invoked, &callback_destroyed));
  ASSERT_TRUE(fetch_callback);

  std::move(fetch_callback).Run(MakeErrorResult());
  EXPECT_FALSE(service);
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ConsecutiveFailedFetchesSuppressDuplicateErrorNotification) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .Times(2)
      .WillRepeatedly([](personal_context::proto::ContextMemoryFeature,
                         const google::protobuf::MessageLite&,
                         const personal_context::ContextMemoryRequestOptions&,
                         personal_context::FetchContextCallback callback) {
        std::move(callback).Run(MakeErrorResult());
      });

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(
                            Field(&TasksGenerationMetadata::has_error, true)))
      .Times(1);

  EXPECT_TRUE(GetAllTasksSync().empty());
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);
  EXPECT_TRUE(GetAllTasksSync().empty());
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       Shutdown_DropsPendingFetchCallbacksAndSuppressesGuardsDuringTeardown) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());

  bool fetch_invoked = false;
  bool fetch_destroyed = false;
  service->GetAllTasksWithMetadata(
      MakeLifetimeTrackingCallback<const std::vector<LaunchpadTask>&,
                                   const TasksGenerationMetadata&>(
          &fetch_invoked, &fetch_destroyed));
  ASSERT_TRUE(fetch_callback);

  service->Shutdown();
  EXPECT_TRUE(fetch_destroyed);
  EXPECT_FALSE(fetch_invoked);

  // Simulate PersonalContextServiceImpl::Shutdown() clearing active fetchers.
  fetch_callback.Reset();

  // Subsequent calls after Shutdown() are safe no-ops and drop callbacks.
  bool post_get_invoked = false;
  bool post_get_destroyed = false;
  service->GetAllTasks(MakeLifetimeTrackingCallback<std::vector<LaunchpadTask>>(
      &post_get_invoked, &post_get_destroyed));
  EXPECT_TRUE(post_get_destroyed);
  EXPECT_FALSE(post_get_invoked);

  bool post_gen_invoked = false;
  bool post_gen_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &post_gen_invoked, &post_gen_destroyed));
  EXPECT_TRUE(post_gen_destroyed);
  EXPECT_FALSE(post_gen_invoked);

  base::test::TestFuture<bool> status_future;
  service->UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            status_future.GetCallback());
  EXPECT_FALSE(status_future.Get());
  EXPECT_FALSE(service->RunTask("Run task", /*browser_window=*/nullptr));
  observation.Reset();
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       Shutdown_InvalidatesGenerateGuardAndDropsSupersededCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, true)))
      .Times(1);

  bool fetch_invoked = false;
  bool fetch_destroyed = false;
  service->GetAllTasksWithMetadata(
      MakeLifetimeTrackingCallback<const std::vector<LaunchpadTask>&,
                                   const TasksGenerationMetadata&>(
          &fetch_invoked, &fetch_destroyed));
  ASSERT_TRUE(fetch_callback);

  bool gen_invoked = false;
  bool gen_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &gen_invoked, &gen_destroyed));
  ASSERT_TRUE(generate_callback);
  EXPECT_TRUE(service->IsGeneratingTasks());

  // No further observer notifications must fire during Shutdown() or after
  // dependency teardown drops the in-flight FetchContext callbacks.
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(0);

  service->Shutdown();
  EXPECT_FALSE(service->IsGeneratingTasks());
  EXPECT_TRUE(fetch_destroyed);
  EXPECT_FALSE(fetch_invoked);
  EXPECT_TRUE(gen_destroyed);
  EXPECT_FALSE(gen_invoked);

  generate_callback.Reset();
  fetch_callback.Reset();
  observation.Reset();
}

TEST_F(LaunchpadServiceCustomCooldownTest,
       GetAllTasks_RespectsCustomCooldownParam) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  task_environment_.FastForwardBy(base::Seconds(9));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
}

class LaunchpadServiceRunTaskTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());

    profile_ = profile_manager_.CreateTestingProfile(
        "launchpad_test",
        {TestingProfile::TestingFactory{
            glic::GlicKeyedServiceFactory::GetInstance(),
            base::BindRepeating(
                &LaunchpadServiceRunTaskTest::CreateMockGlicService,
                base::Unretained(this))}});
    ASSERT_TRUE(profile_);

    mock_glic_service_ = static_cast<glic::MockGlicKeyedService*>(
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile_,
                                                           /*create=*/true));
    ASSERT_TRUE(mock_glic_service_);

    service_ = std::make_unique<LaunchpadService>(
        profile_, &mock_personal_context_service_,
        IdentityManagerFactory::GetForProfile(profile_));
  }

  content::BrowserTaskEnvironment task_environment_;
  std::optional<glic::GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_{std::in_place};
  glic::GlicProfileManager glic_profile_manager_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  personal_context::MockPersonalContextService mock_personal_context_service_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  raw_ptr<glic::MockGlicKeyedService> mock_glic_service_ = nullptr;
  std::unique_ptr<LaunchpadService> service_;

 private:
  std::unique_ptr<KeyedService> CreateMockGlicService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<glic::MockGlicKeyedService>>(
        profile, IdentityManagerFactory::GetForProfile(profile),
        profile_manager_.profile_manager(), &glic_profile_manager_,
        /*contextual_cueing_service=*/nullptr,
        /*actor_keyed_service=*/nullptr);
  }
};

TEST_F(LaunchpadServiceRunTaskTest, RunTask_InvokesGlicWithAutoSubmit) {
  testing::NiceMock<glic::MockGlicInstance> mock_instance;
  std::optional<glic::GlicInvokeOptions> captured_options;
  std::optional<glic::GlicInvokeWithAutoSubmitOptions>
      captured_auto_submit_options;
  EXPECT_CALL(
      *mock_glic_service_,
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .WillOnce([&](glic::InvokeWithAutoSubmitPasskey,
                    glic::GlicInvokeOptions options,
                    glic::GlicInvokeWithAutoSubmitOptions auto_submit_options) {
        captured_options = std::move(options);
        captured_auto_submit_options = std::move(auto_submit_options);
        return mock_instance.GetWeakPtr();
      });

  EXPECT_TRUE(service_->RunTask("Book apartment tour https://example.com/a",
                                &mock_browser_window_));

  ASSERT_TRUE(captured_options.has_value());
  EXPECT_EQ(captured_options->GetInvocationSource(),
            glic::mojom::InvocationSource::kContextHubAutoTodos);
  EXPECT_THAT(
      captured_options->prompts,
      testing::ElementsAre("Book apartment tour https://example.com/a"));
  EXPECT_EQ(captured_options->feature_mode,
            glic::mojom::FeatureMode::kActuation);
  EXPECT_THAT(captured_options->target.actuation_target,
              VariantWith<glic::mojom::ActuationTarget>(
                  glic::mojom::ActuationTarget::kAgentDecides));
  EXPECT_TRUE(std::holds_alternative<glic::NewConversation>(
      captured_options->target.conversation));
  const auto* surface =
      std::get_if<glic::DefaultSurface>(&captured_options->target.surface);
  ASSERT_TRUE(surface);
  EXPECT_EQ(surface->browser, &mock_browser_window_);

  ASSERT_TRUE(captured_auto_submit_options.has_value());
  EXPECT_TRUE(captured_auto_submit_options->show_panel);
}

TEST_F(LaunchpadServiceRunTaskTest, RunTask_FailsWhenInvocationRejected) {
  EXPECT_CALL(
      *mock_glic_service_,
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .WillOnce(testing::Return(glic::GlicInvocationHandle()));

  EXPECT_FALSE(
      service_->RunTask("Task: Reply to Alice", &mock_browser_window_));
}

TEST_F(LaunchpadServiceRunTaskTest, RunTask_FailsWhenPromptEmpty) {
  EXPECT_CALL(
      *mock_glic_service_,
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .Times(0);

  EXPECT_FALSE(service_->RunTask("", &mock_browser_window_));
}

TEST_F(LaunchpadServiceRunTaskTest, RunTask_FailsWhenGlicDisabledForProfile) {
  scoped_glic_bypass_.reset();
  EXPECT_CALL(
      *mock_glic_service_,
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .Times(0);

  EXPECT_FALSE(
      service_->RunTask("Task: Reply to Alice", &mock_browser_window_));
}

class LaunchpadServiceCanActOnWebTest : public testing::Test {
 protected:
  void Init(const std::vector<base::test::FeatureRef>& enabled,
            const std::vector<base::test::FeatureRef>& disabled,
            bool with_actor_keyed_service = true,
            bool bypass_glic_enablement = true) {
    feature_list_.InitWithFeatures(enabled, disabled);
    task_environment_.emplace();
    if (bypass_glic_enablement) {
      scoped_glic_bypass_.emplace();
    }
    glic_profile_manager_.emplace();
    profile_manager_.emplace(TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());
    with_actor_keyed_service_ = with_actor_keyed_service;
    profile_ = profile_manager_->CreateTestingProfile(
        "launchpad_actor_test",
        {TestingProfile::TestingFactory{
            glic::GlicKeyedServiceFactory::GetInstance(),
            base::BindRepeating(
                &LaunchpadServiceCanActOnWebTest::CreateMockGlicService,
                base::Unretained(this))}});
    ASSERT_TRUE(profile_);
  }

  // `feature_list_` must be initialized before `task_environment_` starts
  // worker threads and destroyed after `task_environment_` joins them.
  base::test::ScopedFeatureList feature_list_;
  std::optional<content::BrowserTaskEnvironment> task_environment_;
  std::optional<glic::GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_;
  std::optional<glic::GlicProfileManager> glic_profile_manager_;
  std::optional<TestingProfileManager> profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  bool with_actor_keyed_service_ = true;

 private:
  std::unique_ptr<KeyedService> CreateMockGlicService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<glic::MockGlicKeyedService>>(
        profile, IdentityManagerFactory::GetForProfile(profile),
        profile_manager_->profile_manager(), &glic_profile_manager_.value(),
        /*contextual_cueing_service=*/nullptr,
        with_actor_keyed_service_
            ? actor::ActorKeyedServiceFactory::GetActorKeyedService(profile)
            : nullptr);
  }
};

TEST_F(LaunchpadServiceCanActOnWebTest, ReturnsFalseWhenProfileNull) {
  feature_list_.InitAndEnableFeature(::features::kGlicActor);
  EXPECT_FALSE(LaunchpadService::CanActOnWeb(/*profile=*/nullptr));
}

TEST_F(LaunchpadServiceCanActOnWebTest, ReturnsFalseWhenFeatureDisabled) {
  Init(/*enabled=*/{}, /*disabled=*/{::features::kGlicActor});
  EXPECT_FALSE(LaunchpadService::CanActOnWeb(profile_));
}

TEST_F(LaunchpadServiceCanActOnWebTest,
       ReturnsFalseWhenGlicDisabledForProfile) {
  Init(/*enabled=*/{::features::kGlicActor}, /*disabled=*/{},
       /*with_actor_keyed_service=*/true, /*bypass_glic_enablement=*/false);
  EXPECT_FALSE(LaunchpadService::CanActOnWeb(profile_));
}

TEST_F(LaunchpadServiceCanActOnWebTest, ReturnsFalseWhenNoActorPolicyChecker) {
  Init(/*enabled=*/{::features::kGlicActor,
                    ::features::kGlicActorPolicyControlExemption},
       /*disabled=*/{}, /*with_actor_keyed_service=*/false);
  EXPECT_FALSE(LaunchpadService::CanActOnWeb(profile_));
}

TEST_F(LaunchpadServiceCanActOnWebTest, ReturnsTrueWhenPolicyCheckerAllows) {
  Init(/*enabled=*/{::features::kGlicActor,
                    ::features::kGlicActorPolicyControlExemption},
       /*disabled=*/{});
  EXPECT_TRUE(LaunchpadService::CanActOnWeb(profile_));
}

TEST_F(LaunchpadServiceCanActOnWebTest, ReturnsFalseWhenPolicyCheckerDenies) {
  Init(/*enabled=*/{::features::kGlicActor},
       /*disabled=*/{::features::kGlicActorPolicyControlExemption});
  EXPECT_FALSE(LaunchpadService::CanActOnWeb(profile_));
}

TEST_F(LaunchpadServiceTest, GenerateTasks_NotifiesObserversOnSuccess) {
  personal_context::proto::AutoTodosResponse expected_response;
  expected_response.mutable_last_generation_time()->set_seconds(1700000123);
  expected_response.mutable_last_generation_time()->set_nanos(250000000);
  auto* todo = expected_response.add_todos();
  todo->set_id("task_1");
  todo->set_title("Test Todo");

  const base::Time expected_generation_time = base::Time::UnixEpoch() +
                                              base::Seconds(1700000123) +
                                              base::Nanoseconds(250000000);

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(
        observer,
        OnTasksGenerationStateChanged(AllOf(
            Field(&TasksGenerationMetadata::is_generating, true),
            Field(&TasksGenerationMetadata::last_generation_time, std::nullopt),
            Field(&TasksGenerationMetadata::has_error, false))));
    EXPECT_CALL(
        observer,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))));
    EXPECT_CALL(observer,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::last_generation_time,
                                expected_generation_time),
                          Field(&TasksGenerationMetadata::has_error, false))));
  }

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_FALSE(service_.GetGenerationMetadata().is_generating);
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            expected_generation_time);
  EXPECT_FALSE(service_.GetGenerationMetadata().has_error);
}

TEST_F(LaunchpadServiceTest, GenerateTasks_NotifiesObserversOnEmptySuccess) {
  personal_context::proto::AutoTodosResponse expected_response;
  expected_response.mutable_last_generation_time()->set_seconds(1700000456);
  const base::Time expected_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000456);
  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer, OnTasksChanged(IsEmpty()));
    EXPECT_CALL(observer,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::last_generation_time,
                                expected_generation_time),
                          Field(&TasksGenerationMetadata::has_error, false))));
  }

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get()->empty());
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            expected_generation_time);
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_ClearsLastGenerationTimeWhenOmittedOrInvalid) {
  personal_context::proto::AutoTodosResponse valid_response;
  valid_response.add_todos()->set_id("task_1");
  valid_response.mutable_last_generation_time()->set_seconds(1700000100);
  const base::Time initial_time =
      base::Time::UnixEpoch() + base::Seconds(1700000100);

  personal_context::proto::AutoTodosResponse omitted_response;
  omitted_response.add_todos()->set_id("task_2");

  personal_context::proto::AutoTodosResponse zero_response;
  zero_response.mutable_last_generation_time()->set_seconds(0);
  zero_response.mutable_last_generation_time()->set_nanos(0);

  personal_context::proto::AutoTodosResponse invalid_nanos_response;
  invalid_nanos_response.mutable_last_generation_time()->set_seconds(
      1700000200);
  invalid_nanos_response.mutable_last_generation_time()->set_nanos(-1);

  personal_context::proto::AutoTodosResponse windows_epoch_response;
  windows_epoch_response.mutable_last_generation_time()->set_seconds(
      -11644473600);
  windows_epoch_response.mutable_last_generation_time()->set_nanos(0);

  personal_context::proto::AutoTodosResponse pre_windows_epoch_response;
  pre_windows_epoch_response.mutable_last_generation_time()->set_seconds(
      -11644473601);
  pre_windows_epoch_response.mutable_last_generation_time()->set_nanos(0);

  const std::pair<const char*, personal_context::proto::AutoTodosResponse>
      kClearingCases[] = {
          {"omitted", omitted_response},
          {"zero", zero_response},
          {"invalid_nanos", invalid_nanos_response},
          {"windows_epoch", windows_epoch_response},
          {"pre_windows_epoch", pre_windows_epoch_response},
      };

  auto serialize = [](const personal_context::proto::AutoTodosResponse& resp) {
    personal_context::proto::Any any;
    resp.SerializeToString(any.mutable_value());
    return any;
  };

  auto run_generate = [&]() {
    base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
        future;
    service_.GenerateTasks(future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
  };

  for (const auto& [name, clearing_response] : kClearingCases) {
    SCOPED_TRACE(name);
    EXPECT_CALL(
        mock_personal_context_service_,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     _, _, _))
        .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
            base::ok(serialize(valid_response)))))
        .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
            base::ok(serialize(clearing_response)))));

    // Seed a valid timestamp before each case so clearing is proven
    // independently.
    run_generate();
    ASSERT_EQ(service_.GetGenerationMetadata().last_generation_time,
              initial_time);

    run_generate();
    EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
              std::nullopt);
  }
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_ErrorPreservesPreviousLastGenerationTime) {
  personal_context::proto::AutoTodosResponse initial_response;
  initial_response.add_todos()->set_id("task_1");
  initial_response.mutable_last_generation_time()->set_seconds(1700000300);
  const base::Time initial_time =
      base::Time::UnixEpoch() + base::Seconds(1700000300);
  personal_context::proto::Any initial_any;
  initial_response.SerializeToString(initial_any.mutable_value());

  personal_context::ContextMemoryError expected_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  personal_context::proto::Any corrupted_any;
  corrupted_any.set_value("corrupted proto data");

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(initial_any)))))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(expected_error))))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(corrupted_any)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      initial_future;
  service_.GenerateTasks(initial_future.GetCallback());
  ASSERT_TRUE(initial_future.Get().has_value());
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            initial_time);

  // Fetch errors preserve the prior generation timestamp.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      error_future;
  service_.GenerateTasks(error_future.GetCallback());
  EXPECT_FALSE(error_future.Get().has_value());
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            initial_time);

  // Parse errors also preserve the prior generation timestamp.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      parse_error_future;
  service_.GenerateTasks(parse_error_future.GetCallback());
  EXPECT_FALSE(parse_error_future.Get().has_value());
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            initial_time);
}

TEST_F(LaunchpadServiceTest, GenerateTasks_NotifiesObserversOnError) {
  personal_context::ContextMemoryError expected_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(expected_error))));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(
        observer,
        OnTasksGenerationStateChanged(AllOf(
            Field(&TasksGenerationMetadata::is_generating, false),
            Field(&TasksGenerationMetadata::last_generation_time, std::nullopt),
            Field(&TasksGenerationMetadata::has_error, true))));
  }
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);
  EXPECT_FALSE(
      service_.GetGenerationMetadata().last_generation_time.has_value());
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_ConcurrentCallCoalescesAndDoesNotNotifyObserversAgain) {
  personal_context::FetchContextCallback saved_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(MoveArg<3>(&saved_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, true)))
      .Times(1);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future_1;
  service_.GenerateTasks(future_1.GetCallback());

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future_2;
  service_.GenerateTasks(future_2.GetCallback());
  EXPECT_FALSE(future_2.IsReady());

  testing::Mock::VerifyAndClearExpectations(&observer);

  const base::Time expected_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000700);
  EXPECT_CALL(observer, OnTasksChanged(SizeIs(1)));
  EXPECT_CALL(observer,
              OnTasksGenerationStateChanged(
                  AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                        Field(&TasksGenerationMetadata::last_generation_time,
                              expected_generation_time),
                        Field(&TasksGenerationMetadata::has_error, false))));

  personal_context::proto::AutoTodosResponse response;
  response.add_todos()->set_id("task_1");
  response.mutable_last_generation_time()->set_seconds(1700000700);
  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());
  std::move(saved_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(std::move(any_response))));
  ASSERT_TRUE(future_1.Get().has_value());
  ASSERT_TRUE(future_2.Get().has_value());
  EXPECT_EQ(future_2.Get()->size(), 1u);
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_StartsNewGenerationFromCompletionCallback) {
  personal_context::FetchContextCallback second_callback;
  personal_context::proto::AutoTodosResponse first_response;
  first_response.add_todos()->set_id("task_1");
  personal_context::proto::Any first_any;
  first_response.SerializeToString(first_any.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(std::move(first_any)))))
      .WillOnce(MoveArg<3>(&second_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)))
        .Times(1);
    EXPECT_CALL(observer, OnTasksChanged(SizeIs(1))).Times(1);
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, false)))
        .Times(1);
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)))
        .Times(1);
  }

  base::RunLoop run_loop;
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      second_future;
  service_.GenerateTasks(base::BindLambdaForTesting(
      [&](const std::optional<std::vector<LaunchpadTask>>& first_result) {
        ASSERT_TRUE(first_result.has_value());
        EXPECT_EQ(first_result->size(), 1u);
        service_.GenerateTasks(second_future.GetCallback());
        run_loop.Quit();
      }));
  run_loop.Run();
  EXPECT_TRUE(service_.IsGeneratingTasks());

  testing::Mock::VerifyAndClearExpectations(&observer);

  const base::Time second_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000800);
  EXPECT_CALL(observer, OnTasksChanged(SizeIs(1)));
  EXPECT_CALL(observer,
              OnTasksGenerationStateChanged(
                  AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                        Field(&TasksGenerationMetadata::last_generation_time,
                              second_generation_time),
                        Field(&TasksGenerationMetadata::has_error, false))));

  personal_context::proto::AutoTodosResponse second_response;
  second_response.add_todos()->set_id("task_2");
  second_response.mutable_last_generation_time()->set_seconds(1700000800);
  personal_context::proto::Any second_any;
  second_response.SerializeToString(second_any.mutable_value());
  std::move(second_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(std::move(second_any))));
  ASSERT_TRUE(second_future.Get().has_value());
  EXPECT_EQ(second_future.Get()->size(), 1u);
  EXPECT_FALSE(service_.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceTest, GenerateTasks_StartsRetryFromErrorCallback) {
  personal_context::ContextMemoryError expected_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);
  personal_context::FetchContextCallback second_callback;

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(expected_error))))
      .WillOnce(MoveArg<3>(&second_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(observer,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, true),
                          Field(&TasksGenerationMetadata::has_error, false))))
        .Times(1);
    EXPECT_CALL(observer,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::has_error, true))))
        .Times(1);
    EXPECT_CALL(observer,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, true),
                          Field(&TasksGenerationMetadata::has_error, false))))
        .Times(1);
  }
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);

  base::RunLoop run_loop;
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      retry_future;
  service_.GenerateTasks(base::BindLambdaForTesting(
      [&](const std::optional<std::vector<LaunchpadTask>>& first_result) {
        EXPECT_FALSE(first_result.has_value());
        service_.GenerateTasks(retry_future.GetCallback());
        run_loop.Quit();
      }));
  run_loop.Run();
  EXPECT_TRUE(service_.IsGeneratingTasks());
  EXPECT_FALSE(service_.GetGenerationMetadata().has_error);
  EXPECT_FALSE(retry_future.IsReady());

  testing::Mock::VerifyAndClearExpectations(&observer);

  const base::Time second_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000800);
  EXPECT_CALL(observer, OnTasksChanged(SizeIs(1)));
  EXPECT_CALL(observer,
              OnTasksGenerationStateChanged(
                  AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                        Field(&TasksGenerationMetadata::last_generation_time,
                              second_generation_time),
                        Field(&TasksGenerationMetadata::has_error, false))));

  personal_context::proto::AutoTodosResponse second_response;
  second_response.add_todos()->set_id("task_2");
  second_response.mutable_last_generation_time()->set_seconds(1700000800);
  personal_context::proto::Any second_any;
  second_response.SerializeToString(second_any.mutable_value());
  std::move(second_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(std::move(second_any))));
  ASSERT_TRUE(retry_future.Get().has_value());
  EXPECT_EQ(retry_future.Get()->size(), 1u);
  EXPECT_FALSE(service_.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_UpdatesCacheAndNotifiesObservers) {
  personal_context::proto::AutoTodosResponse response;
  auto* todo1 = response.add_todos();
  todo1->set_id("task_1");
  todo1->set_title("Task 1");
  todo1->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);
  auto* todo2 = response.add_todos();
  todo2->set_id("task_2");
  todo2->set_title("Task 2");
  todo2->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksChanged(ElementsAre(
                              AllOf(Field(&LaunchpadTask::id, "task_1"),
                                    Field(&LaunchpadTask::status,
                                          LaunchpadTask::Status::kCompleted)),
                              AllOf(Field(&LaunchpadTask::id, "task_2"),
                                    Field(&LaunchpadTask::status,
                                          LaunchpadTask::Status::kActive)))));
    ExpectMutateStatusSuccess(
        "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED);
    EXPECT_CALL(observer, OnTasksChanged(ElementsAre(
                              AllOf(Field(&LaunchpadTask::id, "task_1"),
                                    Field(&LaunchpadTask::status,
                                          LaunchpadTask::Status::kDismissed)),
                              AllOf(Field(&LaunchpadTask::id, "task_2"),
                                    Field(&LaunchpadTask::status,
                                          LaunchpadTask::Status::kActive)))));
    ExpectMutateStatusSuccess(
        "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED);
    EXPECT_CALL(observer, OnTasksChanged(ElementsAre(
                              AllOf(Field(&LaunchpadTask::id, "task_1"),
                                    Field(&LaunchpadTask::status,
                                          LaunchpadTask::Status::kActive)),
                              AllOf(Field(&LaunchpadTask::id, "task_2"),
                                    Field(&LaunchpadTask::status,
                                          LaunchpadTask::Status::kActive)))));
    ExpectMutateStatusSuccess(
        "task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE);
  }
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(0);

  base::test::TestFuture<bool> complete_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            complete_future.GetCallback());
  EXPECT_TRUE(complete_future.Get());

  // Re-applying the same status succeeds without broadcasting `OnTasksChanged`
  // or issuing a CMS mutation.
  base::test::TestFuture<bool> noop_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            noop_future.GetCallback());
  EXPECT_TRUE(noop_future.Get());

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  ASSERT_EQ(get_future.Get().size(), 2u);
  EXPECT_EQ(get_future.Get()[0].status, LaunchpadTask::Status::kCompleted);

  base::test::TestFuture<bool> dismiss_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            dismiss_future.GetCallback());
  EXPECT_TRUE(dismiss_future.Get());

  base::test::TestFuture<bool> active_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kActive,
                            active_future.GetCallback());
  EXPECT_TRUE(active_future.Get());
}

TEST_F(LaunchpadServiceTest, UpdateTaskStatus_AllowedWhileGenerating) {
  personal_context::proto::AutoTodosResponse initial_response;
  auto* initial_todo = initial_response.add_todos();
  initial_todo->set_id("task_1");
  initial_todo->set_title("Task 1");
  initial_todo->set_status(
      personal_context::proto::AutoTodoItem::STATUS_ACTIVE);
  personal_context::proto::Any initial_any;
  initial_response.SerializeToString(initial_any.mutable_value());

  personal_context::FetchContextCallback pending_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(initial_any)))))
      .WillOnce(MoveArg<3>(&pending_callback));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      initial_gen_future;
  service_.GenerateTasks(initial_gen_future.GetCallback());
  ASSERT_TRUE(initial_gen_future.Get().has_value());

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, true)));
  EXPECT_CALL(
      observer,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_1"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kCompleted)))));
  personal_context::MutateContextCallback mutate_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      MutateContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                    _, _, _))
      .WillOnce(MoveArg<3>(&mutate_callback));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      in_flight_gen_future;
  service_.GenerateTasks(in_flight_gen_future.GetCallback());
  ASSERT_TRUE(service_.IsGeneratingTasks());

  base::test::TestFuture<bool> mid_gen_update_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            mid_gen_update_future.GetCallback());
  ASSERT_TRUE(mutate_callback);
  EXPECT_FALSE(mid_gen_update_future.IsReady());

  base::test::TestFuture<std::vector<LaunchpadTask>> mid_get_future;
  service_.GetAllTasks(mid_get_future.GetCallback());
  ASSERT_EQ(mid_get_future.Get().size(), 1u);
  EXPECT_EQ(mid_get_future.Get()[0].status, LaunchpadTask::Status::kCompleted);

  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(&mock_personal_context_service_);

  // Completing generation replaces `tasks_store_` with the fresh tasks.
  EXPECT_CALL(
      observer,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_2"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kActive)))));
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, false)));

  personal_context::proto::AutoTodosResponse next_response;
  auto* next_todo = next_response.add_todos();
  next_todo->set_id("task_2");
  next_todo->set_title("Task 2");
  next_todo->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);
  personal_context::proto::Any next_any;
  next_response.SerializeToString(next_any.mutable_value());
  std::move(pending_callback)
      .Run(personal_context::FetchContextResult(base::ok(std::move(next_any))));
  ASSERT_TRUE(in_flight_gen_future.Get().has_value());

  // If the prior generation's in-flight CMS mutation subsequently fails, it
  // resolves its callback with `false` without rolling back the new task set.
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  std::move(mutate_callback)
      .Run(personal_context::MutateContextResult(base::unexpected(
          personal_context::ContextMemoryError::FromExecutionError(
              personal_context::ContextMemoryError::ExecutionError::
                  kGenericFailure))));
  EXPECT_FALSE(mid_gen_update_future.Get());

  EXPECT_CALL(
      observer,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_2"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kCompleted)))));
  ExpectMutateStatusSuccess(
      "task_2", personal_context::proto::AutoTodoItem::STATUS_COMPLETED);

  base::test::TestFuture<bool> post_gen_future;
  service_.UpdateTaskStatus("task_2", LaunchpadTask::Status::kCompleted,
                            post_gen_future.GetCallback());
  EXPECT_TRUE(post_gen_future.Get());
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_EmptyOrUnknownIdReturnsFalseWithoutNotifyingObservers) {
  personal_context::proto::AutoTodosResponse response;
  auto* todo = response.add_todos();
  todo->set_id("task_1");
  todo->set_title("Task 1");
  todo->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(0);
  EXPECT_CALL(mock_personal_context_service_, MutateContext(_, _, _, _))
      .Times(0);

  base::test::TestFuture<bool> empty_id_future;
  service_.UpdateTaskStatus("", LaunchpadTask::Status::kCompleted,
                            empty_id_future.GetCallback());
  EXPECT_FALSE(empty_id_future.Get());

  base::test::TestFuture<bool> missing_id_future;
  service_.UpdateTaskStatus("missing_task", LaunchpadTask::Status::kDismissed,
                            missing_id_future.GetCallback());
  EXPECT_FALSE(missing_id_future.Get());

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  ASSERT_EQ(get_future.Get().size(), 1u);
  EXPECT_EQ(get_future.Get()[0].status, LaunchpadTask::Status::kActive);
}

class LaunchpadServiceDeadlineMockTimeTest : public testing::Test {
 public:
  LaunchpadServiceDeadlineMockTimeTest()
      : service_(&profile_,
                 &mock_personal_context_service_,
                 identity_test_environment_.identity_manager()) {}
  ~LaunchpadServiceDeadlineMockTimeTest() override = default;

  void AdvanceToNoon20260615() {
    base::Time target_noon;
    ASSERT_TRUE(base::Time::FromLocalExploded(
        {.year = 2026, .month = 6, .day_of_month = 15, .hour = 12},
        &target_noon));
    ASSERT_GT(target_noon, base::Time::Now());
    task_environment_.AdvanceClock(target_noon - base::Time::Now());
  }

  void ExpectAutoTodosFetch(
      const personal_context::proto::AutoTodosResponse& response) {
    personal_context::proto::Any any_response;
    response.SerializeToString(any_response.mutable_value());
    EXPECT_CALL(
        mock_personal_context_service_,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     _, _, _))
        .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
            base::ok(std::move(any_response)))));
  }

 protected:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
  signin::IdentityTestEnvironment identity_test_environment_;
  personal_context::MockPersonalContextService mock_personal_context_service_;
  LaunchpadService service_;
};

TEST_F(LaunchpadServiceDeadlineMockTimeTest,
       ParsesDeadlinesAndFiltersExpiredItemsLocally) {
  // `TaskEnvironment::TimeSource::MOCK_TIME` starts `base::Time::Now()` at
  // `Time::UnixEpoch()` + uptime (1970). Advance to 2026-06-15 12:00:00 local
  // time so 2020 dates are in the past and +2h stays on the same local date.
  base::Time target_noon;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 6, .day_of_month = 15, .hour = 12},
      &target_noon));
  ASSERT_GT(target_noon, base::Time::Now());
  task_environment_.AdvanceClock(target_noon - base::Time::Now());

  const base::Time now = base::Time::Now();
  base::Time::Exploded local_now;
  now.LocalExplode(&local_now);
  ASSERT_TRUE(local_now.HasValidValues());

  personal_context::proto::AutoTodosResponse response;

  // 1. Active date deadline (today in local time) -> preserved all day.
  auto* todo_today = response.add_todos();
  todo_today->set_id("due_today");
  todo_today->set_title("Due Today");
  todo_today->mutable_deadline()->mutable_date()->set_year(local_now.year);
  todo_today->mutable_deadline()->mutable_date()->set_month(local_now.month);
  todo_today->mutable_deadline()->mutable_date()->set_day(
      local_now.day_of_month);

  // 2. Expired date deadline (year 2020) -> filtered out.
  auto* todo_past_date = response.add_todos();
  todo_past_date->set_id("past_date");
  todo_past_date->set_title("Past Date");
  todo_past_date->mutable_deadline()->mutable_date()->set_year(2020);
  todo_past_date->mutable_deadline()->mutable_date()->set_month(1);
  todo_past_date->mutable_deadline()->mutable_date()->set_day(1);

  // 3. Active time deadline (2 hours from now) -> preserved, then expires.
  const base::Time future_time = now + base::Hours(2);
  const base::TimeDelta since_unix = future_time - base::Time::UnixEpoch();
  const int64_t future_secs = since_unix.InSeconds();
  auto* todo_future_time = response.add_todos();
  todo_future_time->set_id("future_time");
  todo_future_time->set_title("Future Time");
  todo_future_time->mutable_deadline()->mutable_time()->set_seconds(
      future_secs);
  todo_future_time->mutable_deadline()->mutable_time()->set_nanos(0);

  // 4. Expired time deadline (1 second ago) -> filtered out.
  const base::Time past_time = now - base::Seconds(1);
  auto* todo_past_time = response.add_todos();
  todo_past_time->set_id("past_time");
  todo_past_time->set_title("Past Time");
  todo_past_time->mutable_deadline()->mutable_time()->set_seconds(
      (past_time - base::Time::UnixEpoch()).InSeconds());

  // 5. Invalid date deadline (Feb 30) -> task kept without deadline.
  auto* todo_invalid_date = response.add_todos();
  todo_invalid_date->set_id("invalid_date");
  todo_invalid_date->set_title("Invalid Date");
  todo_invalid_date->mutable_deadline()->mutable_date()->set_year(2026);
  todo_invalid_date->mutable_deadline()->mutable_date()->set_month(2);
  todo_invalid_date->mutable_deadline()->mutable_date()->set_day(30);

  // 6. Empty deadline oneof (DEADLINE_NOT_SET) -> task kept without deadline.
  auto* todo_empty_deadline = response.add_todos();
  todo_empty_deadline->set_id("empty_deadline");
  todo_empty_deadline->set_title("Empty Deadline");
  todo_empty_deadline->mutable_deadline();

  // 7. Invalid kTime deadline (seconds = 0, nanos = 0) -> task kept without
  // deadline.
  auto* todo_invalid_time = response.add_todos();
  todo_invalid_time->set_id("invalid_time");
  todo_invalid_time->set_title("Invalid Time");
  todo_invalid_time->mutable_deadline()->mutable_time()->set_seconds(0);
  todo_invalid_time->mutable_deadline()->mutable_time()->set_nanos(0);

  // 8. Completed and dismissed tasks with expired deadlines -> kept in cache
  // and returned until brought back to active.
  auto* todo_completed_expired = response.add_todos();
  todo_completed_expired->set_id("completed_expired");
  todo_completed_expired->set_title("Completed Expired");
  todo_completed_expired->set_status(
      personal_context::proto::AutoTodoItem::STATUS_COMPLETED);
  todo_completed_expired->mutable_deadline()->mutable_date()->set_year(2020);
  todo_completed_expired->mutable_deadline()->mutable_date()->set_month(1);
  todo_completed_expired->mutable_deadline()->mutable_date()->set_day(1);

  auto* todo_dismissed_expired = response.add_todos();
  todo_dismissed_expired->set_id("dismissed_expired");
  todo_dismissed_expired->set_title("Dismissed Expired");
  todo_dismissed_expired->set_status(
      personal_context::proto::AutoTodoItem::STATUS_DISMISSED);
  todo_dismissed_expired->mutable_deadline()->mutable_date()->set_year(2020);
  todo_dismissed_expired->mutable_deadline()->mutable_date()->set_month(1);
  todo_dismissed_expired->mutable_deadline()->mutable_date()->set_day(1);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());
  ASSERT_EQ(gen_future.Get()->size(), 7u);

  EXPECT_EQ((*gen_future.Get())[0].id, "due_today");
  ASSERT_TRUE((*gen_future.Get())[0].deadline.has_value());
  EXPECT_EQ(std::get<DeadlineDate>(*(*gen_future.Get())[0].deadline),
            (DeadlineDate{.year = local_now.year,
                          .month = local_now.month,
                          .day = local_now.day_of_month}));

  EXPECT_EQ((*gen_future.Get())[1].id, "future_time");
  ASSERT_TRUE((*gen_future.Get())[1].deadline.has_value());
  EXPECT_EQ(std::get<base::Time>(*(*gen_future.Get())[1].deadline),
            base::Time::UnixEpoch() + base::Seconds(future_secs));

  EXPECT_EQ((*gen_future.Get())[2].id, "invalid_date");
  EXPECT_FALSE((*gen_future.Get())[2].deadline.has_value());

  EXPECT_EQ((*gen_future.Get())[3].id, "empty_deadline");
  EXPECT_FALSE((*gen_future.Get())[3].deadline.has_value());

  EXPECT_EQ((*gen_future.Get())[4].id, "invalid_time");
  EXPECT_FALSE((*gen_future.Get())[4].deadline.has_value());

  EXPECT_EQ((*gen_future.Get())[5].id, "completed_expired");
  EXPECT_EQ((*gen_future.Get())[5].status, LaunchpadTask::Status::kCompleted);

  EXPECT_EQ((*gen_future.Get())[6].id, "dismissed_expired");
  EXPECT_EQ((*gen_future.Get())[6].status, LaunchpadTask::Status::kDismissed);

  // Advance 2 hours + 1 second from local noon (~14:00): `future_time` expires
  // locally in GetAllTasks(), while `due_today` (date-only) and non-active
  // tasks (`completed_expired`, `dismissed_expired`) stay visible.
  task_environment_.AdvanceClock(base::Hours(2) + base::Seconds(1));
  base::test::TestFuture<std::vector<LaunchpadTask>> after_time_future;
  service_.GetAllTasks(after_time_future.GetCallback());
  const std::vector<LaunchpadTask>& after_time = after_time_future.Get();
  EXPECT_THAT(after_time,
              testing::Contains(Field(&LaunchpadTask::id, "due_today")));
  EXPECT_THAT(after_time, testing::Not(testing::Contains(
                              Field(&LaunchpadTask::id, "future_time"))));
  EXPECT_THAT(after_time,
              testing::Contains(Field(&LaunchpadTask::id, "invalid_date")));
  EXPECT_THAT(after_time,
              testing::Contains(Field(&LaunchpadTask::id, "empty_deadline")));
  EXPECT_THAT(after_time,
              testing::Contains(Field(&LaunchpadTask::id, "invalid_time")));
  EXPECT_THAT(after_time, testing::Contains(
                              Field(&LaunchpadTask::id, "completed_expired")));
  EXPECT_THAT(after_time, testing::Contains(
                              Field(&LaunchpadTask::id, "dismissed_expired")));

  // Updating an active task filters expired active tasks from OnTasksChanged.
  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  service_.AddObserver(&observer);
  EXPECT_CALL(observer, OnTasksChanged(testing::Not(testing::Contains(
                            Field(&LaunchpadTask::id, "future_time")))));
  EXPECT_CALL(mock_personal_context_service_,
              MutateContext(
                  personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                  HasTaskStatusMutation(
                      "due_today",
                      personal_context::proto::AutoTodoItem::STATUS_COMPLETED),
                  _, _))
      .WillOnce(RunOnceCallback<3>(MutateSuccess()));
  base::test::TestFuture<bool> update_future;
  service_.UpdateTaskStatus("due_today", LaunchpadTask::Status::kCompleted,
                            update_future.GetCallback());
  EXPECT_TRUE(update_future.Get());

  // Bringing an expired completed task back to active hides it from
  // OnTasksChanged and GetAllTasks().
  EXPECT_CALL(observer, OnTasksChanged(testing::Not(testing::Contains(
                            Field(&LaunchpadTask::id, "completed_expired")))));
  EXPECT_CALL(
      mock_personal_context_service_,
      MutateContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                    HasTaskStatusMutation(
                        "completed_expired",
                        personal_context::proto::AutoTodoItem::STATUS_ACTIVE),
                    _, _))
      .WillOnce(RunOnceCallback<3>(MutateSuccess()));
  base::test::TestFuture<bool> reactivate_future;
  service_.UpdateTaskStatus("completed_expired", LaunchpadTask::Status::kActive,
                            reactivate_future.GetCallback());
  EXPECT_TRUE(reactivate_future.Get());
  service_.RemoveObserver(&observer);

  // Advance 25 hours so local calendar date is strictly past `due_today`.
  // `due_today` (completed) and `dismissed_expired` (dismissed) stay visible;
  // `completed_expired` is active and expired, so it remains hidden.
  task_environment_.AdvanceClock(base::Hours(25));
  base::test::TestFuture<std::vector<LaunchpadTask>> after_midnight_future;
  service_.GetAllTasks(after_midnight_future.GetCallback());
  EXPECT_THAT(after_midnight_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "due_today"),
                          Field(&LaunchpadTask::id, "invalid_date"),
                          Field(&LaunchpadTask::id, "empty_deadline"),
                          Field(&LaunchpadTask::id, "invalid_time"),
                          Field(&LaunchpadTask::id, "dismissed_expired")));
}

TEST_F(LaunchpadServiceDeadlineMockTimeTest,
       UpdateTaskStatus_RollbackFiltersNewlyExpiredActiveTask) {
  const base::Time deadline = base::Time::Now() + base::Hours(2);

  personal_context::proto::AutoTodosResponse response;
  auto* expiring_todo = response.add_todos();
  expiring_todo->set_id("expiring_task");
  expiring_todo->set_title("Expiring Task");
  expiring_todo->set_status(
      personal_context::proto::AutoTodoItem::STATUS_ACTIVE);
  expiring_todo->mutable_deadline()->mutable_time()->set_seconds(
      (deadline - base::Time::UnixEpoch()).InSeconds());

  auto* steady_todo = response.add_todos();
  steady_todo->set_id("steady_task");
  steady_todo->set_title("Steady Task");
  steady_todo->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  personal_context::MutateContextCallback mutate_callback;
  {
    testing::InSequence s;
    EXPECT_CALL(
        observer,
        OnTasksChanged(ElementsAre(
            TaskWithStatus("expiring_task", LaunchpadTask::Status::kCompleted),
            TaskWithStatus("steady_task", LaunchpadTask::Status::kActive))));
    EXPECT_CALL(
        mock_personal_context_service_,
        MutateContext(
            personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
            HasTaskStatusMutation(
                "expiring_task",
                personal_context::proto::AutoTodoItem::STATUS_COMPLETED),
            _, _))
        .WillOnce(MoveArg<3>(&mutate_callback));
    EXPECT_CALL(observer, OnTasksChanged(ElementsAre(TaskWithStatus(
                              "steady_task", LaunchpadTask::Status::kActive))));
  }

  base::test::TestFuture<bool> update_future;
  service_.UpdateTaskStatus("expiring_task", LaunchpadTask::Status::kCompleted,
                            update_future.GetCallback());
  ASSERT_TRUE(mutate_callback);

  // Advance past `expiring_task`'s deadline while the completion RPC is in
  // flight; rolling back to `kActive` on failure must filter it out.
  task_environment_.AdvanceClock(base::Hours(2) + base::Seconds(1));
  std::move(mutate_callback).Run(MutateFailure());
  EXPECT_FALSE(update_future.Get());

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  EXPECT_THAT(get_future.Get(),
              ElementsAre(TaskWithStatus("steady_task",
                                         LaunchpadTask::Status::kActive)));
}

TEST_F(LaunchpadServiceTest, UpdateTaskStatus_ObserverDestroyDropsCallback) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service->GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksChanged(_)).WillOnce([&]() {
    observation.Reset();
    service.reset();
  });
  EXPECT_CALL(mock_personal_context_service_, MutateContext(_, _, _, _))
      .Times(0);

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            MakeLifetimeTrackingCallback<bool>(
                                &callback_invoked, &callback_destroyed));

  EXPECT_FALSE(service);
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);
}

TEST_F(LaunchpadServiceTest, UpdateTaskStatus_RejectedInsideOnTasksChanged) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  base::test::TestFuture<bool> status_future;
  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer, OnTasksChanged(
                              ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
        .WillOnce([&]() {
          service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                                    status_future.GetCallback());
        });
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, false)));
  }

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());
  EXPECT_FALSE(status_future.Get());

  EXPECT_CALL(
      observer,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_1"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kDismissed)))));
  ExpectMutateStatusSuccess(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED);
  base::test::TestFuture<bool> post_notify_status_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            post_notify_status_future.GetCallback());
  EXPECT_TRUE(post_notify_status_future.Get());
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_NestedUpdateRejectedInsideStatusUpdateOnTasksChanged) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  base::test::TestFuture<bool> nested_status_future;
  EXPECT_CALL(
      observer,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_1"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kCompleted)))))
      .WillOnce([&]() {
        service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                                  nested_status_future.GetCallback());
      });
  ExpectMutateStatusSuccess(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED);

  base::test::TestFuture<bool> status_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            status_future.GetCallback());
  EXPECT_TRUE(status_future.Get());
  EXPECT_FALSE(nested_status_future.Get());

  EXPECT_CALL(
      observer,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_1"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kDismissed)))));
  ExpectMutateStatusSuccess(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED);
  base::test::TestFuture<bool> post_notify_status_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            post_notify_status_future.GetCallback());
  EXPECT_TRUE(post_notify_status_future.Get());
}

TEST_F(LaunchpadServiceTest,
       GenerateTasks_MultiObserverShutdownInOnTasksChangedSkipsLaterObserver) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  testing::StrictMock<MockLaunchpadServiceObserver> observer1;
  testing::StrictMock<MockLaunchpadServiceObserver> observer2;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation1(&observer1);
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation2(&observer2);
  observation1.Observe(&service_);
  observation2.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(observer1, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer2, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(
        observer1,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
        .WillOnce([&]() { service_.Shutdown(); });
  }

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service_.GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &callback_invoked, &callback_destroyed));
  EXPECT_FALSE(callback_invoked);
  EXPECT_TRUE(callback_destroyed);
}

TEST_F(
    LaunchpadServiceTest,
    GenerateTasks_MultiObserverReentrantGenerateTasksInOnTasksChangedStillNotifiesCommittedTasks) {
  personal_context::FetchContextCallback second_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(MoveArg<3>(&second_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer1;
  testing::StrictMock<MockLaunchpadServiceObserver> observer2;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation1(&observer1);
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation2(&observer2);
  observation1.Observe(&service_);
  observation2.Observe(&service_);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      first_future;
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      second_future;

  {
    testing::InSequence s;
    EXPECT_CALL(observer1, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer2, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(
        observer1,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
        .WillOnce(
            [&]() { service_.GenerateTasks(second_future.GetCallback()); });
    EXPECT_CALL(observer1, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer2, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(
        observer2,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))));
  }

  service_.GenerateTasks(first_future.GetCallback());
  ASSERT_TRUE(first_future.Get().has_value());
  EXPECT_THAT(*first_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_FALSE(second_future.IsReady());
  EXPECT_TRUE(service_.IsGeneratingTasks());

  testing::Mock::VerifyAndClearExpectations(&observer1);
  testing::Mock::VerifyAndClearExpectations(&observer2);

  {
    testing::InSequence s;
    EXPECT_CALL(
        observer1,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
    EXPECT_CALL(
        observer2,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
    EXPECT_CALL(observer1,
                OnTasksGenerationStateChanged(
                    Field(&TasksGenerationMetadata::is_generating, false)));
    EXPECT_CALL(observer2,
                OnTasksGenerationStateChanged(
                    Field(&TasksGenerationMetadata::is_generating, false)));
  }

  std::move(second_callback).Run(MakeTasksResult("task_2"));
  ASSERT_TRUE(second_future.Get().has_value());
  EXPECT_THAT(*second_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));

  EXPECT_CALL(
      observer1,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_2"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kDismissed)))));
  EXPECT_CALL(
      observer2,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_2"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kDismissed)))));
  ExpectMutateStatusSuccess(
      "task_2", personal_context::proto::AutoTodoItem::STATUS_DISMISSED);
  base::test::TestFuture<bool> post_notify_status_future;
  service_.UpdateTaskStatus("task_2", LaunchpadTask::Status::kDismissed,
                            post_notify_status_future.GetCallback());
  EXPECT_TRUE(post_notify_status_future.Get());
}

TEST_F(
    LaunchpadServiceTest,
    GenerateTasks_MultiObserverReentrantSyncGenerateTasksInOnTasksChangedSkipsStaleTasks) {
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));

  testing::StrictMock<MockLaunchpadServiceObserver> observer1;
  testing::StrictMock<MockLaunchpadServiceObserver> observer2;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation1(&observer1);
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation2(&observer2);
  observation1.Observe(&service_);
  observation2.Observe(&service_);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      first_future;
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      second_future;

  {
    testing::InSequence s;
    EXPECT_CALL(observer1, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer2, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(
        observer1,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
        .WillOnce(
            [&]() { service_.GenerateTasks(second_future.GetCallback()); });
    EXPECT_CALL(observer1, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer2, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(
        observer1,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
    EXPECT_CALL(
        observer2,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
    EXPECT_CALL(observer1,
                OnTasksGenerationStateChanged(
                    Field(&TasksGenerationMetadata::is_generating, false)));
    EXPECT_CALL(observer2,
                OnTasksGenerationStateChanged(
                    Field(&TasksGenerationMetadata::is_generating, false)));
  }

  service_.GenerateTasks(first_future.GetCallback());
  ASSERT_TRUE(first_future.Get().has_value());
  ASSERT_TRUE(second_future.Get().has_value());
  EXPECT_THAT(*second_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
  EXPECT_FALSE(service_.IsGeneratingTasks());

  EXPECT_CALL(
      observer1,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_2"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kCompleted)))));
  EXPECT_CALL(
      observer2,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_2"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kCompleted)))));
  ExpectMutateStatusSuccess(
      "task_2", personal_context::proto::AutoTodoItem::STATUS_COMPLETED);
  base::test::TestFuture<bool> post_notify_status_future;
  service_.UpdateTaskStatus("task_2", LaunchpadTask::Status::kCompleted,
                            post_notify_status_future.GetCallback());
  EXPECT_TRUE(post_notify_status_future.Get());
}

TEST_F(
    LaunchpadServiceTest,
    UpdateTaskStatus_MultiObserverReentrantGenerateTasksInOnTasksChangedStillNotifiesLaterObserver) {
  personal_context::FetchContextCallback retry_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(MoveArg<3>(&retry_callback));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      initial_future;
  service_.GenerateTasks(initial_future.GetCallback());
  ASSERT_TRUE(initial_future.Get().has_value());

  testing::StrictMock<MockLaunchpadServiceObserver> observer1;
  testing::StrictMock<MockLaunchpadServiceObserver> observer2;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation1(&observer1);
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation2(&observer2);
  observation1.Observe(&service_);
  observation2.Observe(&service_);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      retry_future;
  {
    testing::InSequence s;
    EXPECT_CALL(
        observer1,
        OnTasksChanged(ElementsAre(AllOf(
            Field(&LaunchpadTask::id, "task_1"),
            Field(&LaunchpadTask::status, LaunchpadTask::Status::kCompleted)))))
        .WillOnce(
            [&]() { service_.GenerateTasks(retry_future.GetCallback()); });
    EXPECT_CALL(observer1, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer2, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer2, OnTasksChanged(ElementsAre(AllOf(
                               Field(&LaunchpadTask::id, "task_1"),
                               Field(&LaunchpadTask::status,
                                     LaunchpadTask::Status::kCompleted)))));
  }
  ExpectMutateStatusSuccess(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED);

  base::test::TestFuture<bool> status_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            status_future.GetCallback());
  EXPECT_TRUE(status_future.Get());
  EXPECT_FALSE(retry_future.IsReady());
  EXPECT_TRUE(service_.IsGeneratingTasks());

  testing::Mock::VerifyAndClearExpectations(&observer1);
  testing::Mock::VerifyAndClearExpectations(&observer2);

  EXPECT_CALL(observer1,
              OnTasksGenerationStateChanged(
                  AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                        Field(&TasksGenerationMetadata::has_error, true))));
  EXPECT_CALL(observer2,
              OnTasksGenerationStateChanged(
                  AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                        Field(&TasksGenerationMetadata::has_error, true))));
  std::move(retry_callback).Run(MakeErrorResult());
  EXPECT_FALSE(retry_future.Get().has_value());

  EXPECT_CALL(
      observer1,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_1"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kDismissed)))));
  EXPECT_CALL(
      observer2,
      OnTasksChanged(ElementsAre(AllOf(
          Field(&LaunchpadTask::id, "task_1"),
          Field(&LaunchpadTask::status, LaunchpadTask::Status::kDismissed)))));
  ExpectMutateStatusSuccess(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED);
  base::test::TestFuture<bool> post_notify_status_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            post_notify_status_future.GetCallback());
  EXPECT_TRUE(post_notify_status_future.Get());
}

TEST_F(
    LaunchpadServiceTest,
    GenerateTasks_ServiceDestroyedInCompletionStateNotificationDropsCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                              &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::has_error, true))))
        .WillOnce([&]() {
          observation.Reset();
          service.reset();
        });
  }

  bool callback_invoked = false;
  bool callback_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &callback_invoked, &callback_destroyed));
  EXPECT_FALSE(service);
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_invoked);
}

TEST_F(
    LaunchpadServiceTest,
    GenerateTasks_MultiObserverReentrantGenerateTasksInStateChangedSkipsStaleNotification) {
  personal_context::FetchContextCallback second_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()))
      .WillOnce(MoveArg<3>(&second_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer1;
  testing::StrictMock<MockLaunchpadServiceObserver> observer2;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation1(&observer1);
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation2(&observer2);
  observation1.Observe(&service_);
  observation2.Observe(&service_);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      first_future;
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      second_future;

  {
    testing::InSequence s;
    EXPECT_CALL(observer1, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer2, OnTasksGenerationStateChanged(Field(
                               &TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(observer1,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::has_error, true))))
        .WillOnce(
            [&]() { service_.GenerateTasks(second_future.GetCallback()); });
    EXPECT_CALL(observer1,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, true),
                          Field(&TasksGenerationMetadata::has_error, false))));
    EXPECT_CALL(observer2,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, true),
                          Field(&TasksGenerationMetadata::has_error, false))));
  }

  service_.GenerateTasks(first_future.GetCallback());
  EXPECT_FALSE(first_future.Get().has_value());
  EXPECT_TRUE(service_.IsGeneratingTasks());

  testing::Mock::VerifyAndClearExpectations(&observer1);
  testing::Mock::VerifyAndClearExpectations(&observer2);

  {
    testing::InSequence s;
    EXPECT_CALL(
        observer1,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
    EXPECT_CALL(
        observer2,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
    EXPECT_CALL(observer1,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::has_error, false))));
    EXPECT_CALL(observer2,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::has_error, false))));
  }

  std::move(second_callback).Run(MakeTasksResult("task_2"));
  ASSERT_TRUE(second_future.Get().has_value());
  EXPECT_THAT(*second_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ServerFetchNotifiesObservers) {
  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback))
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  // Server fetch must not toggle `is_generating`, and should only notify
  // OnTasksChanged when fetched tasks are stored.
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(0);
  EXPECT_CALL(observer,
              OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))));

  base::test::TestFuture<std::vector<LaunchpadTask>> future;
  service_.GetAllTasks(future.GetCallback());
  ASSERT_TRUE(fetch_callback);
  std::move(fetch_callback).Run(MakeTasksResult("task_1"));
  EXPECT_THAT(future.Take(), ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  EXPECT_FALSE(service_.GetGenerationMetadata().has_error);
  EXPECT_FALSE(
      service_.GetGenerationMetadata().last_generation_time.has_value());

  // Failed server fetch after cooldown notifies observers with `has_error =
  // true` and returns preserved cached tasks.
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(
                            Field(&TasksGenerationMetadata::has_error, true)));
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ServerFetchUpdatesAndClearsLastGenerationTime) {
  const base::Time expected_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000950);

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(
          MakeTasksResult("task_1", expected_generation_time)))
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(
        observer,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))));
    EXPECT_CALL(observer,
                OnTasksGenerationStateChanged(
                    AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                          Field(&TasksGenerationMetadata::last_generation_time,
                                expected_generation_time),
                          Field(&TasksGenerationMetadata::has_error, false))));
  }

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      initial_future;
  service_.GetAllTasksWithMetadata(initial_future.GetCallback());
  EXPECT_THAT(initial_future.Get<0>(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_EQ(initial_future.Get<1>().last_generation_time,
            expected_generation_time);

  // Failed server fetch after cooldown preserves `last_generation_time` and
  // surfaces `has_error`.
  EXPECT_CALL(observer,
              OnTasksGenerationStateChanged(
                  AllOf(Field(&TasksGenerationMetadata::is_generating, false),
                        Field(&TasksGenerationMetadata::last_generation_time,
                              expected_generation_time),
                        Field(&TasksGenerationMetadata::has_error, true))));
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            expected_generation_time);
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);

  // Subsequent server fetch omitting `last_generation_time` clears it.
  {
    testing::InSequence s;
    EXPECT_CALL(
        observer,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
    EXPECT_CALL(
        observer,
        OnTasksGenerationStateChanged(AllOf(
            Field(&TasksGenerationMetadata::is_generating, false),
            Field(&TasksGenerationMetadata::last_generation_time, std::nullopt),
            Field(&TasksGenerationMetadata::has_error, false))));
  }

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            std::nullopt);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ServerFetchClearsPriorGenerationError) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_fresh")));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  EXPECT_FALSE(gen_future.Get().has_value());
  ASSERT_TRUE(service_.GetGenerationMetadata().has_error);

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(
        observer,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_fresh"))));
    EXPECT_CALL(
        observer,
        OnTasksGenerationStateChanged(AllOf(
            Field(&TasksGenerationMetadata::is_generating, false),
            Field(&TasksGenerationMetadata::last_generation_time, std::nullopt),
            Field(&TasksGenerationMetadata::has_error, false))));
  }

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service_.GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_THAT(get_future.Get<0>(),
              ElementsAre(Field(&LaunchpadTask::id, "task_fresh")));
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_FALSE(get_future.Get<1>().has_error);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ReentrantGenerateTasksInOnTasksChangedSkipsDuplicateState) {
  personal_context::FetchContextCallback generate_callback;
  const base::Time fetch_time =
      base::Time::UnixEpoch() + base::Seconds(1700001000);
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1", fetch_time)));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&generate_callback));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksChanged(
                              ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
        .WillOnce([&]() { service_.GenerateTasks(gen_future.GetCallback()); });
    EXPECT_CALL(
        observer,
        OnTasksGenerationStateChanged(AllOf(
            Field(&TasksGenerationMetadata::is_generating, true),
            Field(&TasksGenerationMetadata::last_generation_time, fetch_time),
            Field(&TasksGenerationMetadata::has_error, false))))
        .Times(1);
  }

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service_.GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_THAT(get_future.Get<0>(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_TRUE(get_future.Get<1>().is_generating);
  ASSERT_TRUE(generate_callback);

  EXPECT_CALL(observer,
              OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_2"))));
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, false)));
  std::move(generate_callback).Run(MakeTasksResult("task_2"));
  ASSERT_TRUE(gen_future.Get().has_value());
}

TEST_F(
    LaunchpadServiceCooldownEnabledTest,
    GetAllTasks_ReentrantSynchronousFailureInOnTasksChangedSkipsDuplicateState) {
  const base::Time fetch_time =
      base::Time::UnixEpoch() + base::Seconds(1700001000);
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1", fetch_time)));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksChanged(
                              ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
        .WillOnce([&]() { service_.GenerateTasks(gen_future.GetCallback()); });
    EXPECT_CALL(
        observer,
        OnTasksGenerationStateChanged(AllOf(
            Field(&TasksGenerationMetadata::is_generating, true),
            Field(&TasksGenerationMetadata::last_generation_time, fetch_time),
            Field(&TasksGenerationMetadata::has_error, false))))
        .Times(1);
    EXPECT_CALL(
        observer,
        OnTasksGenerationStateChanged(AllOf(
            Field(&TasksGenerationMetadata::is_generating, false),
            Field(&TasksGenerationMetadata::last_generation_time, fetch_time),
            Field(&TasksGenerationMetadata::has_error, true))))
        .Times(1);
  }

  base::test::TestFuture<const std::vector<LaunchpadTask>&,
                         const TasksGenerationMetadata&>
      get_future;
  service_.GetAllTasksWithMetadata(get_future.GetCallback());
  EXPECT_THAT(get_future.Get<0>(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_TRUE(get_future.Get<1>().has_error);
  EXPECT_FALSE(gen_future.Get().has_value());
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_UpdateTaskStatusRejectedInsideOnTasksChanged) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  base::test::TestFuture<bool> status_future;
  EXPECT_CALL(observer,
              OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_1"))))
      .WillOnce([&]() {
        service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                                  status_future.GetCallback());
      });

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(AllOf(Field(&LaunchpadTask::id, "task_1"),
                                Field(&LaunchpadTask::status,
                                      LaunchpadTask::Status::kActive))));
  EXPECT_FALSE(status_future.Get());
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ServiceDestroyedInFirstCallbackDropsRemainingCallbacks) {
  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));

  bool first_invoked = false;
  bool second_invoked = false;
  bool second_destroyed = false;
  service->GetAllTasks(
      base::BindLambdaForTesting([&](std::vector<LaunchpadTask>) {
        first_invoked = true;
        service.reset();
      }));
  service->GetAllTasks(MakeLifetimeTrackingCallback<std::vector<LaunchpadTask>>(
      &second_invoked, &second_destroyed));
  ASSERT_TRUE(fetch_callback);

  std::move(fetch_callback).Run(MakeTasksResult("task_1"));
  EXPECT_FALSE(service);
  EXPECT_TRUE(first_invoked);
  EXPECT_TRUE(second_destroyed);
  EXPECT_FALSE(second_invoked);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       UpdateTaskStatus_AllowedWhileFetching) {
  personal_context::FetchContextCallback fetch_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(MoveArg<3>(&fetch_callback));

  // Populate cache, then advance past cooldown to enter `kFetching`.
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  task_environment_.FastForwardBy(base::Minutes(3));

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  // Local status mutations are allowed while an async server fetch is in
  // flight, and in-flight CMS writes complete without rolling back the new
  // task set if the fetch replaces `tasks_store_`.
  personal_context::MutateContextCallback mutate_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      MutateContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                    _, _, _))
      .WillOnce(MoveArg<3>(&mutate_callback));

  base::test::TestFuture<bool> mid_fetch_update_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            mid_fetch_update_future.GetCallback());
  ASSERT_TRUE(mutate_callback);
  EXPECT_FALSE(mid_fetch_update_future.IsReady());

  std::move(fetch_callback).Run(MakeTasksResult("task_2"));
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));

  std::move(mutate_callback)
      .Run(personal_context::MutateContextResult(
          base::ok(personal_context::proto::Any())));
  EXPECT_TRUE(mid_fetch_update_future.Get());

  ExpectMutateStatusSuccess(
      "task_2", personal_context::proto::AutoTodoItem::STATUS_COMPLETED);
  base::test::TestFuture<bool> post_fetch_update_future;
  service_.UpdateTaskStatus("task_2", LaunchpadTask::Status::kCompleted,
                            post_fetch_update_future.GetCallback());
  EXPECT_TRUE(post_fetch_update_future.Get());
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GenerateTasks_SupersedingFetchDestructionResolvesWaitingReaders) {
  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&fetch_callback));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::FetchContextCallback callback) {
        // Mirrors PersonalContextManager destroying the prior fetcher's
        // callback synchronously when starting a new fetch for the same
        // feature.
        fetch_callback.Reset();
        generate_callback = std::move(callback);
      });

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  EXPECT_FALSE(fetch_callback);
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(generate_callback);

  std::move(generate_callback).Run(MakeTasksResult("task_new"));
  ASSERT_TRUE(gen_future.Get().has_value());
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "task_new")));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_ParseErrorPreservesCacheAndMetadataAndAllowsRetry) {
  const base::Time initial_time =
      base::Time::UnixEpoch() + base::Seconds(1700001100);
  personal_context::proto::Any corrupted_any;
  corrupted_any.set_value("corrupted proto data");

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1", initial_time)))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(corrupted_any))))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            initial_time);

  // Parse error after cooldown preserves cached tasks and timestamp, sets
  // `has_error`, and allows an immediate retry.
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_EQ(service_.GetGenerationMetadata().last_generation_time,
            initial_time);
  EXPECT_TRUE(service_.GetGenerationMetadata().has_error);

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
  EXPECT_FALSE(service_.GetGenerationMetadata().has_error);
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GenerateTasks_FailureDoesNotResetFetchCooldown) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  task_environment_.FastForwardBy(base::Minutes(2));
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  EXPECT_FALSE(gen_future.Get().has_value());

  // Only 1 more minute is needed to reach 3 minutes since the initial fetch.
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_2")));
}

TEST_F(LaunchpadServiceDeadlineMockTimeTest,
       ExpirationTimerDropsExpiredTasksForObservers) {
  AdvanceToNoon20260615();
  const base::Time now = base::Time::Now();

  personal_context::proto::AutoTodosResponse response;
  auto* timed_todo = response.add_todos();
  timed_todo->set_id("timed_task");
  timed_todo->set_title("Timed Task");
  timed_todo->mutable_deadline()->mutable_time()->set_seconds(
      (now + base::Minutes(5) - base::Time::UnixEpoch()).InSeconds());
  ExpectAutoTodosFetch(response);

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  service_.AddObserver(&observer);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());
  ASSERT_EQ(gen_future.Get()->size(), 1u);

  // Before the 5-minute expiration, the service expiration timer does not
  // fire for UI countdown ticks.
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  task_environment_.FastForwardBy(base::Minutes(4));
  testing::Mock::VerifyAndClearExpectations(&observer);

  // At 5 minutes, the task expires and is pushed as removed.
  EXPECT_CALL(observer, OnTasksChanged(IsEmpty()));
  task_environment_.FastForwardBy(base::Minutes(1));

  service_.RemoveObserver(&observer);
}

TEST_F(LaunchpadServiceDeadlineMockTimeTest,
       CooldownFetchSchedulesExpirationTimer) {
  base::test::ScopedFeatureList cooldown_features;
  cooldown_features.InitAndEnableFeatureWithParameters(
      features::kLaunchpad,
      {{features::kEnableFetchTasksCooldown.name, "true"}});

  AdvanceToNoon20260615();
  const base::Time now = base::Time::Now();

  personal_context::proto::AutoTodosResponse response;
  auto* timed_todo = response.add_todos();
  timed_todo->set_id("fetched_timed_task");
  timed_todo->set_title("Fetched Timed Task");
  timed_todo->mutable_deadline()->mutable_time()->set_seconds(
      (now + base::Minutes(5) - base::Time::UnixEpoch()).InSeconds());
  ExpectAutoTodosFetch(response);

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  service_.AddObserver(&observer);

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service_.GetAllTasks(get_future.GetCallback());
  ASSERT_EQ(get_future.Get().size(), 1u);

  // At 5 minutes, the expiration timer armed by the cooldown fetch fires.
  EXPECT_CALL(observer, OnTasksChanged(IsEmpty()));
  task_environment_.FastForwardBy(base::Minutes(5));

  service_.RemoveObserver(&observer);
}

TEST_F(LaunchpadServiceDeadlineMockTimeTest,
       ExpirationTimerLifecycleAddRemoveUpdateMultipleAndShutdown) {
  AdvanceToNoon20260615();
  const base::Time now = base::Time::Now();

  personal_context::proto::AutoTodosResponse response;
  auto* first = response.add_todos();
  first->set_id("first");
  first->set_title("First");
  first->mutable_deadline()->mutable_time()->set_seconds(
      (now + base::Minutes(5) - base::Time::UnixEpoch()).InSeconds());
  auto* second = response.add_todos();
  second->set_id("second");
  second->set_title("Second");
  second->mutable_deadline()->mutable_time()->set_seconds(
      (now + base::Minutes(10) - base::Time::UnixEpoch()).InSeconds());
  ExpectAutoTodosFetch(response);

  // Generate tasks before any observer is attached.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  // 1. AddObserver() arms the timer for existing tasks in `tasks_store_`.
  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  service_.AddObserver(&observer);

  // 2. Completing `first` re-arms the timer for `second` (at +10m).
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(1);
  EXPECT_CALL(
      mock_personal_context_service_,
      MutateContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasTaskStatusMutation(
              "first", personal_context::proto::AutoTodoItem::STATUS_COMPLETED),
          _, _))
      .WillOnce(RunOnceCallback<3>(MutateSuccess()));
  base::test::TestFuture<bool> complete_future;
  service_.UpdateTaskStatus("first", LaunchpadTask::Status::kCompleted,
                            complete_future.GetCallback());
  EXPECT_TRUE(complete_future.Get());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // At +5m (`first`'s original deadline), nothing fires because `first` is
  // completed and `second` expires at +10m.
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  task_environment_.FastForwardBy(base::Minutes(5));
  testing::Mock::VerifyAndClearExpectations(&observer);

  // 3. RemoveObserver() stops the timer when the last observer detaches.
  service_.RemoveObserver(&observer);
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  task_environment_.FastForwardBy(base::Minutes(5));
  testing::Mock::VerifyAndClearExpectations(&observer);

  // 4. Multiple active tasks + Shutdown(): re-generate with two active tasks,
  // expire the first, verify re-arm for the second, then verify Shutdown()
  // stops the armed timer.
  const base::Time t2 = base::Time::Now();
  personal_context::proto::AutoTodosResponse response2;
  auto* t2_first = response2.add_todos();
  t2_first->set_id("t2_first");
  t2_first->set_title("T2 First");
  t2_first->mutable_deadline()->mutable_time()->set_seconds(
      (t2 + base::Minutes(3) - base::Time::UnixEpoch()).InSeconds());
  auto* t2_second = response2.add_todos();
  t2_second->set_id("t2_second");
  t2_second->set_title("T2 Second");
  t2_second->mutable_deadline()->mutable_time()->set_seconds(
      (t2 + base::Minutes(8) - base::Time::UnixEpoch()).InSeconds());
  ExpectAutoTodosFetch(response2);

  service_.AddObserver(&observer);
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future2;
  service_.GenerateTasks(gen_future2.GetCallback());
  ASSERT_TRUE(gen_future2.Get().has_value());

  // First expires at +3m, re-arming for `t2_second` at +8m.
  EXPECT_CALL(
      observer,
      OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "t2_second"))));
  task_environment_.FastForwardBy(base::Minutes(3));
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Shutdown() stops the armed timer before `t2_second` expires.
  service_.Shutdown();
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  task_environment_.FastForwardBy(base::Minutes(10));
  service_.RemoveObserver(&observer);
}

TEST_F(LaunchpadServiceDeadlineMockTimeTest,
       ExpirationTimerMidnightAndMultiObserver) {
  AdvanceToNoon20260615();

  personal_context::proto::AutoTodosResponse response;
  auto* date_todo = response.add_todos();
  date_todo->set_id("due_today");
  date_todo->set_title("Due Today");
  date_todo->mutable_deadline()->mutable_date()->set_year(2026);
  date_todo->mutable_deadline()->mutable_date()->set_month(6);
  date_todo->mutable_deadline()->mutable_date()->set_day(15);
  ExpectAutoTodosFetch(response);

  testing::NiceMock<MockLaunchpadServiceObserver> observer1;
  testing::NiceMock<MockLaunchpadServiceObserver> observer2;
  service_.AddObserver(&observer1);
  service_.AddObserver(&observer2);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());
  ASSERT_EQ(gen_future.Get()->size(), 1u);

  // Detaching one of two observers leaves `deadline_timer_` armed for the
  // remaining observer until local midnight.
  service_.RemoveObserver(&observer1);
  EXPECT_CALL(observer1, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(observer2, OnTasksChanged(_)).Times(0);
  task_environment_.FastForwardBy(base::Hours(11));
  testing::Mock::VerifyAndClearExpectations(&observer1);
  testing::Mock::VerifyAndClearExpectations(&observer2);

  // Crossing local midnight expires `due_today` and notifies `observer2`.
  EXPECT_CALL(observer1, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(observer2, OnTasksChanged(IsEmpty()));
  task_environment_.FastForwardBy(base::Hours(1));

  service_.RemoveObserver(&observer2);
}

TEST_F(LaunchpadServiceDeadlineMockTimeTest,
       AddObserverWithPreExpiredTasksAndPostShutdown) {
  AdvanceToNoon20260615();
  const base::Time now = base::Time::Now();

  // Generate one task expiring in +2m and another expiring in +7m without an
  // attached observer.
  personal_context::proto::AutoTodosResponse response;
  auto* soon_todo = response.add_todos();
  soon_todo->set_id("soon_task");
  soon_todo->set_title("Soon Task");
  soon_todo->mutable_deadline()->mutable_time()->set_seconds(
      (now + base::Minutes(2) - base::Time::UnixEpoch()).InSeconds());
  auto* later_todo = response.add_todos();
  later_todo->set_id("later_task");
  later_todo->set_title("Later Task");
  later_todo->mutable_deadline()->mutable_time()->set_seconds(
      (now + base::Minutes(7) - base::Time::UnixEpoch()).InSeconds());
  ExpectAutoTodosFetch(response);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  // Advance +3m so `soon_task` is already expired in `tasks_store_` while
  // `later_task` still has 4m remaining.
  task_environment_.FastForwardBy(base::Minutes(3));

  // AddObserver() ignores the pre-expired `soon_task` and arms for `later_task`
  // at +4m.
  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  service_.AddObserver(&observer);

  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  task_environment_.FastForwardBy(base::Minutes(3));
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer, OnTasksChanged(IsEmpty()));
  task_environment_.FastForwardBy(base::Minutes(1));
  testing::Mock::VerifyAndClearExpectations(&observer);
  service_.RemoveObserver(&observer);

  // AddObserver() after Shutdown() with future tasks in `tasks_store_` is a
  // no-op and does not arm `deadline_timer_`.
  const base::Time t2 = base::Time::Now();
  personal_context::proto::AutoTodosResponse response2;
  auto* post_shutdown_todo = response2.add_todos();
  post_shutdown_todo->set_id("post_shutdown");
  post_shutdown_todo->set_title("Post Shutdown");
  post_shutdown_todo->mutable_deadline()->mutable_time()->set_seconds(
      (t2 + base::Minutes(5) - base::Time::UnixEpoch()).InSeconds());
  ExpectAutoTodosFetch(response2);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future2;
  service_.GenerateTasks(gen_future2.GetCallback());
  ASSERT_TRUE(gen_future2.Get().has_value());

  service_.Shutdown();
  service_.AddObserver(&observer);
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  task_environment_.FastForwardBy(base::Minutes(10));
  service_.RemoveObserver(&observer);
}

TEST_F(LaunchpadServiceTest, UpdateTaskStatus_UpdatesCacheBeforeCmsResponds) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  personal_context::MutateContextCallback saved_mutate_callback;
  EXPECT_CALL(observer, OnTasksChanged(ElementsAre(TaskWithStatus(
                            "task_1", LaunchpadTask::Status::kCompleted))))
      .Times(1);
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &saved_mutate_callback);

  base::test::TestFuture<bool> update_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            update_future.GetCallback());

  // Local cache and observers reflect the update immediately while CMS is in
  // flight.
  EXPECT_FALSE(update_future.IsReady());
  ASSERT_TRUE(saved_mutate_callback);
  EXPECT_THAT(
      GetCachedTasks(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kCompleted)));

  // Resolving CMS with success completes the callback without a redundant
  // `OnTasksChanged` broadcast.
  std::move(saved_mutate_callback).Run(MutateSuccess());
  EXPECT_TRUE(update_future.Get());
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_RollsBackCacheAndNotifiesObserversOnCmsError) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE},
             {"task_2", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(observer,
                OnTasksChanged(ElementsAre(
                    TaskWithStatus("task_1", LaunchpadTask::Status::kCompleted),
                    TaskWithStatus("task_2", LaunchpadTask::Status::kActive))));
    ExpectMutateStatus("task_1",
                       personal_context::proto::AutoTodoItem::STATUS_COMPLETED)
        .WillOnce(RunOnceCallback<3>(MutateFailure()));
    EXPECT_CALL(observer,
                OnTasksChanged(ElementsAre(
                    TaskWithStatus("task_1", LaunchpadTask::Status::kActive),
                    TaskWithStatus("task_2", LaunchpadTask::Status::kActive))));
  }

  base::test::TestFuture<bool> update_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            update_future.GetCallback());
  EXPECT_FALSE(update_future.Get());
  EXPECT_THAT(
      GetCachedTasks(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kActive),
                  TaskWithStatus("task_2", LaunchpadTask::Status::kActive)));
}

TEST_F(LaunchpadServiceTest, UpdateTaskStatus_ShutdownDropsInFlightMutation) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});
  DisallowUnexpectedMutations();

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  personal_context::MutateContextCallback saved_mutate_callback;
  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnTasksChanged(ElementsAre(TaskWithStatus(
                              "task_1", LaunchpadTask::Status::kCompleted))));
    EXPECT_CALL(observer, OnTasksChanged(ElementsAre(TaskWithStatus(
                              "task_1", LaunchpadTask::Status::kDismissed))));
  }
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &saved_mutate_callback);

  bool update_invoked = false;
  bool update_destroyed = false;
  service_.UpdateTaskStatus(
      "task_1", LaunchpadTask::Status::kCompleted,
      MakeLifetimeTrackingCallback<bool>(&update_invoked, &update_destroyed));
  ASSERT_TRUE(saved_mutate_callback);

  bool queued_invoked = false;
  bool queued_destroyed = false;
  service_.UpdateTaskStatus(
      "task_1", LaunchpadTask::Status::kDismissed,
      MakeLifetimeTrackingCallback<bool>(&queued_invoked, &queued_destroyed));

  service_.Shutdown();
  EXPECT_TRUE(update_destroyed);
  EXPECT_FALSE(update_invoked);
  EXPECT_TRUE(queued_destroyed);
  EXPECT_FALSE(queued_invoked);

  // A late CMS failure after Shutdown() must neither roll back, notify
  // observers, nor dispatch follow-ups.
  std::move(saved_mutate_callback).Run(MutateFailure());
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_SerializesSameTaskAndCoalescesRapidUpdates) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE},
             {"task_2", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});
  DisallowUnexpectedMutations();

  personal_context::MutateContextCallback task1_first_cb;
  personal_context::MutateContextCallback task1_second_cb;
  personal_context::MutateContextCallback task2_cb;
  {
    testing::InSequence s;
    ExpectDeferredMutateStatus(
        "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
        &task1_first_cb);
    ExpectDeferredMutateStatus(
        "task_2", personal_context::proto::AutoTodoItem::STATUS_DISMISSED,
        &task2_cb);
    // Intermediate `kActive` is coalesced; only `kDismissed` is dispatched.
    ExpectDeferredMutateStatus(
        "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED,
        &task1_second_cb);
  }

  base::test::TestFuture<bool> first_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            first_future.GetCallback());
  ASSERT_TRUE(task1_first_cb);

  base::test::TestFuture<bool> undo_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kActive,
                            undo_future.GetCallback());
  base::test::TestFuture<bool> dismiss_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            dismiss_future.GetCallback());
  EXPECT_FALSE(task1_second_cb);

  // Distinct tasks mutate in parallel.
  base::test::TestFuture<bool> task2_future;
  service_.UpdateTaskStatus("task_2", LaunchpadTask::Status::kDismissed,
                            task2_future.GetCallback());
  ASSERT_TRUE(task2_cb);

  std::move(task1_first_cb).Run(MutateSuccess());
  EXPECT_TRUE(first_future.Get());
  EXPECT_FALSE(undo_future.IsReady());
  EXPECT_FALSE(dismiss_future.IsReady());
  ASSERT_TRUE(task1_second_cb);

  std::move(task1_second_cb).Run(MutateSuccess());
  std::move(task2_cb).Run(MutateSuccess());
  EXPECT_TRUE(undo_future.Get());
  EXPECT_TRUE(dismiss_future.Get());
  EXPECT_TRUE(task2_future.Get());
  EXPECT_THAT(
      GetCachedTasks(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kDismissed),
                  TaskWithStatus("task_2", LaunchpadTask::Status::kDismissed)));
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_RapidUndoAfterFailedFirstMutationSkipsRedundantRpc) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});
  DisallowUnexpectedMutations();

  personal_context::MutateContextCallback first_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &first_cb);

  base::test::TestFuture<bool> complete_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            complete_future.GetCallback());
  ASSERT_TRUE(first_cb);

  base::test::TestFuture<bool> undo_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kActive,
                            undo_future.GetCallback());

  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);

  std::move(first_cb).Run(MutateFailure());
  EXPECT_FALSE(complete_future.Get());
  EXPECT_TRUE(undo_future.Get());
  EXPECT_THAT(GetCachedTasks(), ElementsAre(TaskWithStatus(
                                    "task_1", LaunchpadTask::Status::kActive)));

  // Verify the in-flight entry was erased so subsequent updates still dispatch.
  observation.Reset();
  ExpectMutateStatusSuccess(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED);
  base::test::TestFuture<bool> next_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            next_future.GetCallback());
  EXPECT_TRUE(next_future.Get());
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_FollowUpFailureRollsBackToLastConfirmedStatus) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});
  DisallowUnexpectedMutations();

  personal_context::MutateContextCallback first_cb;
  personal_context::MutateContextCallback second_cb;
  {
    testing::InSequence s;
    ExpectDeferredMutateStatus(
        "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
        &first_cb);
    ExpectDeferredMutateStatus(
        "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED,
        &second_cb);
  }

  base::test::TestFuture<bool> complete_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            complete_future.GetCallback());
  ASSERT_TRUE(first_cb);

  base::test::TestFuture<bool> dismiss_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            dismiss_future.GetCallback());

  std::move(first_cb).Run(MutateSuccess());
  EXPECT_TRUE(complete_future.Get());
  ASSERT_TRUE(second_cb);

  std::move(second_cb).Run(MutateFailure());
  EXPECT_FALSE(dismiss_future.Get());
  EXPECT_THAT(
      GetCachedTasks(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kCompleted)));
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_DuplicateInFlightStatusWaitsForCmsResult) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});
  DisallowUnexpectedMutations();

  personal_context::MutateContextCallback first_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &first_cb);

  base::test::TestFuture<bool> first_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            first_future.GetCallback());
  ASSERT_TRUE(first_cb);

  base::test::TestFuture<bool> duplicate_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            duplicate_future.GetCallback());
  EXPECT_FALSE(duplicate_future.IsReady());

  std::move(first_cb).Run(MutateFailure());
  EXPECT_FALSE(first_future.Get());
  EXPECT_FALSE(duplicate_future.Get());
  EXPECT_THAT(GetCachedTasks(), ElementsAre(TaskWithStatus(
                                    "task_1", LaunchpadTask::Status::kActive)));
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_StaleFailureAfterGenerateTasksDoesNotRollbackNewTasks) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});
  DisallowUnexpectedMutations();

  personal_context::MutateContextCallback stale_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &stale_cb);

  base::test::TestFuture<bool> active_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            active_future.GetCallback());
  ASSERT_TRUE(stale_cb);

  base::test::TestFuture<bool> queued_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            queued_future.GetCallback());

  // Failed generation must not invalidate in-flight mutations; successful
  // generation replaces `"task_1"` with server-confirmed `kDismissed` (distinct
  // from stale rollback target `kActive`), while letting the in-flight CMS
  // mutation and coalesced follow-up finish without rolling back the new
  // task set on failure.
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult(
          "task_1", /*last_generation_time=*/std::nullopt,
          personal_context::proto::AutoTodoItem::STATUS_DISMISSED)));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      failed_gen_future;
  service_.GenerateTasks(failed_gen_future.GetCallback());
  EXPECT_FALSE(failed_gen_future.Get().has_value());
  EXPECT_FALSE(active_future.IsReady());
  EXPECT_FALSE(queued_future.IsReady());

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      ok_gen_future;
  service_.GenerateTasks(ok_gen_future.GetCallback());
  ASSERT_TRUE(ok_gen_future.Get().has_value());
  EXPECT_FALSE(active_future.IsReady());
  EXPECT_FALSE(queued_future.IsReady());

  personal_context::MutateContextCallback follow_up_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED,
      &follow_up_cb);
  std::move(stale_cb).Run(MutateFailure());
  EXPECT_FALSE(active_future.Get());
  ASSERT_TRUE(follow_up_cb);

  std::move(follow_up_cb).Run(MutateFailure());
  EXPECT_FALSE(queued_future.Get());
  EXPECT_THAT(
      GetCachedTasks(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kDismissed)));
}

TEST_F(LaunchpadServiceTest,
       UpdateTaskStatus_DroppedMutateCallbackRollsBackAndAllowsRetry) {
  SeedTasks({{"task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE}});
  DisallowUnexpectedMutations();

  personal_context::MutateContextCallback dropped_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &dropped_cb);

  base::test::TestFuture<bool> active_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            active_future.GetCallback());
  ASSERT_TRUE(dropped_cb);

  base::test::TestFuture<bool> queued_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            queued_future.GetCallback());

  dropped_cb.Reset();
  EXPECT_FALSE(active_future.Get());
  EXPECT_FALSE(queued_future.Get());
  EXPECT_THAT(GetCachedTasks(), ElementsAre(TaskWithStatus(
                                    "task_1", LaunchpadTask::Status::kActive)));

  ExpectMutateStatusSuccess(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED);
  base::test::TestFuture<bool> retry_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            retry_future.GetCallback());
  EXPECT_TRUE(retry_future.Get());
}

TEST_F(
    LaunchpadServiceCooldownEnabledTest,
    UpdateTaskStatus_StaleFailureAfterCooldownFetchDoesNotRollbackFetchedTasks) {
  DisallowUnexpectedMutations();
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult(
          "task_1", /*last_generation_time=*/std::nullopt,
          personal_context::proto::AutoTodoItem::STATUS_DISMISSED)));
  EXPECT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kActive)));

  personal_context::MutateContextCallback stale_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &stale_cb);
  base::test::TestFuture<bool> active_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            active_future.GetCallback());
  ASSERT_TRUE(stale_cb);

  base::test::TestFuture<bool> queued_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            queued_future.GetCallback());

  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kDismissed)));
  EXPECT_FALSE(active_future.IsReady());
  EXPECT_FALSE(queued_future.IsReady());

  personal_context::MutateContextCallback follow_up_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_DISMISSED,
      &follow_up_cb);
  std::move(stale_cb).Run(MutateFailure());
  EXPECT_FALSE(active_future.Get());
  ASSERT_TRUE(follow_up_cb);

  std::move(follow_up_cb).Run(MutateFailure());
  EXPECT_FALSE(queued_future.Get());
  EXPECT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kDismissed)));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       UpdateTaskStatus_OldEpochSuccessDoesNotClobberNewEpochRollback) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult(
          "task_1", /*last_generation_time=*/std::nullopt,
          personal_context::proto::AutoTodoItem::STATUS_DISMISSED)));
  ASSERT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kActive)));

  personal_context::MutateContextCallback epoch0_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &epoch0_cb);
  base::test::TestFuture<bool> epoch0_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            epoch0_future.GetCallback());
  ASSERT_TRUE(epoch0_cb);

  // Replace `tasks_store_` with a new task set where `"task_1"` is
  // `kDismissed`.
  task_environment_.FastForwardBy(base::Minutes(3));
  ASSERT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kDismissed)));

  // Coalesce a new-epoch mutation onto the still-in-flight entry.
  base::test::TestFuture<bool> epoch1_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kActive,
                            epoch1_future.GetCallback());
  EXPECT_FALSE(epoch0_future.IsReady());
  EXPECT_FALSE(epoch1_future.IsReady());

  // Epoch-0 succeeds; it must not overwrite epoch-1's `confirmed_status`
  // (`kDismissed`) with epoch-0's `kCompleted`.
  personal_context::MutateContextCallback epoch1_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE,
      &epoch1_cb);
  std::move(epoch0_cb).Run(
      personal_context::MutateContextResult(
          base::ok(personal_context::proto::Any())));
  EXPECT_TRUE(epoch0_future.Get());
  ASSERT_TRUE(epoch1_cb);

  // Epoch-1 fails and must roll back to `kDismissed`, not `kCompleted`.
  std::move(epoch1_cb).Run(MutateFailure());
  EXPECT_FALSE(epoch1_future.Get());
  EXPECT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kDismissed)));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       UpdateTaskStatus_CrossEpochUndoStillWritesNewEpochStatusToCms) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));
  ASSERT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kActive)));

  personal_context::MutateContextCallback epoch0_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_COMPLETED,
      &epoch0_cb);
  base::test::TestFuture<bool> epoch0_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                            epoch0_future.GetCallback());
  ASSERT_TRUE(epoch0_cb);

  // A fresh server fetch returns `"task_1"` as `kActive` (read before
  // `epoch0_cb` landed) and bumps `task_set_epoch_`.
  task_environment_.FastForwardBy(base::Minutes(3));
  ASSERT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kActive)));

  // In epoch 1, mutate to `kDismissed` then undo back to `kActive` while
  // `epoch0_cb` is still in flight.
  base::test::TestFuture<bool> dismiss_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kDismissed,
                            dismiss_future.GetCallback());
  base::test::TestFuture<bool> undo_future;
  service_.UpdateTaskStatus("task_1", LaunchpadTask::Status::kActive,
                            undo_future.GetCallback());
  EXPECT_FALSE(epoch0_future.IsReady());
  EXPECT_FALSE(dismiss_future.IsReady());
  EXPECT_FALSE(undo_future.IsReady());

  // When `epoch0_cb` succeeds, CMS has `STATUS_COMPLETED`, so the pending
  // epoch-1 `kActive` update must still be written to CMS instead of being
  // elided as a no-op.
  personal_context::MutateContextCallback epoch1_active_cb;
  ExpectDeferredMutateStatus(
      "task_1", personal_context::proto::AutoTodoItem::STATUS_ACTIVE,
      &epoch1_active_cb);
  std::move(epoch0_cb).Run(personal_context::MutateContextResult(
      base::ok(personal_context::proto::Any())));
  EXPECT_TRUE(epoch0_future.Get());
  ASSERT_TRUE(epoch1_active_cb);

  std::move(epoch1_active_cb)
      .Run(personal_context::MutateContextResult(
          base::ok(personal_context::proto::Any())));
  EXPECT_TRUE(dismiss_future.Get());
  EXPECT_TRUE(undo_future.Get());
  EXPECT_THAT(
      GetAllTasksSync(),
      ElementsAre(TaskWithStatus("task_1", LaunchpadTask::Status::kActive)));
}

TEST_F(LaunchpadServiceTest, TaskFeedback_SetGetUpdateDeleteAndClear) {
  EXPECT_THAT(service_.GetTaskFeedbacks(), IsEmpty());

  // Empty task IDs are ignored and return false.
  EXPECT_FALSE(service_.SetTaskFeedback("", true));
  EXPECT_THAT(service_.GetTaskFeedbacks(), IsEmpty());

  EXPECT_TRUE(service_.SetTaskFeedback("task_1", true));
  EXPECT_TRUE(service_.SetTaskFeedback("task_2", false));
  EXPECT_THAT(
      service_.GetTaskFeedbacks(),
      ElementsAre(FieldsAre("task_2", false), FieldsAre("task_1", true)));

  // Updating an existing task ID overwrites its feedback and moves it to MRU.
  EXPECT_TRUE(service_.SetTaskFeedback("task_1", false));
  EXPECT_THAT(
      service_.GetTaskFeedbacks(),
      ElementsAre(FieldsAre("task_1", false), FieldsAre("task_2", false)));

  // Deleting a missing ID is an idempotent no-op returning true; empty IDs
  // return false; deleting an existing ID removes it.
  EXPECT_TRUE(service_.DeleteTaskFeedback("missing"));
  EXPECT_FALSE(service_.DeleteTaskFeedback(""));
  EXPECT_TRUE(service_.DeleteTaskFeedback("task_1"));
  EXPECT_THAT(service_.GetTaskFeedbacks(),
              ElementsAre(FieldsAre("task_2", false)));

  service_.ClearTaskFeedbacks();
  EXPECT_THAT(service_.GetTaskFeedbacks(), IsEmpty());
}

TEST_F(LaunchpadServiceTest, TaskFeedback_EvictsLeastRecentlyUsed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kLaunchpad, {{features::kMaxTaskFeedbackCacheSize.name, "2"}});
  LaunchpadService bounded_service(
      &profile_, &mock_personal_context_service_,
      identity_test_environment_.identity_manager());

  bounded_service.SetTaskFeedback("task_1", true);
  bounded_service.SetTaskFeedback("task_2", false);
  // Refresh `task_1` so it becomes MRU and `task_2` is evicted next.
  bounded_service.SetTaskFeedback("task_1", false);
  bounded_service.SetTaskFeedback("task_3", true);

  EXPECT_THAT(
      bounded_service.GetTaskFeedbacks(),
      ElementsAre(FieldsAre("task_3", true), FieldsAre("task_1", false)));
}

TEST_F(LaunchpadServiceTest, GenerateTasks_ClearsFeedbackCacheOnSuccess) {
  service_.SetTaskFeedback("task_1", true);
  service_.SetTaskFeedback("task_2", false);
  ASSERT_THAT(service_.GetTaskFeedbacks(), SizeIs(2));

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  {
    testing::InSequence seq;
    EXPECT_CALL(
        observer,
        OnTasksChanged(ElementsAre(Field(&LaunchpadTask::id, "task_3"))));
    EXPECT_CALL(observer, OnTaskFeedbacksChanged(IsEmpty()));
  }

  personal_context::proto::AutoTodosResponse response;
  response.add_todos()->set_id("task_3");
  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_THAT(service_.GetTaskFeedbacks(), IsEmpty());
}

TEST_F(LaunchpadServiceTest, GenerateTasks_PreservesFeedbackCacheOnError) {
  service_.SetTaskFeedback("task_1", true);
  ASSERT_THAT(service_.GetTaskFeedbacks(), SizeIs(1));

  personal_context::ContextMemoryError expected_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(expected_error))));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service_.GenerateTasks(future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
  EXPECT_THAT(service_.GetTaskFeedbacks(),
              ElementsAre(FieldsAre("task_1", true)));
}

TEST_F(LaunchpadServiceCooldownEnabledTest,
       GetAllTasks_CooldownFetchPreservesFeedbackCache) {
  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));

  service_.SetTaskFeedback("task_1", true);
  ASSERT_THAT(service_.GetTaskFeedbacks(),
              ElementsAre(FieldsAre("task_1", true)));

  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_THAT(GetAllTasksSync(),
              ElementsAre(Field(&LaunchpadTask::id, "task_1")));
  EXPECT_THAT(service_.GetTaskFeedbacks(),
              ElementsAre(FieldsAre("task_1", true)));
}

TEST_F(LaunchpadServiceTest,
       TaskFeedback_ShutdownClearsCacheAndIgnoresPostShutdownWrites) {
  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer> obs(
      &observer);
  obs.Observe(&service_);

  EXPECT_TRUE(service_.SetTaskFeedback("task_1", true));
  EXPECT_TRUE(service_.SetTaskFeedback("task_2", false));
  ASSERT_THAT(service_.GetTaskFeedbacks(), SizeIs(2));

  // Shutdown must clear the cache without emitting `OnTaskFeedbacksChanged()`.
  EXPECT_CALL(observer, OnTaskFeedbacksChanged(_)).Times(0);
  service_.Shutdown();
  EXPECT_THAT(service_.GetTaskFeedbacks(), IsEmpty());

  EXPECT_FALSE(service_.SetTaskFeedback("task_3", true));
  EXPECT_FALSE(service_.DeleteTaskFeedback("task_1"));
  EXPECT_THAT(service_.GetTaskFeedbacks(), IsEmpty());
}

TEST_F(LaunchpadServiceTest,
       TaskFeedback_SetDeleteClearAndRegenerateNotifyObservers) {
  testing::NiceMock<MockLaunchpadServiceObserver> observer1;
  testing::NiceMock<MockLaunchpadServiceObserver> observer2;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer> obs1(
      &observer1);
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer> obs2(
      &observer2);
  obs1.Observe(&service_);
  obs2.Observe(&service_);

  {
    testing::InSequence s;
    EXPECT_CALL(observer1,
                OnTaskFeedbacksChanged(ElementsAre(FieldsAre("task_1", true))));
    EXPECT_CALL(observer2,
                OnTaskFeedbacksChanged(ElementsAre(FieldsAre("task_1", true))));
    EXPECT_CALL(observer1,
                OnTaskFeedbacksChanged(ElementsAre(FieldsAre("task_2", false),
                                                   FieldsAre("task_1", true))));
    EXPECT_CALL(observer2,
                OnTaskFeedbacksChanged(ElementsAre(FieldsAre("task_2", false),
                                                   FieldsAre("task_1", true))));
    EXPECT_CALL(observer1, OnTaskFeedbacksChanged(
                               ElementsAre(FieldsAre("task_2", false))));
    EXPECT_CALL(observer2, OnTaskFeedbacksChanged(
                               ElementsAre(FieldsAre("task_2", false))));
    EXPECT_CALL(observer1, OnTaskFeedbacksChanged(IsEmpty()));
    EXPECT_CALL(observer2, OnTaskFeedbacksChanged(IsEmpty()));
  }

  EXPECT_TRUE(service_.SetTaskFeedback("task_1", true));
  EXPECT_TRUE(service_.SetTaskFeedback("task_2", false));
  // Deleting an absent ID or setting an empty ID must not notify observers.
  EXPECT_TRUE(service_.DeleteTaskFeedback("missing"));
  EXPECT_FALSE(service_.SetTaskFeedback("", true));
  EXPECT_TRUE(service_.DeleteTaskFeedback("task_1"));

  ExpectFetch(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_3")));
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      gen_future;
  service_.GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());
}

TEST_F(LaunchpadServiceTest,
       TaskFeedback_ReentrantMutationDuringNotificationSkipsStaleSnapshot) {
  testing::NiceMock<MockLaunchpadServiceObserver> observer1;
  testing::NiceMock<MockLaunchpadServiceObserver> observer2;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer> obs1(
      &observer1);
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer> obs2(
      &observer2);
  obs1.Observe(&service_);
  obs2.Observe(&service_);

  EXPECT_CALL(observer1, OnTaskFeedbacksChanged(_))
      .WillOnce([&](base::span<const TaskFeedback> feedbacks) {
        ASSERT_THAT(feedbacks, ElementsAre(FieldsAre("task_1", true)));
        EXPECT_TRUE(service_.SetTaskFeedback("task_2", false));
      })
      .WillOnce([&](base::span<const TaskFeedback> feedbacks) {
        EXPECT_THAT(feedbacks, ElementsAre(FieldsAre("task_2", false),
                                           FieldsAre("task_1", true)));
      });
  // `observer2` must only see the latest snapshot, not the superseded
  // `[task_1]` snapshot from the outer loop.
  EXPECT_CALL(observer2,
              OnTaskFeedbacksChanged(ElementsAre(FieldsAre("task_2", false),
                                                 FieldsAre("task_1", true))))
      .Times(1);

  EXPECT_TRUE(service_.SetTaskFeedback("task_1", true));
}
TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_TriggersOnStartupWhenTokensLoaded) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(
          RunOnceCallback<3>(MakeTasksResult("bg_task_1", base::Time::Now())));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_TRUE(service.GetGenerationMetadata().last_generation_time.has_value());
  EXPECT_FALSE(service.GetGenerationMetadata().has_error);

  // Within cooldown, GetAllTasks() returns the background-generated tasks
  // from cache without hitting PersonalContextService again.
  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "bg_task_1")));
}

TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_DoesNotTriggerOnStartupWhenNotSignedIn) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_TRUE(profile_.GetPrefs()
                  ->GetTime(prefs::kLaunchpadLastBackgroundGenerationTime)
                  .is_null());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_DoesNotTriggerWhenLaunchpadDisabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(features::kLaunchpad);

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_TRUE(profile_.GetPrefs()
                  ->GetTime(prefs::kLaunchpadLastBackgroundGenerationTime)
                  .is_null());
}

TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_DoesNotTriggerWhenFeatureParamDisabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kLaunchpad,
      {{features::kBackgroundTaskGeneration.name, "false"}});

  base::test::ScopedPowerMonitorTestSource power_monitor_source;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());

  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  identity_test_environment_.ReloadAccountsFromDisk();
  task_environment_.FastForwardBy(base::Days(2));
  power_monitor_source.GenerateSuspendEvent();
  task_environment_.AdvanceClock(base::Days(2));
  power_monitor_source.GenerateResumeEvent();
}

TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_TriggersWhenPrimaryAccountSignedIn) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());

  // When the user signs in, background generation is triggered.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(
          MakeTasksResult("signin_task", base::Time::Now())));
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_TRUE(service.GetGenerationMetadata().last_generation_time.has_value());
}

// `signin::ClearPrimaryAccount()` is unsupported on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_TriggersWhenAccountSwitchedEvenIfRecent) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "user1@example.com", signin::ConsentLevel::kSignin);

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("user1_task")))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("user2_task")));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());

  task_environment_.FastForwardBy(base::Minutes(5));
  identity_test_environment_.ClearPrimaryAccount();
  identity_test_environment_.MakePrimaryAccountAvailable(
      "user2@example.com", signin::ConsentLevel::kSignin);
  task_environment_.FastForwardBy(base::TimeDelta());

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "user2_task")));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_TriggersWhenRefreshTokensLoaded) {
  AccountInfo account_info =
      identity_test_environment_.MakeAccountAvailable("test@example.com");
  identity_test_environment_.SetPrimaryAccount(account_info.GetEmail(),
                                               signin::ConsentLevel::kSignin);
  identity_test_environment_.ResetToAccountsNotYetLoadedFromDiskState();

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());

  // When refresh tokens finish loading from disk, generation is triggered.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _));
  identity_test_environment_.ReloadAccountsFromDisk();
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_TriggersWhenAuthErrorResolved) {
  const AccountInfo& account_info = primary_account_info_;
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Initial startup attempt fails with non-transient permission denied.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          MakeErrorResult(personal_context::ContextMemoryError::ExecutionError::
                              kPermissionDenied)));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_TRUE(service.GetGenerationMetadata().has_error);

  // Resolving the auth error triggers background generation again.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(
          MakeTasksResult("recovered_task", base::Time::Now())));

  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.GetGenerationMetadata().has_error);
  EXPECT_TRUE(service.GetGenerationMetadata().last_generation_time.has_value());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_AuthRecoveryStaysArmedForUnrelatedUpdates) {
  const AccountInfo& account_info = primary_account_info_;

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Initial startup attempt fails with permission denied.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          MakeErrorResult(personal_context::ContextMemoryError::ExecutionError::
                              kPermissionDenied)));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(&mock_personal_context_service);

  // A secondary account clearing its error, or the primary account receiving a
  // non-`NONE` error, does not trigger a retry.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  AccountInfo secondary_info =
      identity_test_environment_.MakeAccountAvailable("other@example.com");
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      secondary_info.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  task_environment_.FastForwardBy(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(&mock_personal_context_service);

  // The recovery stays armed: resolving the primary account's error retries.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("recovered_task")));
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_BackoffResetsForNextRun) {
  int fetch_count = 0;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillRepeatedly([&](personal_context::proto::ContextMemoryFeature,
                          const google::protobuf::MessageLite&,
                          const personal_context::ContextMemoryRequestOptions&,
                          personal_context::FetchContextCallback callback) {
        ++fetch_count;
        std::move(callback).Run(MakeErrorResult());
      });

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  // Initial attempt + `kBackgroundTaskGenerationMaxRetries` retries.
  const int attempts_per_run =
      1 + features::kBackgroundTaskGenerationMaxRetries.Get();
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_EQ(fetch_count, attempts_per_run);
  EXPECT_FALSE(service.IsGeneratingTasks());

  // The next periodic run gets a fresh retry budget.
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get());
  EXPECT_EQ(fetch_count, 2 * attempts_per_run);
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_AuthErrorResolvedWithoutAuthFailureDoesNotTrigger) {
  const AccountInfo& account_info = primary_account_info_;

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(&mock_personal_context_service);

  // An auth error resolving without a prior background auth failure does not
  // trigger another run.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_PeriodicTimer_TriggersAfterIntervalElapsed) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and completes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());

  // 12 hours later: should not trigger yet.
  task_environment_.FastForwardBy(base::Hours(12));

  // Next 12 hours (total 24h interval): should trigger again.
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE);
  task_environment_.FastForwardBy(base::Hours(12));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ManualGenerationResetsPeriodicTimer) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and completes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());

  // Advance to 2 hours before the 24-hour periodic timer would trigger (22
  // hours after startup).
  task_environment_.FastForwardBy(base::Hours(22));

  // Trigger manual generation.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service.GenerateTasks(future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());

  // Fast-forward 2 hours (24 hours after startup). Because manual generation
  // reset the periodic timer, the timer should NOT trigger here.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  task_environment_.FastForwardBy(base::Hours(2));

  // Fast-forward another 22 hours (24 hours after manual generation). The
  // periodic timer should now trigger.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _));
  task_environment_.FastForwardBy(base::Hours(22));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_PowerResume_TriggersWhenIntervalElapsed) {
  base::test::ScopedPowerMonitorTestSource power_monitor_source;

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and completes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());

  // 10 hours of uptime.
  task_environment_.FastForwardBy(base::Hours(10));

  // Machine suspends and sleeps for 15 hours (25 hours total wall-clock time).
  power_monitor_source.GenerateSuspendEvent();
  task_environment_.AdvanceClock(base::Hours(15));

  // Machine resumes. Since >= 24 hours have elapsed, generation should trigger.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));

  power_monitor_source.GenerateResumeEvent();
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_PowerResume_AdjustsTimerWhenIntervalNotElapsed) {
  base::test::ScopedPowerMonitorTestSource power_monitor_source;

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and completes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());

  // 6 hours of uptime.
  task_environment_.FastForwardBy(base::Hours(6));

  // Machine suspends and sleeps for 10 hours (16 hours total wall-clock time).
  power_monitor_source.GenerateSuspendEvent();
  task_environment_.AdvanceClock(base::Hours(10));

  // Machine resumes. Since < 24 hours have elapsed, it should NOT trigger
  // immediately, but adjust the timer to fire in 8 hours (24 - 16).
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  power_monitor_source.GenerateResumeEvent();

  // Fast forward 7 hours (23 hours total wall-clock time). Still shouldn't
  // trigger.
  task_environment_.FastForwardBy(base::Hours(7));

  // Fast forward 1 more hour (24 hours total wall-clock time). Timer fires.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_2")));
  task_environment_.FastForwardBy(base::Hours(1));

  // Verify that after successful generation, the timer is restored to the full
  // 24-hour interval rather than repeating the shortened 8-hour delay.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  task_environment_.FastForwardBy(base::Hours(8));

  // At +24 hours after generation (8h + 16h), the timer fires again.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _));
  task_environment_.FastForwardBy(base::Hours(16));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_DoesNotTriggerRepeatedlyInSameSessionWhenRecent) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and finishes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());

  task_environment_.FastForwardBy(base::Minutes(10));
  const base::Time last_generation_time = profile_.GetPrefs()->GetTime(
      prefs::kLaunchpadLastBackgroundGenerationTime);
  ASSERT_FALSE(last_generation_time.is_null());

  // Simulating token reloads within the same session should not trigger
  // redundant generation.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  identity_test_environment_.ReloadAccountsFromDisk();
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(profile_.GetPrefs()->GetTime(
                prefs::kLaunchpadLastBackgroundGenerationTime),
            last_generation_time);
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_TransientError_RetriesAndSucceeds) {
  personal_context::ContextMemoryError transient_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(transient_error))))
      .WillOnce(RunOnceCallback<3>(
          MakeTasksResult("retried_task", base::Time::Now())));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());

  // Still generating in the background while waiting for retry timer, so
  // surfaces keep task controls disabled.
  EXPECT_TRUE(service.IsGeneratingTasks());
  EXPECT_TRUE(service.GetGenerationMetadata().is_generating);
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  // Fast forward past the retry delay to trigger the retry.
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationRetryDelay.Get());

  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  EXPECT_TRUE(service.GetGenerationMetadata().last_generation_time.has_value());
  EXPECT_FALSE(service.GetGenerationMetadata().has_error);

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "retried_task")));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_TransientError_RetriesExhausted) {
  personal_context::ContextMemoryError transient_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  int fetch_count = 0;
  personal_context::MockPersonalContextService mock_personal_context_service;
  // Initial attempt + 2 retries = 3 calls total.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(3)
      .WillRepeatedly([&](personal_context::proto::ContextMemoryFeature,
                          const google::protobuf::MessageLite&,
                          const personal_context::ContextMemoryRequestOptions&,
                          personal_context::FetchContextCallback callback) {
        ++fetch_count;
        std::move(callback).Run(personal_context::FetchContextResult(
            base::unexpected(transient_error)));
      });

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(fetch_count, 1);

  const base::TimeDelta initial_delay =
      features::kBackgroundTaskGenerationRetryDelay.Get();

  // At t = 0.79 * initial_delay (< 0.8 * initial_delay min jittered delay):
  // still waiting on retry 1.
  task_environment_.FastForwardBy(initial_delay * 0.79);
  EXPECT_EQ(fetch_count, 1);
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());
  EXPECT_TRUE(service.IsGeneratingTasks());

  // Advance to t = initial_delay: retry 1 has definitely fired (even without
  // jitter).
  task_environment_.FastForwardBy(initial_delay - initial_delay * 0.79);
  EXPECT_EQ(fetch_count, 2);
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  // Retry 1 fired no earlier than 0.8 * initial_delay, and retry 2's minimum
  // jittered delay is 0.8 * 2 * initial_delay = 1.6 * initial_delay, so retry 2
  // cannot fire before t = 2.4 * initial_delay. Advance to 2.39 *
  // initial_delay.
  task_environment_.FastForwardBy(initial_delay * 1.39);
  EXPECT_EQ(fetch_count, 2);
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  // Retry 1 fired no later than initial_delay, with max retry 2 delay of
  // 2 * initial_delay, so advancing to t = 3 * initial_delay guarantees retry 2
  // has fired and exhausted retries, surfacing `has_error`.
  task_environment_.FastForwardBy(initial_delay * 0.61);
  EXPECT_EQ(fetch_count, 3);
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_FALSE(
      service.GetGenerationMetadata().last_generation_time.has_value());
  EXPECT_TRUE(service.GetGenerationMetadata().has_error);
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ManualGenerateDuringBackoffRunsImmediately) {
  personal_context::ContextMemoryError transient_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  personal_context::FetchContextCallback manual_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(transient_error))))
      .WillOnce(MoveArg<3>(&manual_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(service.IsGeneratingTasks());
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  // Manual GenerateTasks() during backoff wait cancels background retries and
  // dispatches immediately without waiting for the backoff timer.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      manual_future;
  service.GenerateTasks(manual_future.GetCallback());
  EXPECT_TRUE(service.IsGeneratingTasks());
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  ASSERT_TRUE(manual_callback);

  std::move(manual_callback).Run(MakeTasksResult("manual_task"));
  ASSERT_TRUE(manual_future.Get().has_value());
  EXPECT_THAT(*manual_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "manual_task")));
  EXPECT_FALSE(service.IsGeneratingTasks());

  // Verify the cancelled backoff timer does not fire afterward.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  task_environment_.FastForwardBy(base::Minutes(15));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_PacingPersistsAcrossServiceRestarts) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          MakeTasksResult("initial_task", base::Time::Now())));

  {
    LaunchpadService service(&profile_, &mock_personal_context_service,
                             identity_test_environment_.identity_manager());
    task_environment_.FastForwardBy(base::TimeDelta());
    EXPECT_FALSE(profile_.GetPrefs()
                     ->GetTime(prefs::kLaunchpadLastBackgroundGenerationTime)
                     .is_null());
  }

  // Restart 10 hours later (< 24h interval): startup does not trigger another
  // regeneration.
  task_environment_.FastForwardBy(base::Hours(10));
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);

  LaunchpadService restarted_service(
      &profile_, &mock_personal_context_service,
      identity_test_environment_.identity_manager());

  // Fast-forward 13h (< 24h since initial generation): still nothing.
  task_environment_.FastForwardBy(base::Hours(13));

  // Fast-forward remaining 1h (24h total): scheduled one-shot timer fires.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          MakeTasksResult("refreshed_task", base::Time::Now())));
  task_environment_.FastForwardBy(base::Hours(1));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_PowerResume_FailureAfterShortRemainingNoLoop) {
  base::test::ScopedPowerMonitorTestSource power_monitor_source;

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(
          RunOnceCallback<3>(MakeTasksResult("task_1", base::Time::Now())));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());

  // 10h uptime + 13h59m55s suspend -> 5s remaining before interval elapses.
  task_environment_.FastForwardBy(base::Hours(10));
  power_monitor_source.GenerateSuspendEvent();
  task_environment_.AdvanceClock(base::Hours(14) - base::Seconds(5));

  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  power_monitor_source.GenerateResumeEvent();

  // At 5s remaining, timer triggers and fails.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeNonRetryableErrorResult()));
  task_environment_.FastForwardBy(base::Seconds(5));

  // Verify the timer was rescheduled for the full 24h interval rather than
  // repeating every 5 seconds.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  task_environment_.FastForwardBy(base::Hours(23));

  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          MakeTasksResult("task_after_interval", base::Time::Now())));
  task_environment_.FastForwardBy(base::Hours(1));
}

// `signin::ClearPrimaryAccount()` is unsupported on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(
    LaunchpadServiceBackgroundSignedOutTest,
    BackgroundGeneration_AccountSwitchWhileInFlightCancelsOldAndClearsStore) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "user1@example.com", signin::ConsentLevel::kSignin);

  personal_context::FetchContextCallback user1_callback;
  personal_context::FetchContextCallback user2_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(MoveArg<3>(&user1_callback))
      .WillOnce(MoveArg<3>(&user2_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(user1_callback);

  // Switch accounts while User 1's request is still in flight.
  identity_test_environment_.ClearPrimaryAccount();
  identity_test_environment_.MakePrimaryAccountAvailable(
      "user2@example.com", signin::ConsentLevel::kSignin);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(user2_callback);

  // Late response from User 1 must be ignored and must not populate the store
  // or push out User 2's schedule.
  std::move(user1_callback)
      .Run(MakeTasksResult("user1_stale", base::Time::Now()));
  std::move(user2_callback)
      .Run(MakeTasksResult("user2_fresh", base::Time::Now()));

  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "user2_fresh")));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// `signin::ClearPrimaryAccount()` is unsupported on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_SignOutWhileInFlightCancelsAndClearsStore) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "user1@example.com", signin::ConsentLevel::kSignin);

  personal_context::FetchContextCallback second_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(
          RunOnceCallback<3>(MakeTasksResult("user1_task", base::Time::Now())))
      .WillOnce(MoveArg<3>(&second_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_FALSE(profile_.GetPrefs()
                   ->GetTime(prefs::kLaunchpadLastBackgroundGenerationTime)
                   .is_null());

  // Advance a full interval so a second background request starts async.
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get());
  ASSERT_TRUE(second_callback);

  // Sign out while the second request is in flight.
  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  EXPECT_CALL(observer, OnTasksChanged(IsEmpty()));
  EXPECT_CALL(
      observer,
      OnTasksGenerationStateChanged(AllOf(
          Field(&TasksGenerationMetadata::is_generating, false),
          Field(&TasksGenerationMetadata::last_generation_time, std::nullopt),
          Field(&TasksGenerationMetadata::has_error, false))));

  identity_test_environment_.ClearPrimaryAccount();
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  EXPECT_TRUE(profile_.GetPrefs()
                  ->GetTime(prefs::kLaunchpadLastBackgroundGenerationTime)
                  .is_null());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Late reply after sign-out must be ignored and store must remain empty.
  EXPECT_CALL(observer, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(0);
  std::move(second_callback)
      .Run(MakeTasksResult("signed_out_stale", base::Time::Now()));
  testing::Mock::VerifyAndClearExpectations(&observer);

  // A subsequent failed read resolves from the cleared local store (empty)
  // and surfaces `has_error`.
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(
                            Field(&TasksGenerationMetadata::has_error, true)));
  personal_context::ContextMemoryError error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kPermissionDenied);
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::unexpected(error))));
  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  EXPECT_TRUE(get_future.Take().empty());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_SignOutDuringFirstRunNotifiesGenerationStopped) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  ASSERT_TRUE(service.GetGenerationMetadata().is_generating);
  ASSERT_FALSE(service.GetGenerationMetadata().last_generation_time);
  ASSERT_FALSE(service.GetGenerationMetadata().has_error);

  // Signing out during the first background run (no prior generation time or
  // error) must still notify observers that generation stopped.
  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  EXPECT_CALL(observer, OnTasksChanged(IsEmpty()));
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, false)));
  identity_test_environment_.ClearPrimaryAccount();
  EXPECT_FALSE(service.IsGeneratingTasks());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_SignInClearsStoreAndResolvesPendingReads) {
  personal_context::FetchContextCallback read_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillRepeatedly([](personal_context::proto::ContextMemoryFeature,
                         const google::protobuf::MessageLite&,
                         const personal_context::ContextMemoryRequestOptions&,
                         personal_context::FetchContextCallback) {});
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_CACHE_OR_GENERATE),
          _, _))
      .WillOnce(MoveArg<3>(&read_callback));

  // Construct signed out, then start a read.
  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  service.SetTaskFeedback("task_1", true);
  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  ASSERT_TRUE(read_callback);

  // Signing in resets account-scoped state and resolves the pending read with
  // the cleared store.
  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  EXPECT_CALL(observer, OnTasksChanged(IsEmpty()));
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(_)).Times(AnyNumber());
  EXPECT_CALL(observer, OnTaskFeedbacksChanged(IsEmpty()));
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  EXPECT_THAT(get_future.Take(), IsEmpty());
  EXPECT_THAT(service.GetTaskFeedbacks(), IsEmpty());

  // A late reply for the pre-sign-in read is ignored.
  std::move(read_callback).Run(MakeTasksResult("stale_task"));
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ReadsServeCacheAndFailureSurfacesError) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(
          [&](personal_context::proto::ContextMemoryFeature,
              const google::protobuf::MessageLite&,
              const personal_context::ContextMemoryRequestOptions& options,
              personal_context::FetchContextCallback callback) {
            EXPECT_EQ(options.request_timeout,
                      features::kTaskGenerationTimeout.Get());
            bg_callback = std::move(callback);
          });
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .Times(0);

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  EXPECT_TRUE(service.IsGeneratingTasks());
  EXPECT_TRUE(service.GetGenerationMetadata().is_generating);

  // Opening a surface while background FORCE_REGENERATE is in flight serves
  // cached tasks without issuing a read that would cancel the background
  // request in PersonalContextManager.
  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  EXPECT_THAT(get_future.Take(), IsEmpty());
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());
  EXPECT_TRUE(service.GetGenerationMetadata().is_generating);

  // Background failure surfaces `has_error` and does not reschedule another
  // run.
  std::move(bg_callback).Run(MakeNonRetryableErrorResult());
  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_TRUE(service.GetGenerationMetadata().has_error);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ZeroMaxRetriesDisablesRetries) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kLaunchpad,
      {{features::kEnableFetchTasksCooldown.name, "true"},
       {features::kBackgroundTaskGenerationMaxRetries.name, "0"}});

  personal_context::MockPersonalContextService mock_personal_context_service;
  // A transient failure is not retried when retries are disabled.
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  EXPECT_TRUE(service.GetGenerationMetadata().has_error);
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationMaxRetryDelay.Get() * 2);
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ThrottledAndNonTransientErrorsAreNotRetried) {
  for (const auto error_code : {
           personal_context::ContextMemoryError::ExecutionError::
               kRequestThrottled,
           personal_context::ContextMemoryError::ExecutionError::
               kPermissionDenied,
           personal_context::ContextMemoryError::ExecutionError::kUnknown,
       }) {
    profile_.GetPrefs()->ClearPref(
        prefs::kLaunchpadLastBackgroundGenerationTime);
    personal_context::ContextMemoryError error =
        personal_context::ContextMemoryError::FromExecutionError(error_code);

    personal_context::MockPersonalContextService mock_personal_context_service;
    EXPECT_CALL(
        mock_personal_context_service,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     _, _, _))
        .Times(1)
        .WillOnce(RunOnceCallback<3>(
            personal_context::FetchContextResult(base::unexpected(error))));

    LaunchpadService service(&profile_, &mock_personal_context_service,
                             identity_test_environment_.identity_manager());
    task_environment_.FastForwardBy(base::TimeDelta());
    EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
    EXPECT_TRUE(service.GetGenerationMetadata().has_error);

    task_environment_.FastForwardBy(base::Minutes(10));
    testing::Mock::VerifyAndClearExpectations(&mock_personal_context_service);
  }
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ManualGenerateDuringInFlightPromotesAndFails) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  // Only the background request is issued; manual generation attaches to it.
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  // Manual GenerateTasks() while the background request is in flight promotes
  // it to a manual request instead of issuing a duplicate fetch.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      manual_future;
  service.GenerateTasks(manual_future.GetCallback());
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  EXPECT_TRUE(service.IsGeneratingTasks());
  EXPECT_FALSE(manual_future.IsReady());

  // Failure of the promoted request completes with manual semantics.
  std::move(bg_callback).Run(MakeErrorResult());
  EXPECT_FALSE(manual_future.Get().has_value());
  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_TRUE(service.GetGenerationMetadata().has_error);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ManualGenerateDuringInFlightPromotesAndSucceeds) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  const base::Time startup_run_time = profile_.GetPrefs()->GetTime(
      prefs::kLaunchpadLastBackgroundGenerationTime);

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      manual_future;
  service.GenerateTasks(manual_future.GetCallback());

  task_environment_.FastForwardBy(base::Minutes(1));
  std::move(bg_callback).Run(MakeTasksResult("manual_task"));
  ASSERT_TRUE(manual_future.Get().has_value());
  EXPECT_THAT(*manual_future.Get(),
              ElementsAre(Field(&LaunchpadTask::id, "manual_task")));
  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_FALSE(service.GetGenerationMetadata().has_error);

  // Manual success resets the pacing timer and does not schedule a redundant
  // background run.
  EXPECT_GT(profile_.GetPrefs()->GetTime(
                prefs::kLaunchpadLastBackgroundGenerationTime),
            startup_run_time);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ManualGenerateDuringInFlightClearsPriorError) {
  // A recent background generation keeps startup from triggering, so the
  // first fetch is a failing manual generation.
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()))
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      failed_future;
  service.GenerateTasks(failed_future.GetCallback());
  ASSERT_FALSE(failed_future.Get().has_value());
  ASSERT_TRUE(service.GetGenerationMetadata().has_error);

  // Background generation keeps the earlier `has_error` while in flight.
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get());
  ASSERT_TRUE(bg_callback);
  ASSERT_TRUE(service.GetGenerationMetadata().has_error);

  // Promoting it to a manual request clears `has_error` and notifies.
  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  EXPECT_CALL(observer,
              OnTasksGenerationStateChanged(
                  AllOf(Field(&TasksGenerationMetadata::is_generating, true),
                        Field(&TasksGenerationMetadata::has_error, false))));
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      manual_future;
  service.GenerateTasks(manual_future.GetCallback());
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_FALSE(service.GetGenerationMetadata().has_error);

  EXPECT_CALL(observer, OnTasksChanged(_));
  EXPECT_CALL(observer, OnTasksGenerationStateChanged(Field(
                            &TasksGenerationMetadata::is_generating, false)));
  std::move(bg_callback).Run(MakeTasksResult("manual_task"));
  ASSERT_TRUE(manual_future.Get().has_value());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ReentrantGenerateTasksOnStartDispatchesFetch) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  // An observer that calls `GenerateTasks()` when background generation starts
  // promotes the run before its fetch is dispatched.
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      manual_future;
  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  bool generate_called = false;
  ON_CALL(observer, OnTasksGenerationStateChanged(_))
      .WillByDefault([&](const TasksGenerationMetadata& metadata) {
        if (metadata.is_generating && !generate_called) {
          generate_called = true;
          service.GenerateTasks(manual_future.GetCallback());
        }
      });

  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(generate_called);
  // The fetch is still dispatched, so the service is not wedged.
  ASSERT_TRUE(bg_callback);
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  EXPECT_TRUE(service.IsGeneratingTasks());

  std::move(bg_callback).Run(MakeTasksResult("manual_task"));
  ASSERT_TRUE(manual_future.Get().has_value());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       ManualGenerateTasks_UsesTaskGenerationTimeout) {
  // A recent background generation keeps startup from triggering.
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce([](personal_context::proto::ContextMemoryFeature,
                   const google::protobuf::MessageLite&,
                   const personal_context::ContextMemoryRequestOptions& options,
                   personal_context::FetchContextCallback callback) {
        EXPECT_EQ(options.request_timeout,
                  features::kTaskGenerationTimeout.Get());
        std::move(callback).Run(MakeTasksResult("manual_task"));
      });

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service.GenerateTasks(future.GetCallback());
  EXPECT_TRUE(future.Get().has_value());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_TimerDuringManualSuccessDoesNotRerun) {
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());
  personal_context::FetchContextCallback manual_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&manual_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get() - base::Minutes(1));
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service.GenerateTasks(future.GetCallback());
  ASSERT_TRUE(manual_callback);

  // The timer fires while manual generation is in flight and is deferred.
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());

  // Manual success resets the timer and clears the deferred run.
  std::move(manual_callback).Run(MakeTasksResult("manual_task"));
  ASSERT_TRUE(future.Get().has_value());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_TimerDuringManualFailureRunsDeferred) {
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());
  personal_context::FetchContextCallback manual_callback;
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&manual_callback))
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get() - base::Minutes(1));
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      future;
  service.GenerateTasks(future.GetCallback());
  ASSERT_TRUE(manual_callback);

  // The timer fires while manual generation is in flight and is deferred.
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(bg_callback);

  // Manual failure dispatches the deferred background run once idle.
  std::move(manual_callback).Run(MakeNonRetryableErrorResult());
  ASSERT_FALSE(future.Get().has_value());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());
  std::move(bg_callback).Run(MakeTasksResult("bg_task"));
}

TEST_F(LaunchpadServiceBackgroundTest,
       GetAllTasks_ServiceDestroyedInFailedFetchCallbackDoesNotCrash) {
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));

  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service,
      identity_test_environment_.identity_manager());
  // Resolving the failed fetch from cache runs the callback synchronously,
  // which destroys the service.
  service->GetAllTasks(base::BindLambdaForTesting(
      [&](std::vector<LaunchpadTask>) { service.reset(); }));
  EXPECT_FALSE(service);
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_TimerWhileInFlightIsIgnored) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  ASSERT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  // Advancing past the interval while still in flight must not queue or start
  // a duplicate background run.
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get());
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  std::move(bg_callback).Run(MakeTasksResult("bg_task"));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_StalePostedStartDoesNotRunDuplicate) {
  // A recent background generation keeps startup from triggering.
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());
  personal_context::FetchContextCallback read_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&read_callback))
      .WillOnce(RunOnceCallback<3>(MakeErrorResult()));
  // Only one background run starts even though two starts are posted.
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("bg_task")));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get() - base::Minutes(1));

  // The timer fires during a read and defers the background run.
  base::test::TestFuture<std::vector<LaunchpadTask>> first_read;
  service.GetAllTasks(first_read.GetCallback());
  ASSERT_TRUE(read_callback);
  task_environment_.FastForwardBy(base::Minutes(1));

  // The failed read posts a start; a second failed read posts another before
  // either runs.
  std::move(read_callback).Run(MakeErrorResult());
  ASSERT_TRUE(first_read.Wait());
  base::test::TestFuture<std::vector<LaunchpadTask>> second_read;
  service.GetAllTasks(second_read.GetCallback());
  ASSERT_TRUE(second_read.Wait());

  // The first posted start runs and completes; the stale second one is a no-op.
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ShutdownDuringInFlightIgnoresLateReply) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  ASSERT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  service.Shutdown();
  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());

  // A late reply is ignored and the timer does not re-trigger generation.
  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  std::move(bg_callback).Run(MakeTasksResult("late_task"));
  task_environment_.FastForwardBy(
      2 * features::kBackgroundTaskGenerationInterval.Get());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_DroppedReplyCallbackReturnsToIdle) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce([](personal_context::proto::ContextMemoryFeature,
                   const google::protobuf::MessageLite&,
                   const personal_context::ContextMemoryRequestOptions&,
                   personal_context::FetchContextCallback callback) {
        // Drop the reply callback without running it.
      });

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  std::vector<TasksGenerationMetadata> states;
  ON_CALL(observer, OnTasksGenerationStateChanged(_))
      .WillByDefault([&](const TasksGenerationMetadata& metadata) {
        states.push_back(metadata);
      });

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_FALSE(service.IsGeneratingTasks());
  EXPECT_TRUE(service.GetGenerationMetadata().has_error);
  ASSERT_EQ(states.size(), 2u);
  EXPECT_TRUE(states[0].is_generating);
  EXPECT_FALSE(states[1].is_generating);
  EXPECT_TRUE(states[1].has_error);
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_DefersWhenReadFetchInFlight) {
  // Mark a recent background generation so startup does not trigger one.
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());

  personal_context::FetchContextCallback read_callback;
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE)
      .WillOnce(MoveArg<3>(&read_callback));
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .Times(0);

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get() - base::Hours(1));

  // Start an in-flight read fetch.
  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  ASSERT_TRUE(read_callback);

  // The periodic timer firing while kFetching defers background
  // FORCE_REGENERATE rather than cancelling the read fetch in
  // PersonalContextManager.
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  testing::Mock::VerifyAndClearExpectations(&mock_personal_context_service);

  // Once the read completes, the deferred background generation runs.
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&bg_callback));
  std::move(read_callback).Run(MakeTasksResult("read_task"));
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "read_task")));

  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());
  std::move(bg_callback).Run(MakeTasksResult("bg_task"));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_UpdateTaskStatusRejectedWhileInFlight) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  personal_context::FetchContextCallback initial_bg_callback;
  personal_context::FetchContextCallback second_bg_callback;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(MoveArg<3>(&initial_bg_callback))
      .WillOnce(MoveArg<3>(&second_bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(initial_bg_callback);
  std::move(initial_bg_callback).Run(MakeTasksResult("task_1"));

  // Trigger a second background generation and verify UpdateTaskStatus rejects
  // mutations while background generation is in flight.
  task_environment_.FastForwardBy(base::Hours(24));
  ASSERT_TRUE(second_bg_callback);
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  base::test::TestFuture<bool> update_future;
  service.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                           update_future.GetCallback());
  EXPECT_FALSE(update_future.Take());

  std::move(second_bg_callback).Run(MakeTasksResult("task_2"));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_NonPositiveIntervalDoesNotTrigger) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kLaunchpad,
      {{features::kBackgroundTaskGenerationInterval.name, "0s"}});

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::Days(2));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ReentrantDestroyInObserverDoesNotCrash) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("bg_task")));

  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service,
      identity_test_environment_.identity_manager());

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  EXPECT_CALL(observer, OnTasksChanged(_)).WillOnce([&]() {
    observation.Reset();
    service.reset();
  });

  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(service);
}

TEST_F(
    LaunchpadServiceBackgroundTest,
    BackgroundGeneration_AuthRecoveryDoesNotBypassPacingAfterNonAuthFailure) {
  const AccountInfo& primary_account = primary_account_info_;
  AccountInfo secondary_account =
      identity_test_environment_.MakeAccountAvailable("other@example.com");

  personal_context::ContextMemoryError throttled_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kRequestThrottled);

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(throttled_error))));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_FALSE(profile_.GetPrefs()
                   ->GetTime(prefs::kLaunchpadLastBackgroundGenerationTime)
                   .is_null());

  // Neither secondary-account updates nor AuthErrorNone on a non-auth failure
  // clears the 24h pacing pref or retries early.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      secondary_account.GetAccountId(),
      GoogleServiceAuthError::AuthErrorNone());
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  identity_test_environment_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  task_environment_.FastForwardBy(base::Minutes(10));
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_ShutdownDuringBackoffStopsRetryTimer) {
  personal_context::ContextMemoryError transient_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(1)
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(transient_error))));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  service.Shutdown();
  EXPECT_FALSE(service.IsBackgroundGenerationInFlightForTesting());
  task_environment_.FastForwardBy(base::Minutes(15));
}

// `signin::ClearPrimaryAccount()` is unsupported on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_SignOutCancelsInFlightManualAndResetsState) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "user1@example.com", signin::ConsentLevel::kSignin);

  personal_context::FetchContextCallback bg_callback;
  personal_context::FetchContextCallback manual_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_FORCE_REGENERATE),
          _, _))
      .WillOnce(MoveArg<3>(&bg_callback))
      .WillOnce(MoveArg<3>(&manual_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);
  std::move(bg_callback).Run(MakeTasksResult("user1_task", base::Time::Now()));

  // Persist a status mutation before starting manual GenerateTasks().
  EXPECT_CALL(mock_personal_context_service, MutateContext(_, _, _, _))
      .WillOnce(RunOnceCallback<3>(MutateSuccess()));
  base::test::TestFuture<bool> status_future;
  service.UpdateTaskStatus("user1_task", LaunchpadTask::Status::kCompleted,
                           status_future.GetCallback());
  EXPECT_TRUE(status_future.Take());

  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      manual_future;
  service.GenerateTasks(manual_future.GetCallback());
  ASSERT_TRUE(manual_callback);

  // Sign out while manual generation is in flight: pending manual callbacks
  // resolve with std::nullopt, store & metadata reset, and late manual reply
  // is ignored.
  identity_test_environment_.ClearPrimaryAccount();
  ASSERT_TRUE(manual_future.IsReady());
  EXPECT_FALSE(manual_future.Take().has_value());
  EXPECT_FALSE(service.IsGeneratingTasks());

  std::move(manual_callback).Run(MakeTasksResult("late_user1_task"));
  EXPECT_FALSE(service.IsGeneratingTasks());

  // Cooldown was also cleared (`last_fetch_time_` reset), so a read after
  // re-sign-in hits PersonalContextService again instead of returning stale
  // user1 tasks.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
          HasAutoTodosFetchMode(personal_context::proto::AutoTodosRequest::
                                    FETCH_MODE_CACHE_OR_GENERATE),
          _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("fresh_task")));
  base::test::TestFuture<std::vector<LaunchpadTask>> get_future;
  service.GetAllTasks(get_future.GetCallback());
  EXPECT_THAT(get_future.Take(),
              ElementsAre(Field(&LaunchpadTask::id, "fresh_task")));
}
TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_SignOutDuringBackoffStopsRetry) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  // The first attempt fails transiently and schedules a backoff retry.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          MakeErrorResult(personal_context::ContextMemoryError::ExecutionError::
                              kGenericFailure)));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(service.IsBackgroundGenerationInFlightForTesting());
  testing::Mock::VerifyAndClearExpectations(&mock_personal_context_service);

  // Signing out while waiting to retry stops the retry.
  EXPECT_CALL(mock_personal_context_service, FetchContext(_, _, _, _)).Times(0);
  identity_test_environment_.ClearPrimaryAccount();
  EXPECT_FALSE(service.IsGeneratingTasks());
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationMaxRetryDelay.Get() * 2);
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundSignedOutTest,
       BackgroundGeneration_AccountSwitchDuringBackoffResetsRetryBudget) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "user1@example.com", signin::ConsentLevel::kSignin);

  int fetch_count = 0;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillRepeatedly([&](personal_context::proto::ContextMemoryFeature,
                          const google::protobuf::MessageLite&,
                          const personal_context::ContextMemoryRequestOptions&,
                          personal_context::FetchContextCallback callback) {
        ++fetch_count;
        std::move(callback).Run(MakeErrorResult());
      });

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  // User 1's first attempt failed transiently and is waiting to retry.
  ASSERT_EQ(fetch_count, 1);
  ASSERT_TRUE(service.IsBackgroundGenerationInFlightForTesting());

  // Switching accounts stops user 1's retry and starts a fresh run for user 2.
  identity_test_environment_.ClearPrimaryAccount();
  EXPECT_FALSE(service.IsGeneratingTasks());
  identity_test_environment_.MakePrimaryAccountAvailable(
      "user2@example.com", signin::ConsentLevel::kSignin);

  // User 2 gets the full retry budget: initial attempt plus all retries.
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_EQ(fetch_count,
            1 + 1 + features::kBackgroundTaskGenerationMaxRetries.Get());
  EXPECT_FALSE(service.IsGeneratingTasks());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_SignOutFailsInFlightTaskStatusMutation) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(MakeTasksResult("task_1")));
  personal_context::MutateContextCallback mutate_callback;
  EXPECT_CALL(mock_personal_context_service, MutateContext(_, _, _, _))
      .WillOnce(MoveArg<3>(&mutate_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());

  base::test::TestFuture<bool> update_future;
  service.UpdateTaskStatus("task_1", LaunchpadTask::Status::kCompleted,
                           update_future.GetCallback());
  ASSERT_TRUE(mutate_callback);

  // Signing out fails the previous account's in-flight status update.
  identity_test_environment_.ClearPrimaryAccount();
  ASSERT_TRUE(update_future.IsReady());
  EXPECT_FALSE(update_future.Get());

  // A late CMS failure for the previous account must not roll back the cleared
  // store or notify observers.
  testing::StrictMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  std::move(mutate_callback).Run(MutateFailure());
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_SignOutObserverDestroyDropsPendingCallbacks) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(MoveArg<3>(&bg_callback));

  auto service = std::make_unique<LaunchpadService>(
      &profile_, &mock_personal_context_service,
      identity_test_environment_.identity_manager());
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(bg_callback);

  bool generate_invoked = false;
  bool generate_destroyed = false;
  service->GenerateTasks(MakeLifetimeTrackingCallback<
                         const std::optional<std::vector<LaunchpadTask>>&>(
      &generate_invoked, &generate_destroyed));

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(service.get());
  ON_CALL(observer, OnTasksChanged(_))
      .WillByDefault([&](base::span<const LaunchpadTask>) {
        observation.Reset();
        service.reset();
      });

  identity_test_environment_.ClearPrimaryAccount();
  EXPECT_FALSE(service);
  EXPECT_TRUE(generate_destroyed);
  EXPECT_FALSE(generate_invoked);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(
    LaunchpadServiceBackgroundTest,
    BackgroundGeneration_SuccessNotifiesGeneratingTransitionsAndClearsError) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  // A recent background generation keeps startup from triggering, so the
  // first fetch is a failing manual generation.
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeNonRetryableErrorResult()))
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      manual_future;
  service.GenerateTasks(manual_future.GetCallback());
  ASSERT_FALSE(manual_future.Get().has_value());
  ASSERT_TRUE(service.GetGenerationMetadata().has_error);

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  std::vector<TasksGenerationMetadata> states;
  ON_CALL(observer, OnTasksGenerationStateChanged(_))
      .WillByDefault([&](const TasksGenerationMetadata& metadata) {
        states.push_back(metadata);
      });

  // The periodic timer starts background generation, which is user-visible.
  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get());
  ASSERT_TRUE(bg_callback);
  EXPECT_TRUE(service.IsGeneratingTasks());
  ASSERT_EQ(states.size(), 1u);
  EXPECT_TRUE(states[0].is_generating);

  // A successful background run clears `is_generating` and the stale manual
  // `has_error`.
  const base::Time generation_time = base::Time::Now();
  std::move(bg_callback).Run(MakeTasksResult("bg_task", generation_time));
  EXPECT_FALSE(service.IsGeneratingTasks());
  ASSERT_EQ(states.size(), 2u);
  EXPECT_FALSE(states[1].is_generating);
  EXPECT_FALSE(states[1].has_error);
  EXPECT_EQ(states[1].last_generation_time, generation_time);
}

TEST_F(LaunchpadServiceBackgroundTest,
       BackgroundGeneration_FailureNotifiesGeneratingTransitionsKeepsError) {
  personal_context::FetchContextCallback bg_callback;
  personal_context::MockPersonalContextService mock_personal_context_service;
  // A recent background generation keeps startup from triggering, so the
  // first fetch is a failing manual generation.
  profile_.GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                               base::Time::Now());
  ExpectFetch(
      mock_personal_context_service,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE)
      .WillOnce(RunOnceCallback<3>(MakeNonRetryableErrorResult()))
      .WillOnce(MoveArg<3>(&bg_callback));

  LaunchpadService service(&profile_, &mock_personal_context_service,
                           identity_test_environment_.identity_manager());
  base::test::TestFuture<const std::optional<std::vector<LaunchpadTask>>&>
      manual_future;
  service.GenerateTasks(manual_future.GetCallback());
  ASSERT_FALSE(manual_future.Get().has_value());
  ASSERT_TRUE(service.GetGenerationMetadata().has_error);

  testing::NiceMock<MockLaunchpadServiceObserver> observer;
  base::ScopedObservation<LaunchpadService, LaunchpadService::Observer>
      observation(&observer);
  observation.Observe(&service);
  std::vector<TasksGenerationMetadata> states;
  ON_CALL(observer, OnTasksGenerationStateChanged(_))
      .WillByDefault([&](const TasksGenerationMetadata& metadata) {
        states.push_back(metadata);
      });

  task_environment_.FastForwardBy(
      features::kBackgroundTaskGenerationInterval.Get());
  ASSERT_TRUE(bg_callback);
  ASSERT_EQ(states.size(), 1u);
  EXPECT_TRUE(states[0].is_generating);

  // A failed background run clears `is_generating` but keeps the earlier
  // manual `has_error`.
  std::move(bg_callback).Run(MakeNonRetryableErrorResult());
  EXPECT_FALSE(service.IsGeneratingTasks());
  ASSERT_EQ(states.size(), 2u);
  EXPECT_FALSE(states[1].is_generating);
  EXPECT_TRUE(states[1].has_error);
}

}  // namespace
}  // namespace launchpad
