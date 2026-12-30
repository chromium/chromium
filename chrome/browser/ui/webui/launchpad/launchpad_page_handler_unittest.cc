// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/launchpad/launchpad_page_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/test_support/mock_glic_instance.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/launchpad/features.h"
#include "chrome/browser/launchpad/launchpad_service.h"
#include "chrome/browser/launchpad/launchpad_service_factory.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/mojom/launchpad.mojom.h"
#include "chrome/browser/personal_context/personal_context_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/personal_context/core/context_memory_error.h"
#include "components/personal_context/core/mock_personal_context_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/saved_tab_groups/test_support/mock_tab_group_sync_service.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/binder_map.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/test/mock_base_window.h"
#include "url/gurl.h"

namespace {

using ::base::test::RunOnceCallback;
using ::testing::_;
using TasksOptional = std::optional<std::vector<launchpad::LaunchpadTask>>;
using GetTasksFuture =
    base::test::TestFuture<const std::vector<launchpad::LaunchpadTask>&,
                           const launchpad::TasksGenerationMetadata&>;
using GenerateTasksFuture = base::test::TestFuture<bool>;

class MockLaunchpadPage : public launchpad::mojom::Page {
 public:
  MockLaunchpadPage() = default;
  ~MockLaunchpadPage() override = default;

  mojo::PendingRemote<launchpad::mojom::Page> BindAndGetRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  void Flush() { receiver_.FlushForTesting(); }
  void Reset() { receiver_.reset(); }

  MOCK_METHOD(void,
              OnTasksChanged,
              (const std::vector<launchpad::LaunchpadTask>& tasks),
              (override));
  MOCK_METHOD(void,
              OnTasksGenerationStateChanged,
              (const launchpad::TasksGenerationMetadata& metadata),
              (override));
  MOCK_METHOD(void,
              OnTaskFeedbacksChanged,
              (const std::vector<launchpad::TaskFeedback>& feedbacks),
              (override));

 private:
  mojo::Receiver<launchpad::mojom::Page> receiver_{this};
};

personal_context::proto::Any SerializeAutoTodosResponse(
    const personal_context::proto::AutoTodosResponse& response) {
  personal_context::proto::Any any;
  response.SerializeToString(any.mutable_value());
  return any;
}

class LaunchpadPageHandlerTest : public ChromeRenderViewHostTestHarness {
 protected:
  LaunchpadPageHandlerTest() = default;
  explicit LaunchpadPageHandlerTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : ChromeRenderViewHostTestHarness(time_source) {}

  virtual void InitFeatures() {
    // Disable client-side background generation so it does not issue
    // `FetchContext()` calls on `LaunchpadService` creation.
    feature_list_.InitAndEnableFeatureWithParameters(
        launchpad::features::kLaunchpad,
        {{launchpad::features::kBackgroundTaskGeneration.name, "false"}});
  }
  void SetUp() override {
    InitFeatures();

    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());

    LaunchpadServiceFactory::GetInstance();
    ChromeRenderViewHostTestHarness::SetUp();

    mock_personal_context_service_ =
        static_cast<personal_context::MockPersonalContextService*>(
            PersonalContextServiceFactory::GetForProfile(profile()));
    ASSERT_TRUE(mock_personal_context_service_);

    mock_glic_service_ = static_cast<glic::MockGlicKeyedService*>(
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                           /*create=*/true));
    ASSERT_TRUE(mock_glic_service_);

    webui::SetBrowserWindowInterface(web_contents(), &mock_browser_window_);
    tab_strip_model_delegate_.SetBrowserWindowInterface(&mock_browser_window_);
    tab_strip_model_ =
        std::make_unique<TabStripModel>(&tab_strip_model_delegate_, profile(),
                                        TabGroupModelFactory::GetInstance());

    ON_CALL(mock_browser_window_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(mock_browser_window_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
    ON_CALL(mock_browser_window_, GetWindow())
        .WillByDefault(testing::Return(&mock_window_));

    handler_ = std::make_unique<LaunchpadPageHandler>(
        remote_.BindNewPipeAndPassReceiver(), mock_page_.BindAndGetRemote(),
        web_contents(), launchpad::TaskSurface::kNtp);
  }

  void TearDown() override {
    handler_.reset();
    remote_.reset();
    mock_page_.Reset();
    if (tab_strip_model_) {
      tab_strip_model_->CloseAllTabs();
      tab_strip_model_.reset();
    }
    mock_glic_service_ = nullptr;
    mock_personal_context_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
    profile_manager_.reset();
  }

  std::unique_ptr<TestingProfile> CreateTestingProfile() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        PersonalContextServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<testing::NiceMock<
                  personal_context::MockPersonalContextService>>();
            }));
    builder.AddTestingFactory(
        glic::GlicKeyedServiceFactory::GetInstance(),
        base::BindRepeating(&LaunchpadPageHandlerTest::CreateMockGlicService,
                            base::Unretained(this)));
    return builder.Build();
  }

  // Configures `mock_browser_window_.OpenURL()` to append a test WebContents to
  // `tab_strip_model_` and optionally record each opened URL in `opened_urls`.
  void EnableTestTabOpening(std::vector<GURL>* opened_urls = nullptr) {
    ON_CALL(mock_browser_window_, OpenURL(_, _))
        .WillByDefault(
            [this, opened_urls](
                const content::OpenURLParams& params,
                base::OnceCallback<void(content::NavigationHandle&)>) {
              EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
                  params.transition, ui::PAGE_TRANSITION_AUTO_BOOKMARK));
              if (opened_urls) {
                opened_urls->push_back(params.url);
              }
              std::unique_ptr<content::WebContents> new_contents =
                  content::WebContentsTester::CreateTestWebContents(profile(),
                                                                    nullptr);
              content::WebContents* raw_contents = new_contents.get();
              tab_strip_model_->AppendWebContents(std::move(new_contents),
                                                  /*foreground=*/false);
              return raw_contents;
            });
  }

  void EnableTestTabOpening(std::vector<GURL>& opened_urls) {
    EnableTestTabOpening(&opened_urls);
  }

  tab_groups::MockTabGroupSyncService* SetUpMockTabGroupSyncService() {
    auto* mock_sync_service = static_cast<tab_groups::MockTabGroupSyncService*>(
        tab_groups::TabGroupSyncServiceFactory::GetInstance()
            ->SetTestingFactoryAndUse(
                profile(),
                base::BindRepeating([](content::BrowserContext*)
                                        -> std::unique_ptr<KeyedService> {
                  return std::make_unique<
                      testing::NiceMock<tab_groups::MockTabGroupSyncService>>();
                })));
    EXPECT_TRUE(mock_sync_service);
    return mock_sync_service;
  }

  base::test::ScopedFeatureList feature_list_;
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      scoped_glic_bypass_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
  glic::GlicProfileManager glic_profile_manager_;
  raw_ptr<personal_context::MockPersonalContextService>
      mock_personal_context_service_ = nullptr;
  raw_ptr<glic::MockGlicKeyedService> mock_glic_service_ = nullptr;
  testing::NiceMock<ui::MockBaseWindow> mock_window_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_;
  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_tab_feature_init_;
  TestTabStripModelDelegate tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  testing::NiceMock<MockLaunchpadPage> mock_page_;
  mojo::Remote<launchpad::mojom::PageHandler> remote_;
  std::unique_ptr<LaunchpadPageHandler> handler_;

 private:
  std::unique_ptr<KeyedService> CreateMockGlicService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<glic::MockGlicKeyedService>>(
        profile, IdentityManagerFactory::GetForProfile(profile),
        profile_manager_->profile_manager(), &glic_profile_manager_,
        /*contextual_cueing_service=*/nullptr,
        /*actor_keyed_service=*/nullptr);
  }
};

