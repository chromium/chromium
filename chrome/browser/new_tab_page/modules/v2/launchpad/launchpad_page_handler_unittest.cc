// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/v2/launchpad/launchpad_page_handler.h"

#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/launchpad/features.h"
#include "chrome/browser/launchpad/launchpad_service.h"
#include "chrome/browser/launchpad/launchpad_service_factory.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/mojom/launchpad.mojom.h"
#include "chrome/browser/personal_context/personal_context_service_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/personal_context/core/mock_personal_context_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using ::base::test::RunOnceCallback;
using ::testing::_;
using TasksOptional = std::optional<std::vector<launchpad::LaunchpadTask>>;
using GetTasksFuture =
    base::test::TestFuture<const std::vector<launchpad::LaunchpadTask>&,
                           const launchpad::TasksGenerationMetadata&>;

class FakeLaunchpadPage : public launchpad::mojom::Page {
 public:
  FakeLaunchpadPage() = default;
  ~FakeLaunchpadPage() override = default;

  mojo::PendingRemote<launchpad::mojom::Page> BindAndGetRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  void Reset() { receiver_.reset(); }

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
  void SetUp() override {
    feature_list_.InitAndEnableFeature(launchpad::features::kLaunchpad);
    LaunchpadServiceFactory::GetInstance();
    ChromeRenderViewHostTestHarness::SetUp();

    mock_personal_context_service_ =
        static_cast<personal_context::MockPersonalContextService*>(
            PersonalContextServiceFactory::GetForProfile(profile()));
    ASSERT_TRUE(mock_personal_context_service_);

    handler_ = std::make_unique<LaunchpadPageHandler>(
        remote_.BindNewPipeAndPassReceiver(), fake_page_.BindAndGetRemote(),
        web_contents());
  }

  void TearDown() override {
    handler_.reset();
    remote_.reset();
    fake_page_.Reset();
    mock_personal_context_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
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
    return builder.Build();
  }

  base::test::ScopedFeatureList feature_list_;
  raw_ptr<personal_context::MockPersonalContextService>
      mock_personal_context_service_ = nullptr;
  FakeLaunchpadPage fake_page_;
  mojo::Remote<launchpad::mojom::PageHandler> remote_;
  std::unique_ptr<LaunchpadPageHandler> handler_;
};

TEST_F(LaunchpadPageHandlerTest, GetTasks_ReturnsCachedTasksAndMetadata) {
  // Initially cache is empty, not generating, no timestamp, and no error.
  GetTasksFuture initial_get_future;
  remote_->GetTasks(initial_get_future.GetCallback());
  EXPECT_TRUE(initial_get_future.Get<0>().empty());
  const launchpad::TasksGenerationMetadata& initial_metadata =
      initial_get_future.Get<1>();
  EXPECT_FALSE(initial_metadata.is_generating);
  EXPECT_FALSE(initial_metadata.last_generation_time.has_value());
  EXPECT_FALSE(initial_metadata.has_error);

  personal_context::proto::AutoTodosResponse response;
  auto* todo = response.add_todos();
  todo->set_id("task_1");
  todo->set_title("Pay utility bill");
  todo->set_description("Due Friday");
  todo->set_actionable_url("https://example.com/pay");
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

  EXPECT_CALL(
      *mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(SerializeAutoTodosResponse(response)))));

  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  base::test::TestFuture<const TasksOptional&> generate_future;
  service->GenerateTasks(generate_future.GetCallback());
  ASSERT_TRUE(generate_future.Get().has_value());

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  ASSERT_EQ(1u, get_future.Get<0>().size());
  const launchpad::LaunchpadTask& task = get_future.Get<0>()[0];
  EXPECT_EQ("task_1", task.id);
  EXPECT_EQ("Pay utility bill", task.title);
  EXPECT_EQ("Due Friday", task.description);
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kActive, task.status);
  EXPECT_FLOAT_EQ(0.9f, task.importance_score);
  EXPECT_EQ(GURL("https://example.com/pay"), task.actionable_url);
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

  const launchpad::TasksGenerationMetadata& final_metadata =
      get_future.Get<1>();
  EXPECT_FALSE(final_metadata.is_generating);
  EXPECT_TRUE(final_metadata.last_generation_time.has_value());
  EXPECT_FALSE(final_metadata.has_error);
}

TEST_F(LaunchpadPageHandlerTest, GetTasks_NullServiceHandledGracefully) {
  handler_.reset();
  remote_.reset();
  fake_page_.Reset();

  LaunchpadServiceFactory::GetInstance()->SetTestingFactory(
      profile(), BrowserContextKeyedServiceFactory::TestingFactory());
  ASSERT_EQ(nullptr, LaunchpadServiceFactory::GetForProfile(profile()));

  handler_ = std::make_unique<LaunchpadPageHandler>(
      remote_.BindNewPipeAndPassReceiver(), fake_page_.BindAndGetRemote(),
      web_contents());

  GetTasksFuture get_future;
  remote_->GetTasks(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get<0>().empty());
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_FALSE(get_future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(get_future.Get<1>().has_error);
}

}  // namespace