TEST_F(LaunchpadPageHandlerTest, GenerateAndGetTasks_MapsFieldsCorrectly) {
  // Initially server fetch returns empty, not generating, no timestamp, and no
  // error.
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(
              personal_context::proto::AutoTodosResponse())))));
  base::test::TestFuture<void> initial_tasks_changed_future;
  EXPECT_CALL(mock_page_, OnTasksChanged(testing::IsEmpty())).WillOnce([&]() {
    initial_tasks_changed_future.SetValue();
  });

  GetTasksFuture initial_get_future;
  remote_->GetTasks(initial_get_future.GetCallback());
  EXPECT_TRUE(initial_get_future.Get<0>().empty());
  const launchpad::TasksGenerationMetadata& initial_metadata =
      initial_get_future.Get<1>();
  EXPECT_FALSE(initial_metadata.is_generating);
  EXPECT_FALSE(initial_metadata.last_generation_time.has_value());
  EXPECT_FALSE(initial_metadata.has_error);
  EXPECT_TRUE(initial_tasks_changed_future.Wait());

  personal_context::proto::AutoTodosResponse response;
  response.mutable_last_generation_time()->set_seconds(1700000500);
  response.mutable_last_generation_time()->set_nanos(500000000);
  const base::Time expected_generation_time = base::Time::UnixEpoch() +
                                              base::Seconds(1700000500) +
                                              base::Nanoseconds(500000000);
  auto* todo = response.add_todos();
  todo->set_id("task_1");
  todo->set_title("Pay utility bill");
  todo->set_description("Due Friday");
  todo->set_importance_score(0.9f);
  todo->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);

  auto* gmail_ref = todo->add_source_references();
  gmail_ref->mutable_gmail()->mutable_message_urls()->set_desktop_web_url(
      "https://mail.google.com/mail/u/0/#inbox/abc");
  gmail_ref->mutable_gmail()->set_subject("Your monthly statement");

  auto* history_ref = todo->add_source_references();
  history_ref->mutable_chrome_history_entry()->set_url(
      "https://example.com/billing");
  history_ref->mutable_chrome_history_entry()->set_title("Billing Portal");
  history_ref->mutable_chrome_history_entry()
      ->mutable_visit_timestamp()
      ->set_seconds(1700000000);

  auto* human_action = todo->add_actions();
  human_action->set_label("Pay bill");
  human_action->mutable_human_action()->set_target_url(
      "https://example.com/pay");

  auto* view_refs_action = todo->add_actions();
  view_refs_action->set_label("Open sources");
  *view_refs_action->mutable_view_references_action()->add_references() =
      *gmail_ref;

  auto* browser_task_action = todo->add_actions();
  browser_task_action->set_label("Pay with Agent");
  browser_task_action->mutable_browser_task_action()->set_target_url(
      "https://example.com/pay");
  browser_task_action->mutable_browser_task_action()->set_action_prompt(
      "Navigate to billing portal and prepare payment.");

  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response)))));

  std::vector<launchpad::TasksGenerationMetadata> pushed_metadata;
  std::vector<launchpad::LaunchpadTask> pushed_tasks;
  {
    testing::InSequence seq;
    EXPECT_CALL(mock_page_, OnTasksGenerationStateChanged(_))
        .WillOnce([&](const launchpad::TasksGenerationMetadata& metadata) {
          pushed_metadata.push_back(metadata);
        });
    EXPECT_CALL(mock_page_, OnTasksChanged(_))
        .WillOnce([&](const std::vector<launchpad::LaunchpadTask>& tasks) {
          pushed_tasks = tasks;
        });
    EXPECT_CALL(mock_page_, OnTasksGenerationStateChanged(_))
        .WillOnce([&](const launchpad::TasksGenerationMetadata& metadata) {
          pushed_metadata.push_back(metadata);
        });
  }

  GenerateTasksFuture generate_future;
  remote_->GenerateTasks(generate_future.GetCallback());
  EXPECT_TRUE(generate_future.Get());
  mock_page_.Flush();

  // Observer notifications pushed generation start, task update, and finish.
  ASSERT_EQ(2u, pushed_metadata.size());
  EXPECT_TRUE(pushed_metadata[0].is_generating);
  EXPECT_FALSE(pushed_metadata[0].has_error);
  EXPECT_FALSE(pushed_metadata[1].is_generating);
  EXPECT_EQ(expected_generation_time, pushed_metadata[1].last_generation_time);
  EXPECT_FALSE(pushed_metadata[1].has_error);
  ASSERT_EQ(1u, pushed_tasks.size());

  const launchpad::LaunchpadTask& task = pushed_tasks[0];
  EXPECT_EQ("task_1", task.id);
  EXPECT_EQ("Pay utility bill", task.title);
  EXPECT_EQ("Due Friday", task.description);
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kActive, task.status);
  EXPECT_FLOAT_EQ(0.9f, task.importance_score);
  ASSERT_EQ(3u, task.actions.size());
  EXPECT_EQ("Pay bill", task.actions[0].label);
  const auto* human =
      std::get_if<launchpad::HumanAction>(&task.actions[0].payload);
  ASSERT_TRUE(human);
  EXPECT_EQ(GURL("https://example.com/pay"), human->target_url);
  EXPECT_EQ("Open sources", task.actions[1].label);
  const auto* view_refs =
      std::get_if<launchpad::ViewReferencesAction>(&task.actions[1].payload);
  ASSERT_TRUE(view_refs);
  ASSERT_EQ(1u, view_refs->references.size());
  EXPECT_EQ("Pay with Agent", task.actions[2].label);
  const auto* browser_task =
      std::get_if<launchpad::BrowserTaskAction>(&task.actions[2].payload);
  ASSERT_TRUE(browser_task);
  EXPECT_EQ(GURL("https://example.com/pay"), browser_task->target_url);
  EXPECT_EQ("Navigate to billing portal and prepare payment.",
            browser_task->action_prompt);
  ASSERT_EQ(2u, task.source_references.size());
  const auto* gmail =
      std::get_if<launchpad::GmailReference>(&task.source_references[0]);
  ASSERT_TRUE(gmail);
  EXPECT_EQ(GURL("https://mail.google.com/mail/u/0/#inbox/abc"), gmail->url);
  EXPECT_EQ("Your monthly statement", gmail->subject);
  const auto* history =
      std::get_if<launchpad::ChromeHistoryEntry>(&task.source_references[1]);
  ASSERT_TRUE(history);
  EXPECT_EQ(GURL("https://example.com/billing"), history->url);
  EXPECT_EQ("Billing Portal", history->title);
  EXPECT_EQ(base::Time::UnixEpoch() + base::Seconds(1700000000),
            history->visit_timestamp);

  // Subsequent `GetTasks` returns the cached task and updated metadata.
  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  ASSERT_EQ(1u, get_future.Get<0>().size());
  EXPECT_EQ("task_1", get_future.Get<0>()[0].id);
  const launchpad::TasksGenerationMetadata& final_metadata =
      get_future.Get<1>();
  EXPECT_FALSE(final_metadata.is_generating);
  EXPECT_EQ(expected_generation_time, final_metadata.last_generation_time);
  EXPECT_FALSE(final_metadata.has_error);
}

TEST_F(LaunchpadPageHandlerTest,
       GetTasks_TracksInFlightAndExternalGenerationState) {
  personal_context::FetchContextCallback pending_fetch_callback;
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::FetchContextCallback callback) {
        pending_fetch_callback = std::move(callback);
      });

  // Trigger generation externally via `LaunchpadService` (simulating another
  // surface such as Context Hub) and verify this handler's Page is notified.
  std::vector<launchpad::TasksGenerationMetadata> pushed_metadata;
  EXPECT_CALL(mock_page_, OnTasksGenerationStateChanged(_))
      .Times(2)
      .WillRepeatedly([&](const launchpad::TasksGenerationMetadata& metadata) {
        pushed_metadata.push_back(metadata);
      });
  EXPECT_CALL(mock_page_, OnTasksChanged(testing::IsEmpty())).Times(1);

  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  base::test::TestFuture<const TasksOptional&> external_generate_future;
  service->GenerateTasks(external_generate_future.GetCallback());
  mock_page_.Flush();

  ASSERT_EQ(1u, pushed_metadata.size());
  EXPECT_TRUE(pushed_metadata[0].is_generating);

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get<1>().is_generating);

  personal_context::proto::AutoTodosResponse empty_response;
  empty_response.mutable_last_generation_time()->set_seconds(1700000600);
  const base::Time expected_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000600);
  std::move(pending_fetch_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(empty_response))));
  ASSERT_TRUE(external_generate_future.Get().has_value());
  mock_page_.Flush();

  ASSERT_EQ(2u, pushed_metadata.size());
  EXPECT_FALSE(pushed_metadata[1].is_generating);
  EXPECT_EQ(expected_generation_time, pushed_metadata[1].last_generation_time);
  EXPECT_FALSE(pushed_metadata[1].has_error);
}

TEST_F(LaunchpadPageHandlerTest, GenerateTasks_ErrorReturnsFalse) {
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(2)
      .WillRepeatedly([](personal_context::proto::ContextMemoryFeature,
                         const google::protobuf::MessageLite&,
                         const personal_context::ContextMemoryRequestOptions&,
                         personal_context::FetchContextCallback callback) {
        std::move(callback).Run(
            personal_context::FetchContextResult(base::unexpected(
                personal_context::ContextMemoryError::FromExecutionError(
                    personal_context::ContextMemoryError::ExecutionError::
                        kGenericFailure))));
      });

  std::vector<launchpad::TasksGenerationMetadata> pushed_metadata;
  EXPECT_CALL(mock_page_, OnTasksGenerationStateChanged(_))
      .Times(2)
      .WillRepeatedly([&](const launchpad::TasksGenerationMetadata& metadata) {
        pushed_metadata.push_back(metadata);
      });
  EXPECT_CALL(mock_page_, OnTasksChanged(_)).Times(0);

  GenerateTasksFuture generate_future;
  remote_->GenerateTasks(generate_future.GetCallback());
  EXPECT_FALSE(generate_future.Get());
  mock_page_.Flush();

  ASSERT_EQ(2u, pushed_metadata.size());
  EXPECT_TRUE(pushed_metadata[0].is_generating);
  EXPECT_FALSE(pushed_metadata[1].is_generating);
  EXPECT_TRUE(pushed_metadata[1].has_error);
  EXPECT_FALSE(pushed_metadata[1].last_generation_time.has_value());

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_TRUE(get_future.Get<1>().has_error);
  EXPECT_FALSE(get_future.Get<1>().last_generation_time.has_value());
}

TEST_F(LaunchpadPageHandlerTest, GenerateTasks_ConcurrentCallsCoalesce) {
  personal_context::FetchContextCallback pending_fetch_callback;
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(1)
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::FetchContextCallback callback) {
        pending_fetch_callback = std::move(callback);
      });

  std::vector<launchpad::TasksGenerationMetadata> pushed_metadata;
  {
    testing::InSequence seq;
    EXPECT_CALL(mock_page_, OnTasksGenerationStateChanged(_))
        .WillOnce([&](const launchpad::TasksGenerationMetadata& metadata) {
          pushed_metadata.push_back(metadata);
        });
    EXPECT_CALL(mock_page_, OnTasksChanged(_)).Times(1);
    EXPECT_CALL(mock_page_, OnTasksGenerationStateChanged(_))
        .WillOnce([&](const launchpad::TasksGenerationMetadata& metadata) {
          pushed_metadata.push_back(metadata);
        });
  }

  GenerateTasksFuture first_future;
  GenerateTasksFuture second_future;
  remote_->GenerateTasks(first_future.GetCallback());
  remote_->GenerateTasks(second_future.GetCallback());
  remote_.FlushForTesting();
  ASSERT_TRUE(pending_fetch_callback);

  personal_context::proto::AutoTodosResponse response;
  response.mutable_last_generation_time()->set_seconds(1700000500);
  response.mutable_last_generation_time()->set_nanos(500000000);
  const base::Time expected_generation_time = base::Time::UnixEpoch() +
                                              base::Seconds(1700000500) +
                                              base::Nanoseconds(500000000);
  auto* todo = response.add_todos();
  todo->set_id("task_coalesced");
  todo->set_title("Coalesced task");
  std::move(pending_fetch_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response))));

  EXPECT_TRUE(first_future.Get());
  EXPECT_TRUE(second_future.Get());
  mock_page_.Flush();

  ASSERT_EQ(2u, pushed_metadata.size());
  EXPECT_TRUE(pushed_metadata[0].is_generating);
  EXPECT_FALSE(pushed_metadata[1].is_generating);
  EXPECT_EQ(expected_generation_time, pushed_metadata[1].last_generation_time);
  EXPECT_FALSE(pushed_metadata[1].has_error);
}

TEST_F(LaunchpadPageHandlerTest,
       GenerateTasks_OmittedServerTimestampPropagatesNullopt) {
  personal_context::proto::AutoTodosResponse response;
  auto* todo = response.add_todos();
  todo->set_id("task_no_timestamp");
  todo->set_title("Task without timestamp");

  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response)))));

  std::vector<launchpad::TasksGenerationMetadata> pushed_metadata;
  EXPECT_CALL(mock_page_, OnTasksGenerationStateChanged(_))
      .Times(2)
      .WillRepeatedly([&](const launchpad::TasksGenerationMetadata& metadata) {
        pushed_metadata.push_back(metadata);
      });
  EXPECT_CALL(mock_page_, OnTasksChanged(_)).Times(1);

  GenerateTasksFuture generate_future;
  remote_->GenerateTasks(generate_future.GetCallback());
  EXPECT_TRUE(generate_future.Get());
  mock_page_.Flush();

  ASSERT_EQ(2u, pushed_metadata.size());
  EXPECT_FALSE(pushed_metadata[1].is_generating);
  EXPECT_FALSE(pushed_metadata[1].last_generation_time.has_value());
  EXPECT_FALSE(pushed_metadata[1].has_error);

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  EXPECT_FALSE(get_future.Get<1>().last_generation_time.has_value());
}

TEST_F(LaunchpadPageHandlerTest, GetTasks_ColdStartFetchesWhenCooldownEnabled) {
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(
              personal_context::proto::AutoTodosResponse())))));
  EXPECT_CALL(mock_page_, OnTasksChanged(testing::IsEmpty()));

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get<0>().empty());
  const launchpad::TasksGenerationMetadata& metadata = get_future.Get<1>();
  EXPECT_FALSE(metadata.is_generating);
  EXPECT_FALSE(metadata.last_generation_time.has_value());
  EXPECT_FALSE(metadata.has_error);
  mock_page_.Flush();
}

TEST_F(LaunchpadPageHandlerTest, GetTasks_FailedColdStartFetchSurfacesError) {
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::unexpected(
              personal_context::ContextMemoryError::FromExecutionError(
                  personal_context::ContextMemoryError::ExecutionError::
                      kGenericFailure)))));
  base::test::TestFuture<void> state_changed_future;
  EXPECT_CALL(mock_page_,
              OnTasksGenerationStateChanged(testing::Field(
                  &launchpad::TasksGenerationMetadata::has_error, true)))
      .WillOnce([&]() { state_changed_future.SetValue(); });

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get<0>().empty());
  EXPECT_TRUE(get_future.Get<1>().has_error);
  EXPECT_TRUE(state_changed_future.Wait());
}

TEST_F(LaunchpadPageHandlerTest,
       GetTasks_ReturnsPostGenerationMetadataWhenSupersededByGenerateTasks) {
  personal_context::FetchContextCallback fetch_callback;
  personal_context::FetchContextCallback generate_callback;
  {
    testing::InSequence seq;
    EXPECT_CALL(
        *mock_personal_context_service_,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     _, _, _))
        .WillOnce(MoveArg<3>(&fetch_callback));
    EXPECT_CALL(
        *mock_personal_context_service_,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     _, _, _))
        .WillOnce(MoveArg<3>(&generate_callback));
  }

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  remote_.FlushForTesting();
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  GenerateTasksFuture generate_future;
  remote_->GenerateTasks(generate_future.GetCallback());
  remote_.FlushForTesting();
  ASSERT_TRUE(generate_callback);

  personal_context::proto::AutoTodosResponse response;
  response.mutable_last_generation_time()->set_seconds(1700000500);
  const base::Time expected_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000500);
  response.add_todos()->set_id("task_new");
  auto* other_surface_todo = response.add_todos();
  other_surface_todo->set_id("task_other_surface");
  other_surface_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_CONTEXT_HUB);
  std::move(generate_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response))));

  EXPECT_TRUE(generate_future.Get());
  ASSERT_EQ(1u, get_future.Get<0>().size());
  EXPECT_EQ("task_new", get_future.Get<0>()[0].id);
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_EQ(expected_generation_time, get_future.Get<1>().last_generation_time);
  EXPECT_FALSE(get_future.Get<1>().has_error);

  // Stale fetch completes afterwards and is ignored.
  EXPECT_CALL(mock_page_, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(mock_page_, OnTasksGenerationStateChanged(_)).Times(0);
  personal_context::proto::AutoTodosResponse stale_response;
  stale_response.add_todos()->set_id("task_stale");
  std::move(fetch_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(stale_response))));
  mock_page_.Flush();
}

TEST_F(LaunchpadPageHandlerTest,
       GetTasks_ServiceShutDownMidFetchResolvesWithDefaults) {
  personal_context::FetchContextCallback fetch_callback;
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(MoveArg<3>(&fetch_callback));

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  remote_.FlushForTesting();
  EXPECT_FALSE(get_future.IsReady());
  ASSERT_TRUE(fetch_callback);

  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  service->Shutdown();

  EXPECT_TRUE(get_future.Get<0>().empty());
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_FALSE(get_future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(get_future.Get<1>().has_error);
}

TEST_F(LaunchpadPageHandlerTest, NullServiceHandledGracefully) {
  // Tear down the existing handler before replacing the service factory so
  // `LaunchpadService`'s checked observer list is empty on destruction.
  handler_.reset();
  remote_.reset();
  mock_page_.Reset();

  LaunchpadServiceFactory::GetInstance()->SetTestingFactory(
      profile(), BrowserContextKeyedServiceFactory::TestingFactory());
  ASSERT_EQ(nullptr, LaunchpadServiceFactory::GetForProfile(profile()));

  handler_ = std::make_unique<LaunchpadPageHandler>(
      remote_.BindNewPipeAndPassReceiver(), mock_page_.BindAndGetRemote(),
      web_contents(), launchpad::TaskSurface::kNtp);

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get<0>().empty());
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_FALSE(get_future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(get_future.Get<1>().has_error);

  GenerateTasksFuture generate_future;
  remote_->GenerateTasks(generate_future.GetCallback());
  EXPECT_FALSE(generate_future.Get());

  base::test::TestFuture<bool> update_status_future;
  remote_->UpdateTaskStatus("task_1",
                            launchpad::LaunchpadTask::Status::kCompleted,
                            update_status_future.GetCallback());
  EXPECT_FALSE(update_status_future.Get());

  base::test::TestFuture<bool> run_future;
  remote_->RunTask("Book flight", run_future.GetCallback());
  EXPECT_FALSE(run_future.Get());

  base::test::TestFuture<bool> set_feedback_future;
  remote_->SetTaskFeedback(
      launchpad::TaskFeedback{.task_id = "task_1", .liked = true},
      set_feedback_future.GetCallback());
  EXPECT_FALSE(set_feedback_future.Get());

  base::test::TestFuture<const std::vector<launchpad::TaskFeedback>&>
      get_feedbacks_future;
  remote_->GetTaskFeedbacks(get_feedbacks_future.GetCallback());
  EXPECT_TRUE(get_feedbacks_future.Get().empty());

  base::test::TestFuture<bool> delete_feedback_future;
  remote_->DeleteTaskFeedback("task_1", delete_feedback_future.GetCallback());
  EXPECT_FALSE(delete_feedback_future.Get());
}

TEST_F(LaunchpadPageHandlerTest,
       UpdateTaskStatus_UpdatesCacheAndPropagatesToObservers) {
  personal_context::proto::AutoTodosResponse response;
  auto* todo1 = response.add_todos();
  todo1->set_id("task_1");
  todo1->set_title("Task 1");
  todo1->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);
  auto* todo2 = response.add_todos();
  todo2->set_id("task_2");
  todo2->set_title("Task 2");
  todo2->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);

  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response)))));

  GenerateTasksFuture generate_future;
  remote_->GenerateTasks(generate_future.GetCallback());
  ASSERT_TRUE(generate_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Attach a second handler to verify status mutations propagate across all
  // observing surfaces. Declare task vectors before the mock pages so they
  // outlive the expectations capturing them by reference.
  std::vector<launchpad::LaunchpadTask> first_page_tasks;
  std::vector<launchpad::LaunchpadTask> second_page_tasks;
  testing::NiceMock<MockLaunchpadPage> second_mock_page;
  mojo::Remote<launchpad::mojom::PageHandler> second_remote;
  LaunchpadPageHandler second_handler(
      second_remote.BindNewPipeAndPassReceiver(),
      second_mock_page.BindAndGetRemote(), web_contents(),
      launchpad::TaskSurface::kNtp);

  EXPECT_CALL(
      *mock_personal_context_service_,
      MutateContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                    _, _, _))
      .Times(3)
      .WillRepeatedly([](personal_context::proto::ContextMemoryFeature,
                         const google::protobuf::MessageLite&,
                         const personal_context::ContextMemoryRequestOptions&,
                         personal_context::MutateContextCallback callback) {
        std::move(callback).Run(personal_context::MutateContextResult(
            base::ok(personal_context::proto::Any())));
      });

  EXPECT_CALL(mock_page_, OnTasksChanged(_))
      .Times(3)
      .WillRepeatedly([&](const std::vector<launchpad::LaunchpadTask>& tasks) {
        first_page_tasks = tasks;
      });
  EXPECT_CALL(second_mock_page, OnTasksChanged(_))
      .Times(3)
      .WillRepeatedly([&](const std::vector<launchpad::LaunchpadTask>& tasks) {
        second_page_tasks = tasks;
      });

  base::test::TestFuture<bool> complete_future;
  remote_->UpdateTaskStatus("task_1",
                            launchpad::LaunchpadTask::Status::kCompleted,
                            complete_future.GetCallback());
  EXPECT_TRUE(complete_future.Get());
  mock_page_.Flush();
  second_mock_page.Flush();

  ASSERT_EQ(2u, first_page_tasks.size());
  EXPECT_EQ("task_1", first_page_tasks[0].id);
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kCompleted,
            first_page_tasks[0].status);
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kActive,
            first_page_tasks[1].status);
  ASSERT_EQ(2u, second_page_tasks.size());
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kCompleted,
            second_page_tasks[0].status);

  // Re-applying the same status succeeds without broadcasting `OnTasksChanged`.
  base::test::TestFuture<bool> noop_future;
  remote_->UpdateTaskStatus("task_1",
                            launchpad::LaunchpadTask::Status::kCompleted,
                            noop_future.GetCallback());
  EXPECT_TRUE(noop_future.Get());
  mock_page_.Flush();
  second_mock_page.Flush();

  base::test::TestFuture<bool> dismiss_future;
  remote_->UpdateTaskStatus("task_1",
                            launchpad::LaunchpadTask::Status::kDismissed,
                            dismiss_future.GetCallback());
  EXPECT_TRUE(dismiss_future.Get());
  mock_page_.Flush();
  second_mock_page.Flush();
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kDismissed,
            first_page_tasks[0].status);
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kDismissed,
            second_page_tasks[0].status);

  base::test::TestFuture<bool> reactivate_future;
  remote_->UpdateTaskStatus("task_1", launchpad::LaunchpadTask::Status::kActive,
                            reactivate_future.GetCallback());
  EXPECT_TRUE(reactivate_future.Get());
  mock_page_.Flush();
  second_mock_page.Flush();
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kActive,
            first_page_tasks[0].status);
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kActive,
            second_page_tasks[0].status);

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  ASSERT_EQ(2u, get_future.Get<0>().size());
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kActive,
            get_future.Get<0>()[0].status);
}

TEST_F(LaunchpadPageHandlerTest,
       UpdateTaskStatus_RollsBackAndReturnsFalseOnCmsError) {
  personal_context::proto::AutoTodosResponse response;
  auto* todo = response.add_todos();
  todo->set_id("task_1");
  todo->set_title("Task 1");
  todo->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);

  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response)))));

  GenerateTasksFuture generate_future;
  remote_->GenerateTasks(generate_future.GetCallback());
  ASSERT_TRUE(generate_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  {
    testing::InSequence seq;
    EXPECT_CALL(
        mock_page_,
        OnTasksChanged(testing::ElementsAre(testing::AllOf(
            testing::Field(&launchpad::LaunchpadTask::id, "task_1"),
            testing::Field(&launchpad::LaunchpadTask::status,
                           launchpad::LaunchpadTask::Status::kCompleted)))));
    EXPECT_CALL(
        mock_page_,
        OnTasksChanged(testing::ElementsAre(testing::AllOf(
            testing::Field(&launchpad::LaunchpadTask::id, "task_1"),
            testing::Field(&launchpad::LaunchpadTask::status,
                           launchpad::LaunchpadTask::Status::kActive)))));
  }
  personal_context::MutateContextCallback mutate_callback;
  EXPECT_CALL(
      *mock_personal_context_service_,
      MutateContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                    _, _, _))
      .WillOnce(MoveArg<3>(&mutate_callback));

  base::test::TestFuture<bool> update_future;
  remote_->UpdateTaskStatus("task_1",
                            launchpad::LaunchpadTask::Status::kCompleted,
                            update_future.GetCallback());
  remote_.FlushForTesting();
  mock_page_.Flush();
  ASSERT_TRUE(mutate_callback);
  EXPECT_FALSE(update_future.IsReady());

  std::move(mutate_callback)
      .Run(personal_context::MutateContextResult(base::unexpected(
          personal_context::ContextMemoryError::FromExecutionError(
              personal_context::ContextMemoryError::ExecutionError::
                  kGenericFailure))));
  EXPECT_FALSE(update_future.Get());
  mock_page_.Flush();

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  ASSERT_EQ(1u, get_future.Get<0>().size());
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kActive,
            get_future.Get<0>()[0].status);
}

TEST_F(LaunchpadPageHandlerTest, UpdateTaskStatus_AllowedWhileGenerating) {
  personal_context::proto::AutoTodosResponse initial_response;
  auto* todo = initial_response.add_todos();
  todo->set_id("task_1");
  todo->set_title("Task 1");
  todo->set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);

  personal_context::FetchContextCallback pending_fetch_callback;
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(initial_response)))))
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::FetchContextCallback callback) {
        pending_fetch_callback = std::move(callback);
      });

  GenerateTasksFuture initial_generate_future;
  remote_->GenerateTasks(initial_generate_future.GetCallback());
  ASSERT_TRUE(initial_generate_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  EXPECT_CALL(
      mock_page_,
      OnTasksChanged(ElementsAre(AllOf(
          testing::Field(&launchpad::LaunchpadTask::id, "task_1"),
          testing::Field(&launchpad::LaunchpadTask::status,
                         launchpad::LaunchpadTask::Status::kCompleted)))));
  personal_context::MutateContextCallback mutate_callback;
  EXPECT_CALL(
      *mock_personal_context_service_,
      MutateContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                    _, _, _))
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::MutateContextCallback callback) {
        mutate_callback = std::move(callback);
      });

  GenerateTasksFuture in_flight_generate_future;
  remote_->GenerateTasks(in_flight_generate_future.GetCallback());
  remote_.FlushForTesting();
  ASSERT_TRUE(pending_fetch_callback);

  base::test::TestFuture<bool> update_future;
  remote_->UpdateTaskStatus("task_1",
                            launchpad::LaunchpadTask::Status::kCompleted,
                            update_future.GetCallback());
  remote_.FlushForTesting();
  mock_page_.Flush();
  ASSERT_TRUE(mutate_callback);
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  std::move(mutate_callback)
      .Run(personal_context::MutateContextResult(
          base::ok(personal_context::proto::Any())));
  EXPECT_TRUE(update_future.Get());

  EXPECT_CALL(mock_page_, OnTasksChanged(_));
  std::move(pending_fetch_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(initial_response))));
  EXPECT_TRUE(in_flight_generate_future.Get());
}

TEST_F(LaunchpadPageHandlerTest,
       UpdateTaskStatus_EmptyOrUnknownIdReturnsFalse) {
  EXPECT_CALL(mock_page_, OnTasksChanged(_)).Times(0);
  EXPECT_CALL(*mock_personal_context_service_, MutateContext(_, _, _, _))
      .Times(0);

  base::test::TestFuture<bool> empty_id_future;
  remote_->UpdateTaskStatus("", launchpad::LaunchpadTask::Status::kCompleted,
                            empty_id_future.GetCallback());
  EXPECT_FALSE(empty_id_future.Get());

  base::test::TestFuture<bool> missing_id_future;
  remote_->UpdateTaskStatus("missing_task",
                            launchpad::LaunchpadTask::Status::kDismissed,
                            missing_id_future.GetCallback());
  EXPECT_FALSE(missing_id_future.Get());
  mock_page_.Flush();
}

TEST_F(LaunchpadPageHandlerTest, RunTask_InvokesGlicAutoBrowse) {
  testing::NiceMock<glic::MockGlicInstance> mock_instance;
  std::optional<glic::GlicInvokeOptions> captured_options;
  EXPECT_CALL(
      *mock_glic_service_,
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .WillOnce([&](glic::InvokeWithAutoSubmitPasskey,
                    glic::GlicInvokeOptions options,
                    glic::GlicInvokeWithAutoSubmitOptions) {
        captured_options = std::move(options);
        return mock_instance.GetWeakPtr();
      });

  base::test::TestFuture<bool> future;
  remote_->RunTask("Complete RSVP form https://example.com/rsvp",
                   future.GetCallback());
  EXPECT_TRUE(future.Get());

  ASSERT_TRUE(captured_options.has_value());
  EXPECT_EQ(glic::mojom::FeatureMode::kActuation,
            captured_options->feature_mode);
  EXPECT_THAT(
      captured_options->prompts,
      testing::ElementsAre("Complete RSVP form https://example.com/rsvp"));
}

TEST_F(LaunchpadPageHandlerTest, RunTask_GuardPathsReturnFalse) {
  EXPECT_CALL(
      *mock_glic_service_,
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .Times(0);

  base::test::TestFuture<bool> empty_prompt_future;
  remote_->RunTask("", empty_prompt_future.GetCallback());
  EXPECT_FALSE(empty_prompt_future.Get());

  base::test::TestFuture<bool> oversized_prompt_future;
  remote_->RunTask(
      std::string(launchpad::mojom::kMaxRunTaskPromptLength + 1, 'a'),
      oversized_prompt_future.GetCallback());
  EXPECT_FALSE(oversized_prompt_future.Get());

  webui::SetBrowserWindowInterface(web_contents(), nullptr);
  base::test::TestFuture<bool> null_window_future;
  remote_->RunTask("Book flight", null_window_future.GetCallback());
  EXPECT_FALSE(null_window_future.Get());
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_FiltersDisallowedUrlsCapsAtTenAndGroupsTabs) {
  std::vector<GURL> opened_urls;
  EnableTestTabOpening(opened_urls);

  std::vector<GURL> input = {
      GURL("chrome://settings"),
      GURL("file:///etc/passwd"),
      GURL("javascript:void(0)"),
  };
  std::vector<GURL> expected_urls;
  const int max_urls =
      static_cast<int>(launchpad::mojom::kMaxUrlsToOpenInTabGroup);
  for (int i = 0; i < max_urls + 2; ++i) {
    GURL url("https://example.com/item/" + base::NumberToString(i));
    input.push_back(url);
    if (i < max_urls) {
      expected_urls.push_back(url);
    }
  }

  EXPECT_CALL(mock_window_, Show()).Times(1);

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup("Apartment Search", input, future.GetCallback());
  EXPECT_TRUE(future.Get());

  EXPECT_EQ(expected_urls, opened_urls);
  ASSERT_EQ(max_urls, tab_strip_model_->count());
  EXPECT_EQ(0, tab_strip_model_->active_index());

  std::optional<tab_groups::TabGroupId> group_id =
      tab_strip_model_->GetTabGroupForTab(0);
  ASSERT_TRUE(group_id.has_value());
  for (int i = 1; i < max_urls; ++i) {
    EXPECT_EQ(group_id, tab_strip_model_->GetTabGroupForTab(i));
  }
  const TabGroup* tab_group =
      tab_strip_model_->group_model()->GetTabGroup(*group_id);
  ASSERT_TRUE(tab_group);
  EXPECT_EQ(u"Apartment Search", tab_group->visual_data()->title());
  EXPECT_EQ(tab_groups::TabGroupColorId::kBlue,
            tab_group->visual_data()->color());
}

TEST_F(
    LaunchpadPageHandlerTest,
    OpenUrlsInTabGroup_NonAppendAndGroupedActiveTabGroupsAllAndActivatesFirst) {
  // Populate [0: active NTP, 1: existing tab] inside an existing tab group.
  tab_strip_model_->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/true);
  tab_strip_model_->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/false);
  const tab_groups::TabGroupId existing_group =
      tab_strip_model_->AddToNewGroup({0, 1});
  tab_strip_model_->ActivateTabAt(0);

  // Simulate non-append insertion at index 1 inside `existing_group` so each
  // new tab shifts earlier opened tabs right AND `AddToNewGroup` must move the
  // new tabs past `existing_group`.
  std::vector<content::WebContents*> opened_contents;
  ON_CALL(mock_browser_window_, OpenURL(_, _))
      .WillByDefault([this, existing_group, &opened_contents](
                         const content::OpenURLParams& params,
                         base::OnceCallback<void(content::NavigationHandle&)>) {
        EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
            params.transition, ui::PAGE_TRANSITION_AUTO_BOOKMARK));
        std::unique_ptr<content::WebContents> new_contents =
            content::WebContentsTester::CreateTestWebContents(profile(),
                                                              nullptr);
        content::WebContents* raw_contents = new_contents.get();
        opened_contents.push_back(raw_contents);
        tab_strip_model_->InsertWebContentsAt(
            1, std::move(new_contents), AddTabTypes::ADD_NONE, existing_group);
        return raw_contents;
      });

  EXPECT_CALL(mock_window_, Show()).Times(1);

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup(
      "Trip Planning",
      {GURL("https://example.com/1"), GURL("https://example.com/2"),
       GURL("https://example.com/3")},
      future.GetCallback());
  EXPECT_TRUE(future.Get());

  ASSERT_EQ(5, tab_strip_model_->count());
  ASSERT_EQ(3u, opened_contents.size());

  // The first opened URL's tab must be active (not the existing tab at index
  // 1).
  EXPECT_EQ(opened_contents[0], tab_strip_model_->GetActiveWebContents());

  // All 3 newly opened tabs must belong to the same new blue group, distinct
  // from `existing_group`.
  const int first_index =
      tab_strip_model_->GetIndexOfWebContents(opened_contents[0]);
  ASSERT_NE(TabStripModel::kNoTab, first_index);
  std::optional<tab_groups::TabGroupId> new_group =
      tab_strip_model_->GetTabGroupForTab(first_index);
  ASSERT_TRUE(new_group.has_value());
  EXPECT_NE(existing_group, *new_group);
  for (content::WebContents* contents : opened_contents) {
    const int idx = tab_strip_model_->GetIndexOfWebContents(contents);
    ASSERT_NE(TabStripModel::kNoTab, idx);
    EXPECT_EQ(new_group, tab_strip_model_->GetTabGroupForTab(idx));
  }
  const TabGroup* tab_group =
      tab_strip_model_->group_model()->GetTabGroup(*new_group);
  ASSERT_TRUE(tab_group);
  EXPECT_EQ(u"Trip Planning", tab_group->visual_data()->title());
  EXPECT_EQ(tab_groups::TabGroupColorId::kBlue,
            tab_group->visual_data()->color());
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_NullBrowserWindowOrUnsupportedTabGroupsReturnsFalse) {
  EXPECT_CALL(mock_browser_window_, OpenURL(_, _)).Times(0);

  webui::SetBrowserWindowInterface(web_contents(), nullptr);
  base::test::TestFuture<bool> null_window_future;
  remote_->OpenUrlsInTabGroup("Group", {GURL("https://example.com/1")},
                              null_window_future.GetCallback());
  EXPECT_FALSE(null_window_future.Get());

  webui::SetBrowserWindowInterface(web_contents(), &mock_browser_window_);
  TabStripModel no_groups_tab_strip(&tab_strip_model_delegate_, profile(),
                                    /*group_model_factory=*/nullptr);
  ASSERT_FALSE(no_groups_tab_strip.SupportsTabGroups());
  ON_CALL(mock_browser_window_, GetTabStripModel())
      .WillByDefault(testing::Return(&no_groups_tab_strip));

  base::test::TestFuture<bool> unsupported_groups_future;
  remote_->OpenUrlsInTabGroup("Group", {GURL("https://example.com/1")},
                              unsupported_groups_future.GetCallback());
  EXPECT_FALSE(unsupported_groups_future.Get());

  ON_CALL(mock_browser_window_, GetTabStripModel())
      .WillByDefault(testing::Return(tab_strip_model_.get()));
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_NoValidWebUrlsReturnsFalse) {
  EXPECT_CALL(mock_browser_window_, OpenURL(_, _)).Times(0);

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup(
      "Invalid Group",
      {GURL("chrome://settings"), GURL("javascript:alert(1)"), GURL()},
      future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_AllOpenUrlFailuresReturnsFalse) {
  EXPECT_CALL(mock_browser_window_, OpenURL(_, _))
      .Times(2)
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(mock_window_, Show()).Times(0);

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup(
      "Failed Group",
      {GURL("https://example.com/1"), GURL("https://example.com/2")},
      future.GetCallback());
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(0, tab_strip_model_->count());
}

TEST_F(LaunchpadPageHandlerTest, OpenUrlsInTabGroup_TruncatesLongGroupLabel) {
  std::vector<GURL> opened_urls;
  EnableTestTabOpening(opened_urls);

  // Place a 2-byte UTF-8 character (`é`, 0xC3 0xA9) straddling the cap so we
  // verify truncation stops on a valid UTF-8 code-point boundary.
  std::string long_label(launchpad::mojom::kMaxTabGroupLabelLength - 1, 'a');
  long_label += "\xC3\xA9";
  long_label += "tail";

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup(long_label, {GURL("https://example.com/1")},
                              future.GetCallback());
  EXPECT_TRUE(future.Get());

  ASSERT_EQ(1, tab_strip_model_->count());
  std::optional<tab_groups::TabGroupId> group_id =
      tab_strip_model_->GetTabGroupForTab(0);
  ASSERT_TRUE(group_id.has_value());
  const TabGroup* tab_group =
      tab_strip_model_->group_model()->GetTabGroup(*group_id);
  ASSERT_TRUE(tab_group);
  EXPECT_EQ(std::u16string(launchpad::mojom::kMaxTabGroupLabelLength - 1, u'a'),
            tab_group->visual_data()->title());
}

TEST_F(LaunchpadPageHandlerTest, OpenUrlsInTabGroup_UnpinsCreatedTabGroup) {
  EnableTestTabOpening();

  auto* mock_sync_service = SetUpMockTabGroupSyncService();
  ASSERT_TRUE(mock_sync_service);

  const base::Uuid test_guid = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault([test_guid](const tab_groups::LocalTabGroupID& local_id) {
        return tab_groups::SavedTabGroup(u"Research Todo",
                                         tab_groups::TabGroupColorId::kBlue, {},
                                         /*position=*/0, test_guid, local_id);
      });

  EXPECT_CALL(*mock_sync_service,
              UpdateGroupPosition(test_guid, std::optional<bool>(false),
                                  std::optional<int>(std::nullopt)));

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup(
      "Research Todo",
      {GURL("https://example.com/1"), GURL("https://example.com/2")},
      future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_DefersUnpinUntilTabGroupSyncServiceInitialized) {
  EnableTestTabOpening();

  auto* mock_sync_service = SetUpMockTabGroupSyncService();
  ASSERT_TRUE(mock_sync_service);

  tab_groups::TabGroupSyncService::Observer* captured_observer = nullptr;
  EXPECT_CALL(*mock_sync_service, AddObserver(_))
      .WillOnce([&](tab_groups::TabGroupSyncService::Observer* observer) {
        captured_observer = observer;
      });
  EXPECT_CALL(*mock_sync_service, RemoveObserver(_)).Times(0);

  // Simulate `TabGroupSyncService` not yet initialized: `GetGroup()` returns
  // `std::nullopt` during `OpenUrlsInTabGroup`.
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault(testing::Return(std::nullopt));
  EXPECT_CALL(*mock_sync_service, UpdateGroupPosition(_, _, _)).Times(0);

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup(
      "Research Todo",
      {GURL("https://example.com/1"), GURL("https://example.com/2")},
      future.GetCallback());
  EXPECT_TRUE(future.Get());
  ASSERT_TRUE(captured_observer);
  testing::Mock::VerifyAndClearExpectations(mock_sync_service);

  // Once `TabGroupSyncService` finishes initializing and drains its pending
  // `AddGroup` action, `OnInitialized()` unpins the group and stops observing.
  const base::Uuid test_guid = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault([test_guid](const tab_groups::LocalTabGroupID& local_id) {
        return tab_groups::SavedTabGroup(u"Research Todo",
                                         tab_groups::TabGroupColorId::kBlue, {},
                                         /*position=*/0, test_guid, local_id);
      });
  EXPECT_CALL(*mock_sync_service,
              UpdateGroupPosition(test_guid, std::optional<bool>(false),
                                  std::optional<int>(std::nullopt)));
  EXPECT_CALL(*mock_sync_service, RemoveObserver(captured_observer));

  captured_observer->OnInitialized();
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_DoesNotUpdateAlreadyUnpinnedGroup) {
  EnableTestTabOpening();

  auto* mock_sync_service = SetUpMockTabGroupSyncService();
  ASSERT_TRUE(mock_sync_service);

  const base::Uuid test_guid = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault([test_guid](const tab_groups::LocalTabGroupID& local_id) {
        return tab_groups::SavedTabGroup(
            u"Research Todo", tab_groups::TabGroupColorId::kBlue, {},
            /*position=*/std::nullopt, test_guid, local_id);
      });

  EXPECT_CALL(*mock_sync_service, UpdateGroupPosition(_, _, _)).Times(0);
  EXPECT_CALL(*mock_sync_service, AddObserver(_)).Times(0);

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup("Research Todo", {GURL("https://example.com/1")},
                              future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_DeferredUnpinSurvivesHandlerDestruction) {
  EnableTestTabOpening();

  auto* mock_sync_service = SetUpMockTabGroupSyncService();
  ASSERT_TRUE(mock_sync_service);

  tab_groups::TabGroupSyncService::Observer* captured_observer = nullptr;
  EXPECT_CALL(*mock_sync_service, AddObserver(_))
      .WillOnce([&](tab_groups::TabGroupSyncService::Observer* observer) {
        captured_observer = observer;
      });
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault(testing::Return(std::nullopt));

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup("Research Todo", {GURL("https://example.com/1")},
                              future.GetCallback());
  EXPECT_TRUE(future.Get());
  ASSERT_TRUE(captured_observer);

  // Simulate closing the WebUI tab before `TabGroupSyncService` finishes
  // initializing.
  handler_.reset();
  remote_.reset();
  testing::Mock::VerifyAndClearExpectations(mock_sync_service);

  const base::Uuid test_guid = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault([test_guid](const tab_groups::LocalTabGroupID& local_id) {
        return tab_groups::SavedTabGroup(u"Research Todo",
                                         tab_groups::TabGroupColorId::kBlue, {},
                                         /*position=*/0, test_guid, local_id);
      });
  EXPECT_CALL(*mock_sync_service,
              UpdateGroupPosition(test_guid, std::optional<bool>(false),
                                  std::optional<int>(std::nullopt)));
  EXPECT_CALL(*mock_sync_service, RemoveObserver(captured_observer));

  captured_observer->OnInitialized();
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_SyncServiceDestroyedBeforeInitialization) {
  EnableTestTabOpening();

  auto* mock_sync_service = SetUpMockTabGroupSyncService();
  ASSERT_TRUE(mock_sync_service);

  tab_groups::TabGroupSyncService::Observer* captured_observer = nullptr;
  EXPECT_CALL(*mock_sync_service, AddObserver(_))
      .WillOnce([&](tab_groups::TabGroupSyncService::Observer* observer) {
        captured_observer = observer;
      });
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault(testing::Return(std::nullopt));

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup("Research Todo", {GURL("https://example.com/1")},
                              future.GetCallback());
  EXPECT_TRUE(future.Get());
  ASSERT_TRUE(captured_observer);

  EXPECT_CALL(*mock_sync_service, RemoveObserver(captured_observer));
  captured_observer->OnWillBeDestroyed();
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_SyncInitializedOnAddObserverResetsObservation) {
  EnableTestTabOpening();

  auto* mock_sync_service = SetUpMockTabGroupSyncService();
  ASSERT_TRUE(mock_sync_service);

  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault(testing::Return(std::nullopt));
  EXPECT_CALL(*mock_sync_service, AddObserver(_))
      .WillOnce([](tab_groups::TabGroupSyncService::Observer* observer) {
        observer->OnInitialized();
      });
  EXPECT_CALL(*mock_sync_service, RemoveObserver(_)).Times(1);
  EXPECT_CALL(*mock_sync_service, UpdateGroupPosition(_, _, _)).Times(0);

  base::test::TestFuture<bool> future;
  remote_->OpenUrlsInTabGroup("Research Todo", {GURL("https://example.com/1")},
                              future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_DefersMultipleGroupsUntilInitialized) {
  EnableTestTabOpening();

  auto* mock_sync_service = SetUpMockTabGroupSyncService();
  ASSERT_TRUE(mock_sync_service);

  tab_groups::TabGroupSyncService::Observer* captured_observer = nullptr;
  EXPECT_CALL(*mock_sync_service, AddObserver(_))
      .Times(1)
      .WillOnce([&](tab_groups::TabGroupSyncService::Observer* observer) {
        captured_observer = observer;
      });
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault(testing::Return(std::nullopt));

  base::test::TestFuture<bool> first_future;
  remote_->OpenUrlsInTabGroup("Group 1", {GURL("https://example.com/1")},
                              first_future.GetCallback());
  EXPECT_TRUE(first_future.Get());
  ASSERT_TRUE(captured_observer);

  base::test::TestFuture<bool> second_future;
  remote_->OpenUrlsInTabGroup("Group 2", {GURL("https://example.com/2")},
                              second_future.GetCallback());
  EXPECT_TRUE(second_future.Get());

  std::optional<tab_groups::TabGroupId> first_group_id =
      tab_strip_model_->GetTabGroupForTab(0);
  std::optional<tab_groups::TabGroupId> second_group_id =
      tab_strip_model_->GetTabGroupForTab(1);
  ASSERT_TRUE(first_group_id.has_value());
  ASSERT_TRUE(second_group_id.has_value());
  ASSERT_NE(first_group_id, second_group_id);
  testing::Mock::VerifyAndClearExpectations(mock_sync_service);

  const base::Uuid first_guid = base::Uuid::GenerateRandomV4();
  const base::Uuid second_guid = base::Uuid::GenerateRandomV4();
  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault([&](const tab_groups::LocalTabGroupID& local_id)
                         -> std::optional<tab_groups::SavedTabGroup> {
        if (local_id == *first_group_id) {
          return tab_groups::SavedTabGroup(
              u"Group 1", tab_groups::TabGroupColorId::kBlue, {},
              /*position=*/0, first_guid, local_id);
        }
        if (local_id == *second_group_id) {
          return tab_groups::SavedTabGroup(
              u"Group 2", tab_groups::TabGroupColorId::kBlue, {},
              /*position=*/0, second_guid, local_id);
        }
        return std::nullopt;
      });

  EXPECT_CALL(*mock_sync_service,
              UpdateGroupPosition(first_guid, std::optional<bool>(false),
                                  std::optional<int>(std::nullopt)));
  EXPECT_CALL(*mock_sync_service,
              UpdateGroupPosition(second_guid, std::optional<bool>(false),
                                  std::optional<int>(std::nullopt)));
  EXPECT_CALL(*mock_sync_service, RemoveObserver(captured_observer));

  captured_observer->OnInitialized();
}

TEST_F(LaunchpadPageHandlerTest,
       OpenUrlsInTabGroup_PostInitNullGroupSkipsObservation) {
  EnableTestTabOpening();

  auto* mock_sync_service = SetUpMockTabGroupSyncService();
  ASSERT_TRUE(mock_sync_service);

  ON_CALL(*mock_sync_service,
          GetGroup(testing::A<const tab_groups::LocalTabGroupID&>()))
      .WillByDefault(testing::Return(std::nullopt));
  EXPECT_CALL(*mock_sync_service, AddObserver(_))
      .Times(1)
      .WillOnce([](tab_groups::TabGroupSyncService::Observer* observer) {
        observer->OnInitialized();
      });
  EXPECT_CALL(*mock_sync_service, RemoveObserver(_)).Times(1);

  base::test::TestFuture<bool> first_future;
  remote_->OpenUrlsInTabGroup("Group 1", {GURL("https://example.com/1")},
                              first_future.GetCallback());
  EXPECT_TRUE(first_future.Get());
  testing::Mock::VerifyAndClearExpectations(mock_sync_service);

  // Subsequent call after `OnInitialized()` short-circuits without
  // re-observing.
  EXPECT_CALL(*mock_sync_service, AddObserver(_)).Times(0);
  base::test::TestFuture<bool> second_future;
  remote_->OpenUrlsInTabGroup("Group 2", {GURL("https://example.com/2")},
                              second_future.GetCallback());
  EXPECT_TRUE(second_future.Get());
}

class LaunchpadPageHandlerDeadlineMockTimeTest
    : public LaunchpadPageHandlerTest {
 protected:
  LaunchpadPageHandlerDeadlineMockTimeTest()
      : LaunchpadPageHandlerTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  base::Time AdvanceClockToNoon() {
    base::Time::Exploded local_tomorrow;
    (base::Time::Now() + base::Days(1)).LocalExplode(&local_tomorrow);
    base::Time target_noon;
    EXPECT_TRUE(base::Time::FromLocalExploded(
        {.year = local_tomorrow.year,
         .month = local_tomorrow.month,
         .day_of_month = local_tomorrow.day_of_month,
         .hour = 12},
        &target_noon));
    EXPECT_GT(target_noon, base::Time::Now());
    task_environment()->AdvanceClock(target_noon - base::Time::Now());
    return base::Time::Now();
  }

  void ExpectFetchTimedTask(const std::string& id,
                            const std::string& title,
                            base::Time deadline) {
    personal_context::proto::AutoTodosResponse response;
    auto* timed_todo = response.add_todos();
    timed_todo->set_id(id);
    timed_todo->set_title(title);
    timed_todo->mutable_deadline()->mutable_time()->set_seconds(
        (deadline - base::Time::UnixEpoch()).InSeconds());
    EXPECT_CALL(
        *mock_personal_context_service_,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     _, _, _))
        .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
            base::ok(SerializeAutoTodosResponse(response)))));
  }
};

TEST_F(LaunchpadPageHandlerDeadlineMockTimeTest,
       PopulatesAndRefreshesDeadlineLabels) {
  const base::Time now = AdvanceClockToNoon();
  ExpectFetchTimedTask("timed_task", "Timed Task", now + base::Minutes(5));

  // GenerateTasks triggers `ServiceObserver::OnTasksChanged` ->
  // `HandleServiceTasksChanged`, which populates `deadline_label` and arms
  // `deadline_label_timer_`.
  EXPECT_CALL(mock_page_,
              OnTasksChanged(testing::ElementsAre(testing::AllOf(
                  testing::Field(&launchpad::LaunchpadTask::id, "timed_task"),
                  testing::Field(&launchpad::LaunchpadTask::deadline_label,
                                 "Due in 5 min")))));
  GenerateTasksFuture gen_future;
  remote_->GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(gen_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  ASSERT_EQ(get_future.Get<0>().size(), 1u);
  EXPECT_EQ(get_future.Get<0>()[0].deadline_label, "Due in 5 min");

  // After 1 minute, the handler's label timer pushes the updated countdown.
  EXPECT_CALL(mock_page_,
              OnTasksChanged(testing::ElementsAre(testing::AllOf(
                  testing::Field(&launchpad::LaunchpadTask::id, "timed_task"),
                  testing::Field(&launchpad::LaunchpadTask::deadline_label,
                                 "Due in 4 min")))));
  task_environment()->FastForwardBy(base::Minutes(1));
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Completing the task clears `deadline_label` and stops
  // `deadline_label_timer_`.
  EXPECT_CALL(
      *mock_personal_context_service_,
      MutateContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                    _, _, _))
      .WillOnce([](personal_context::proto::ContextMemoryFeature,
                   const google::protobuf::MessageLite&,
                   const personal_context::ContextMemoryRequestOptions&,
                   personal_context::MutateContextCallback callback) {
        std::move(callback).Run(personal_context::MutateContextResult(
            base::ok(personal_context::proto::Any())));
      });
  EXPECT_CALL(
      mock_page_,
      OnTasksChanged(testing::ElementsAre(testing::AllOf(
          testing::Field(&launchpad::LaunchpadTask::id, "timed_task"),
          testing::Field(&launchpad::LaunchpadTask::deadline_label, "")))));
  base::test::TestFuture<bool> status_future;
  remote_->UpdateTaskStatus("timed_task",
                            launchpad::LaunchpadTask::Status::kCompleted,
                            status_future.GetCallback());
  EXPECT_TRUE(status_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  EXPECT_CALL(mock_page_, OnTasksChanged(testing::_)).Times(0);
  task_environment()->FastForwardBy(base::Minutes(2));
  mock_page_.Flush();
}

TEST_F(LaunchpadPageHandlerDeadlineMockTimeTest,
       GetTasksArmsDeadlineLabelTimerWithoutPriorGenerate) {
  const base::Time now = AdvanceClockToNoon();

  // Populate `LaunchpadService` directly while no handler is observing it.
  handler_.reset();
  remote_.reset();
  mock_page_.Reset();

  ExpectFetchTimedTask("preexisting_task", "Preexisting Task",
                       now + base::Minutes(5));

  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  base::test::TestFuture<
      const std::optional<std::vector<launchpad::LaunchpadTask>>&>
      gen_future;
  service->GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());

  // Attach a fresh handler and call GetTasks() directly without
  // GenerateTasks().
  handler_ = std::make_unique<LaunchpadPageHandler>(
      remote_.BindNewPipeAndPassReceiver(), mock_page_.BindAndGetRemote(),
      web_contents(), launchpad::TaskSurface::kNtp);

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  ASSERT_EQ(get_future.Get<0>().size(), 1u);
  EXPECT_EQ(get_future.Get<0>()[0].deadline_label, "Due in 5 min");

  // After 1 minute, `OnGetTasksCompleted()`'s armed timer pushes "Due in 4
  // min".
  EXPECT_CALL(
      mock_page_,
      OnTasksChanged(testing::ElementsAre(testing::AllOf(
          testing::Field(&launchpad::LaunchpadTask::id, "preexisting_task"),
          testing::Field(&launchpad::LaunchpadTask::deadline_label,
                         "Due in 4 min")))));
  task_environment()->FastForwardBy(base::Minutes(1));
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Fast-forwarding past the remaining 4 minutes updates the countdown each
  // minute and drops the expired task via
  // `LaunchpadService::OnDeadlineTimerFired()`.
  {
    testing::InSequence seq;
    EXPECT_CALL(
        mock_page_,
        OnTasksChanged(testing::ElementsAre(testing::Field(
            &launchpad::LaunchpadTask::deadline_label, "Due in 3 min"))));
    EXPECT_CALL(
        mock_page_,
        OnTasksChanged(testing::ElementsAre(testing::Field(
            &launchpad::LaunchpadTask::deadline_label, "Due in 2 min"))));
    EXPECT_CALL(
        mock_page_,
        OnTasksChanged(testing::ElementsAre(testing::Field(
            &launchpad::LaunchpadTask::deadline_label, "Due in 1 min"))));
    EXPECT_CALL(mock_page_, OnTasksChanged(testing::IsEmpty()));
  }
  task_environment()->FastForwardBy(base::Minutes(4));
  mock_page_.Flush();
}

TEST_F(LaunchpadPageHandlerDeadlineMockTimeTest,
       DestroyingHandlerWithArmedDeadlineLabelTimerIsSafe) {
  const base::Time now = AdvanceClockToNoon();
  ExpectFetchTimedTask("timed_task", "Timed Task", now + base::Minutes(5));

  GenerateTasksFuture gen_future;
  remote_->GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(gen_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Destroy the handler while `deadline_label_timer_` is armed and advance
  // past both the label update and deadline expiration.
  handler_.reset();
  remote_.reset();
  EXPECT_CALL(mock_page_, OnTasksChanged(testing::_)).Times(0);
  task_environment()->FastForwardBy(base::Minutes(6));
  mock_page_.Flush();
}

TEST_F(LaunchpadPageHandlerDeadlineMockTimeTest,
       PrunesExpiredTaskWhenLabelTimerFires) {
  const base::Time now = AdvanceClockToNoon();
  ExpectFetchTimedTask("timed_task", "Timed Task", now + base::Minutes(5));

  GenerateTasksFuture gen_future;
  remote_->GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(gen_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Advance the clock past expiration without running `LaunchpadService`'s
  // timer yet, then invoke `OnDeadlineLabelTimerFired()` to verify handler-side
  // pruning.
  task_environment()->AdvanceClock(base::Minutes(5));
  EXPECT_CALL(mock_page_, OnTasksChanged(testing::IsEmpty()));
  handler_->FireDeadlineLabelTimerForTesting();
  mock_page_.Flush();
}

TEST_F(LaunchpadPageHandlerDeadlineMockTimeTest,
       EarlyDeadlineLabelTimerFireReArmsWithoutNotifying) {
  const base::Time now = AdvanceClockToNoon();
  ExpectFetchTimedTask("timed_task", "Timed Task", now + base::Minutes(5));

  GenerateTasksFuture gen_future;
  remote_->GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(gen_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // An early timer wakeup before `next_deadline_label_update_` re-arms the
  // timer without emitting `OnTasksChanged()`.
  task_environment()->AdvanceClock(base::Seconds(30));
  EXPECT_CALL(mock_page_, OnTasksChanged(testing::_)).Times(0);
  handler_->FireDeadlineLabelTimerForTesting();
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Advancing the remaining 30 seconds fires the re-armed timer as expected.
  EXPECT_CALL(mock_page_,
              OnTasksChanged(testing::ElementsAre(testing::Field(
                  &launchpad::LaunchpadTask::deadline_label, "Due in 4 min"))));
  task_environment()->FastForwardBy(base::Seconds(30));
  mock_page_.Flush();
}

TEST_F(LaunchpadPageHandlerDeadlineMockTimeTest,
       MultiDayMidnightSkipsOnTasksChangedWhenLabelUnchanged) {
  const base::Time now = AdvanceClockToNoon();
  base::Time::Exploded target_date_exploded;
  (now + base::Days(3)).LocalExplode(&target_date_exploded);

  personal_context::proto::AutoTodosResponse response;
  auto* date_todo = response.add_todos();
  date_todo->set_id("date_task");
  date_todo->set_title("Date Task");
  auto* date_proto = date_todo->mutable_deadline()->mutable_date();
  date_proto->set_year(target_date_exploded.year);
  date_proto->set_month(target_date_exploded.month);
  date_proto->set_day(target_date_exploded.day_of_month);
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response)))));

  std::string initial_label;
  EXPECT_CALL(mock_page_, OnTasksChanged(_))
      .WillOnce([&](const std::vector<launchpad::LaunchpadTask>& tasks) {
        ASSERT_EQ(tasks.size(), 1u);
        initial_label = tasks[0].deadline_label;
      });
  GenerateTasksFuture gen_future;
  remote_->GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(gen_future.Get());
  mock_page_.Flush();
  EXPECT_FALSE(initial_label.empty());
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Crossing the first midnight leaves the task 2 days away, so its formatted
  // short-date label is unchanged and `OnTasksChanged()` is not emitted.
  // Advance the mock clock first to avoid pumping unrelated 12+ hour timers.
  const base::Time first_midnight = now.NextLocalMidnight();
  EXPECT_CALL(mock_page_, OnTasksChanged(testing::_)).Times(0);
  task_environment()->AdvanceClock(first_midnight - base::Time::Now() -
                                   base::Seconds(1));
  task_environment()->FastForwardBy(base::Seconds(1));
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Crossing the second midnight brings the task to 1 day away ("Due
  // tomorrow"), so `OnTasksChanged()` is emitted with the new label.
  const base::Time second_midnight = first_midnight.NextLocalMidnight();
  EXPECT_CALL(mock_page_,
              OnTasksChanged(testing::ElementsAre(testing::Field(
                  &launchpad::LaunchpadTask::deadline_label, "Due tomorrow"))));
  task_environment()->AdvanceClock(second_midnight - base::Time::Now() -
                                   base::Seconds(1));
  task_environment()->FastForwardBy(base::Seconds(1));
  mock_page_.Flush();
}

TEST(LaunchpadPageHandlerFeatureTest, PageHandlerFactoryGatedByLaunchpadFlag) {
  {
    base::test::ScopedFeatureList disabled_features;
    disabled_features.InitAndDisableFeature(launchpad::features::kLaunchpad);
    mojo::BinderMap map;
    map.Add<launchpad::mojom::PageHandlerFactory>(base::BindRepeating(
        [](mojo::PendingReceiver<launchpad::mojom::PageHandlerFactory>) {}));
    EXPECT_FALSE(map.Contains<launchpad::mojom::PageHandlerFactory>());
  }
  {
    base::test::ScopedFeatureList enabled_features;
    enabled_features.InitAndEnableFeature(launchpad::features::kLaunchpad);
    mojo::BinderMap map;
    map.Add<launchpad::mojom::PageHandlerFactory>(base::BindRepeating(
        [](mojo::PendingReceiver<launchpad::mojom::PageHandlerFactory>) {}));
    EXPECT_TRUE(map.Contains<launchpad::mojom::PageHandlerFactory>());
  }
}

TEST_F(LaunchpadPageHandlerTest, TaskFeedback_SetGetAndDelete) {
  const std::string max_len_id(launchpad::kMaxTaskIdLength, 'x');
  {
    base::test::TestFuture<bool> set_future1;
    remote_->SetTaskFeedback(
        launchpad::TaskFeedback{.task_id = "task_1", .liked = true},
        set_future1.GetCallback());
    EXPECT_TRUE(set_future1.Get());

    base::test::TestFuture<bool> set_future2;
    remote_->SetTaskFeedback(
        launchpad::TaskFeedback{.task_id = max_len_id, .liked = false},
        set_future2.GetCallback());
    EXPECT_TRUE(set_future2.Get());
  }

  {
    base::test::TestFuture<const std::vector<launchpad::TaskFeedback>&>
        get_future;
    remote_->GetTaskFeedbacks(get_future.GetCallback());
    const auto& feedbacks = get_future.Get();
    ASSERT_EQ(2u, feedbacks.size());
    EXPECT_EQ(max_len_id, feedbacks[0].task_id);
    EXPECT_FALSE(feedbacks[0].liked);
    EXPECT_EQ("task_1", feedbacks[1].task_id);
    EXPECT_TRUE(feedbacks[1].liked);
  }

  {
    base::test::TestFuture<bool> delete_future;
    remote_->DeleteTaskFeedback("task_1", delete_future.GetCallback());
    EXPECT_TRUE(delete_future.Get());

    // Deleting an absent task ID is an idempotent no-op returning true.
    base::test::TestFuture<bool> delete_missing_future;
    remote_->DeleteTaskFeedback("nonexistent_task",
                                delete_missing_future.GetCallback());
    EXPECT_TRUE(delete_missing_future.Get());

    base::test::TestFuture<const std::vector<launchpad::TaskFeedback>&>
        get_future;
    remote_->GetTaskFeedbacks(get_future.GetCallback());
    const auto& feedbacks = get_future.Get();
    ASSERT_EQ(1u, feedbacks.size());
    EXPECT_EQ(max_len_id, feedbacks[0].task_id);
    EXPECT_FALSE(feedbacks[0].liked);
  }
}

TEST_F(LaunchpadPageHandlerTest,
       DeleteTaskFeedback_InvalidIdReportsBadMessage) {
  for (const std::string& bad_id : {
           std::string(),
           std::string(launchpad::kMaxTaskIdLength + 1, 'a'),
           std::string("\xff\xfe"),
       }) {
    mojo::Remote<launchpad::mojom::PageHandler> test_remote;
    testing::NiceMock<MockLaunchpadPage> test_page;
    LaunchpadPageHandler test_handler(
        test_remote.BindNewPipeAndPassReceiver(), test_page.BindAndGetRemote(),
        web_contents(), launchpad::TaskSurface::kNtp);
    mojo::test::BadMessageObserver bad_message_observer;
    test_remote->DeleteTaskFeedback(bad_id, base::DoNothing());
    EXPECT_EQ("Invalid task ID.", bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(LaunchpadPageHandlerTest,
       SetTaskFeedback_InvalidIdDisconnectsAndLeavesCacheEmpty) {
  for (const std::string& bad_id : {
           std::string(),
           std::string(launchpad::kMaxTaskIdLength + 1, 'a'),
           std::string("\xff\xfe"),
       }) {
    mojo::Remote<launchpad::mojom::PageHandler> test_remote;
    testing::NiceMock<MockLaunchpadPage> test_page;
    LaunchpadPageHandler test_handler(
        test_remote.BindNewPipeAndPassReceiver(), test_page.BindAndGetRemote(),
        web_contents(), launchpad::TaskSurface::kNtp);
    test_remote->SetTaskFeedback(
        launchpad::TaskFeedback{.task_id = bad_id, .liked = true},
        base::DoNothing());
    test_remote.FlushForTesting();
    EXPECT_FALSE(test_remote.is_connected());

    base::test::TestFuture<const std::vector<launchpad::TaskFeedback>&>
        get_future;
    remote_->GetTaskFeedbacks(get_future.GetCallback());
    EXPECT_TRUE(get_future.Get().empty());
  }
}

TEST_F(LaunchpadPageHandlerTest,
       TaskFeedback_SetDeleteAndRegenerationNotifyMultipleHandlers) {
  mojo::Remote<launchpad::mojom::PageHandler> second_remote;
  testing::NiceMock<MockLaunchpadPage> second_page;
  LaunchpadPageHandler second_handler(
      second_remote.BindNewPipeAndPassReceiver(),
      second_page.BindAndGetRemote(), web_contents(),
      launchpad::TaskSurface::kNtp);

  EXPECT_CALL(mock_page_,
              OnTaskFeedbacksChanged(testing::ElementsAre(testing::AllOf(
                  testing::Field(&launchpad::TaskFeedback::task_id, "task_1"),
                  testing::Field(&launchpad::TaskFeedback::liked, true)))));
  EXPECT_CALL(second_page,
              OnTaskFeedbacksChanged(testing::ElementsAre(testing::AllOf(
                  testing::Field(&launchpad::TaskFeedback::task_id, "task_1"),
                  testing::Field(&launchpad::TaskFeedback::liked, true)))));

  base::test::TestFuture<bool> set_future;
  remote_->SetTaskFeedback(
      launchpad::TaskFeedback{.task_id = "task_1", .liked = true},
      set_future.GetCallback());
  EXPECT_TRUE(set_future.Get());
  mock_page_.Flush();
  second_page.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);
  testing::Mock::VerifyAndClearExpectations(&second_page);

  // Deleting an absent task ID succeeds as a no-op without notifying pages.
  EXPECT_CALL(mock_page_, OnTaskFeedbacksChanged(_)).Times(0);
  EXPECT_CALL(second_page, OnTaskFeedbacksChanged(_)).Times(0);
  base::test::TestFuture<bool> delete_missing_future;
  remote_->DeleteTaskFeedback("missing_task",
                              delete_missing_future.GetCallback());
  EXPECT_TRUE(delete_missing_future.Get());
  mock_page_.Flush();
  second_page.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);
  testing::Mock::VerifyAndClearExpectations(&second_page);

  // Deleting an existing task ID notifies both attached pages.
  EXPECT_CALL(mock_page_, OnTaskFeedbacksChanged(testing::IsEmpty()));
  EXPECT_CALL(second_page, OnTaskFeedbacksChanged(testing::IsEmpty()));
  base::test::TestFuture<bool> delete_future;
  second_remote->DeleteTaskFeedback("task_1", delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Get());
  mock_page_.Flush();
  second_page.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);
  testing::Mock::VerifyAndClearExpectations(&second_page);

  // Successful task generation clears cached feedback and notifies both pages.
  EXPECT_CALL(mock_page_,
              OnTaskFeedbacksChanged(testing::ElementsAre(testing::AllOf(
                  testing::Field(&launchpad::TaskFeedback::task_id, "task_2"),
                  testing::Field(&launchpad::TaskFeedback::liked, false)))));
  EXPECT_CALL(second_page,
              OnTaskFeedbacksChanged(testing::ElementsAre(testing::AllOf(
                  testing::Field(&launchpad::TaskFeedback::task_id, "task_2"),
                  testing::Field(&launchpad::TaskFeedback::liked, false)))));
  base::test::TestFuture<bool> set_future2;
  remote_->SetTaskFeedback(
      launchpad::TaskFeedback{.task_id = "task_2", .liked = false},
      set_future2.GetCallback());
  EXPECT_TRUE(set_future2.Get());
  mock_page_.Flush();
  second_page.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);
  testing::Mock::VerifyAndClearExpectations(&second_page);

  personal_context::proto::AutoTodosResponse response;
  response.add_todos()->set_id("task_3");
  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response)))));
  EXPECT_CALL(mock_page_, OnTaskFeedbacksChanged(testing::IsEmpty()));
  EXPECT_CALL(second_page, OnTaskFeedbacksChanged(testing::IsEmpty()));
  GenerateTasksFuture gen_future;
  remote_->GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(gen_future.Get());
  mock_page_.Flush();
  second_page.Flush();
}

TEST_F(LaunchpadPageHandlerTest,
       TaskFeedback_ServiceShutDownReturnsFalseWithoutNotifying) {
  base::test::TestFuture<bool> initial_set_future;
  remote_->SetTaskFeedback(
      launchpad::TaskFeedback{.task_id = "task_1", .liked = true},
      initial_set_future.GetCallback());
  EXPECT_TRUE(initial_set_future.Get());
  mock_page_.Flush();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  EXPECT_CALL(mock_page_, OnTaskFeedbacksChanged(_)).Times(0);
  service->Shutdown();

  base::test::TestFuture<bool> set_future;
  remote_->SetTaskFeedback(
      launchpad::TaskFeedback{.task_id = "task_2", .liked = false},
      set_future.GetCallback());
  EXPECT_FALSE(set_future.Get());

  base::test::TestFuture<bool> delete_future;
  remote_->DeleteTaskFeedback("task_1", delete_future.GetCallback());
  EXPECT_FALSE(delete_future.Get());

  mock_page_.Flush();

  base::test::TestFuture<const std::vector<launchpad::TaskFeedback>&>
      get_future;
  remote_->GetTaskFeedbacks(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get().empty());
}

TEST_F(LaunchpadPageHandlerTest,
       FiltersTasksByConstructorSurfaceInGetTasksAndOnTasksChanged) {
  personal_context::proto::AutoTodosResponse response;
  response.add_todos()->set_id("unset_task");

  auto* ntp_todo = response.add_todos();
  ntp_todo->set_id("ntp_task");
  ntp_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_NTP);

  auto* context_hub_todo = response.add_todos();
  context_hub_todo->set_id("context_hub_task");
  context_hub_todo->add_target_surfaces(
      personal_context::proto::AutoTodoItem::SURFACE_CONTEXT_HUB);

  auto* unknown_todo = response.add_todos();
  unknown_todo->set_id("unknown_task");
  unknown_todo->add_target_surfaces(
      static_cast<personal_context::proto::AutoTodoItem::Surface>(999));

  testing::NiceMock<MockLaunchpadPage> ntp_page;
  mojo::Remote<launchpad::mojom::PageHandler> ntp_remote;
  auto ntp_handler = std::make_unique<LaunchpadPageHandler>(
      ntp_remote.BindNewPipeAndPassReceiver(), ntp_page.BindAndGetRemote(),
      web_contents(), launchpad::TaskSurface::kNtp);

  testing::NiceMock<MockLaunchpadPage> context_hub_page;
  mojo::Remote<launchpad::mojom::PageHandler> context_hub_remote;
  auto context_hub_handler = std::make_unique<LaunchpadPageHandler>(
      context_hub_remote.BindNewPipeAndPassReceiver(),
      context_hub_page.BindAndGetRemote(), web_contents(),
      launchpad::TaskSurface::kContextHub);

  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response)))));

  EXPECT_CALL(ntp_page,
              OnTasksChanged(testing::ElementsAre(
                  testing::Field(&launchpad::LaunchpadTask::id, "unset_task"),
                  testing::Field(&launchpad::LaunchpadTask::id, "ntp_task"))));
  EXPECT_CALL(
      context_hub_page,
      OnTasksChanged(testing::ElementsAre(
          testing::Field(&launchpad::LaunchpadTask::id, "unset_task"),
          testing::Field(&launchpad::LaunchpadTask::id, "context_hub_task"))));

  GenerateTasksFuture gen_future;
  ntp_remote->GenerateTasks(gen_future.GetCallback());
  EXPECT_TRUE(gen_future.Get());
  ntp_page.Flush();
  context_hub_page.Flush();

  GetTasksFuture ntp_get_future;
  ntp_remote->GetTasks(ntp_get_future.GetCallback());
  EXPECT_THAT(ntp_get_future.Get<0>(),
              testing::ElementsAre(
                  testing::Field(&launchpad::LaunchpadTask::id, "unset_task"),
                  testing::Field(&launchpad::LaunchpadTask::id, "ntp_task")));

  GetTasksFuture context_hub_get_future;
  context_hub_remote->GetTasks(context_hub_get_future.GetCallback());
  EXPECT_THAT(
      context_hub_get_future.Get<0>(),
      testing::ElementsAre(
          testing::Field(&launchpad::LaunchpadTask::id, "unset_task"),
          testing::Field(&launchpad::LaunchpadTask::id, "context_hub_task")));
}

}  // namespace
