// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_invoke_task.h"

#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/actor/ui/states/tab_indicator_state.h"
#include "chrome/browser/actor/ui/test_support/mock_actor_ui_tab_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

namespace glic {

namespace {

class MockTask : public GlicInvokeTask {
 public:
  explicit MockTask(base::OnceClosure on_start,
                    bool complete_sync = true,
                    std::optional<GlicTaskType> type = std::nullopt)
      : on_start_(std::move(on_start)),
        complete_sync_(complete_sync),
        type_(type) {}
  ~MockTask() override = default;

  void set_should_run(bool should_run) { should_run_ = should_run; }
  void Complete() { std::move(done_callback_).Run(); }

  // GlicInvokeTask:
  std::optional<GlicTaskType> GetType() const override { return type_; }
  bool ShouldRun() const override { return should_run_; }
  void Start(base::OnceClosure done_callback) override {
    std::move(on_start_).Run();
    if (complete_sync_) {
      std::move(done_callback).Run();
    } else {
      done_callback_ = std::move(done_callback);
    }
  }

 private:
  base::OnceClosure on_start_;
  bool complete_sync_;
  std::optional<GlicTaskType> type_;
  bool should_run_ = true;
  base::OnceClosure done_callback_;
};

}  // namespace

TEST(GlicInvokeTaskTest, EmptySequentialTask) {
  SequentialTaskGroup seq;
  base::MockCallback<base::OnceClosure> done_cb;
  EXPECT_CALL(done_cb, Run()).Times(1);
  seq.Start(done_cb.Get());
}

TEST(GlicInvokeTaskTest, EmptyParallelTask) {
  ParallelTaskGroup par;
  base::MockCallback<base::OnceClosure> done_cb;
  EXPECT_CALL(done_cb, Run()).Times(1);
  par.Start(done_cb.Get());
}

TEST(GlicInvokeTaskTest, SequentialExecution) {
  base::MockCallback<base::OnceClosure> start_cb1;
  base::MockCallback<base::OnceClosure> start_cb2;
  base::MockCallback<base::OnceClosure> done_cb;

  auto task1 = std::make_unique<MockTask>(start_cb1.Get(), false);
  auto task2 = std::make_unique<MockTask>(start_cb2.Get(), true);

  MockTask* task1_ptr = task1.get();

  std::vector<std::unique_ptr<GlicInvokeTask>> tasks;
  tasks.push_back(std::move(task1));
  tasks.push_back(std::move(task2));
  SequentialTaskGroup seq(std::move(tasks));

  EXPECT_CALL(start_cb1, Run()).Times(1);
  EXPECT_CALL(start_cb2, Run()).Times(0);
  EXPECT_CALL(done_cb, Run()).Times(0);

  seq.Start(done_cb.Get());

  // Task 2 should only start after Task 1 completes.
  EXPECT_CALL(start_cb2, Run()).Times(1);
  EXPECT_CALL(done_cb, Run()).Times(1);
  task1_ptr->Complete();
}

TEST(GlicInvokeTaskTest, ParallelExecution) {
  base::MockCallback<base::OnceClosure> start_cb1;
  base::MockCallback<base::OnceClosure> start_cb2;
  base::MockCallback<base::OnceClosure> done_cb;

  auto task1 = std::make_unique<MockTask>(start_cb1.Get(), false);
  auto task2 = std::make_unique<MockTask>(start_cb2.Get(), false);

  MockTask* task1_ptr = task1.get();
  MockTask* task2_ptr = task2.get();

  std::vector<std::unique_ptr<GlicInvokeTask>> tasks;
  tasks.push_back(std::move(task1));
  tasks.push_back(std::move(task2));
  ParallelTaskGroup par(std::move(tasks));

  EXPECT_CALL(start_cb1, Run()).Times(1);
  EXPECT_CALL(start_cb2, Run()).Times(1);
  EXPECT_CALL(done_cb, Run()).Times(0);

  par.Start(done_cb.Get());

  // Done should only be called after BOTH tasks complete.
  task1_ptr->Complete();
  EXPECT_CALL(done_cb, Run()).Times(1);
  task2_ptr->Complete();
}

TEST(GlicInvokeTaskTest, NestedSequentialInParallel) {
  base::MockCallback<base::OnceClosure> start_cb1a;
  base::MockCallback<base::OnceClosure> start_cb1b;
  base::MockCallback<base::OnceClosure> start_cb2a;
  base::MockCallback<base::OnceClosure> done_cb;

  auto task1a = std::make_unique<MockTask>(start_cb1a.Get(), false);
  auto task1b = std::make_unique<MockTask>(start_cb1b.Get(), true);
  auto task2a = std::make_unique<MockTask>(start_cb2a.Get(), true);

  MockTask* task1a_ptr = task1a.get();

  std::vector<std::unique_ptr<GlicInvokeTask>> seq1_tasks;
  seq1_tasks.push_back(std::move(task1a));
  seq1_tasks.push_back(std::move(task1b));
  auto seq1 = std::make_unique<SequentialTaskGroup>(std::move(seq1_tasks));

  std::vector<std::unique_ptr<GlicInvokeTask>> seq2_tasks;
  seq2_tasks.push_back(std::move(task2a));
  auto seq2 = std::make_unique<SequentialTaskGroup>(std::move(seq2_tasks));

  std::vector<std::unique_ptr<GlicInvokeTask>> par_tasks;
  par_tasks.push_back(std::move(seq1));
  par_tasks.push_back(std::move(seq2));
  ParallelTaskGroup par(std::move(par_tasks));

  EXPECT_CALL(start_cb1a, Run()).Times(1);
  EXPECT_CALL(start_cb2a, Run()).Times(1);
  EXPECT_CALL(start_cb1b, Run()).Times(0);
  EXPECT_CALL(done_cb, Run()).Times(0);

  par.Start(done_cb.Get());

  // seq2 completes immediately (task2a is sync).
  // seq1 is waiting for task1a.
  EXPECT_CALL(start_cb1b, Run()).Times(1);
  EXPECT_CALL(done_cb, Run()).Times(1);
  task1a_ptr->Complete();
}

TEST(GlicInvokeTaskTest, NestedParallelInSequential) {
  base::MockCallback<base::OnceClosure> start_cb1a;
  base::MockCallback<base::OnceClosure> start_cb1b;
  base::MockCallback<base::OnceClosure> start_cb2a;
  base::MockCallback<base::OnceClosure> done_cb;

  auto task1a = std::make_unique<MockTask>(start_cb1a.Get(), false);
  auto task1b = std::make_unique<MockTask>(start_cb1b.Get(), true);
  auto task2a = std::make_unique<MockTask>(start_cb2a.Get(), true);

  MockTask* task1a_ptr = task1a.get();

  std::vector<std::unique_ptr<GlicInvokeTask>> par1_tasks;
  par1_tasks.push_back(std::move(task1a));
  par1_tasks.push_back(std::move(task1b));
  auto par1 = std::make_unique<ParallelTaskGroup>(std::move(par1_tasks));

  std::vector<std::unique_ptr<GlicInvokeTask>> par2_tasks;
  par2_tasks.push_back(std::move(task2a));
  auto par2 = std::make_unique<ParallelTaskGroup>(std::move(par2_tasks));

  std::vector<std::unique_ptr<GlicInvokeTask>> seq_tasks;
  seq_tasks.push_back(std::move(par1));
  seq_tasks.push_back(std::move(par2));
  SequentialTaskGroup seq(std::move(seq_tasks));

  // First parallel task starts both.
  EXPECT_CALL(start_cb1a, Run()).Times(1);
  EXPECT_CALL(start_cb1b, Run()).Times(1);
  EXPECT_CALL(start_cb2a, Run()).Times(0);
  EXPECT_CALL(done_cb, Run()).Times(0);

  seq.Start(done_cb.Get());

  // Task 1a completes, finishing par1, which triggers seq to start par2.
  EXPECT_CALL(start_cb2a, Run()).Times(1);
  EXPECT_CALL(done_cb, Run()).Times(1);
  task1a_ptr->Complete();
}

TEST(GlicInvokeTaskTest, PostCallbackTask) {
  base::test::TaskEnvironment task_environment;
  base::RunLoop run_loop;

  base::MockCallback<base::OnceClosure> done_cb;
  base::MockCallback<base::OnceClosure> mock_callback;

  PostCallbackTask task(base::BindOnce(
      [](base::OnceClosure mock_cb, base::OnceClosure quit_cb) {
        std::move(mock_cb).Run();
        std::move(quit_cb).Run();
      },
      mock_callback.Get(), run_loop.QuitClosure()));

  EXPECT_CALL(mock_callback, Run()).Times(0);
  EXPECT_CALL(done_cb, Run()).Times(1);

  task.Start(done_cb.Get());

  // The callback should not have run yet because it was posted.
  testing::Mock::VerifyAndClearExpectations(&mock_callback);

  EXPECT_CALL(mock_callback, Run()).Times(1);
  run_loop.Run();
}

TEST(GlicInvokeTaskTest, PostCallbackTaskConditionFalseSkipsPosting) {
  base::test::TaskEnvironment task_environment;
  base::MockCallback<base::OnceClosure> done_cb;
  base::MockCallback<base::OnceClosure> mock_callback;

  PostCallbackTask task(mock_callback.Get(),
                        base::BindOnce([]() { return false; }));

  EXPECT_CALL(mock_callback, Run()).Times(0);
  EXPECT_CALL(done_cb, Run()).Times(1);

  task.Start(done_cb.Get());
  task_environment.RunUntilIdle();
}

TEST(GlicInvokeTaskTest, PostCallbackTaskConditionTruePosts) {
  base::test::TaskEnvironment task_environment;
  base::MockCallback<base::OnceClosure> done_cb;
  base::MockCallback<base::OnceClosure> mock_callback;

  PostCallbackTask task(mock_callback.Get(),
                        base::BindOnce([]() { return true; }));

  EXPECT_CALL(mock_callback, Run()).Times(0);
  EXPECT_CALL(done_cb, Run()).Times(1);

  task.Start(done_cb.Get());
  testing::Mock::VerifyAndClearExpectations(&mock_callback);

  EXPECT_CALL(mock_callback, Run()).Times(1);
  task_environment.RunUntilIdle();
}

TEST(GlicInvokeTaskTest, SequentialTaskGroupLastActiveTaskType) {
  auto task1 =
      std::make_unique<MockTask>(base::DoNothing(), /*complete_sync=*/false,
                                 GlicTaskType::kWaitForClientConnected);
  auto task2 = std::make_unique<MockTask>(base::DoNothing(),
                                          /*complete_sync=*/false,
                                          GlicTaskType::kWaitForClientReady);
  MockTask* task1_ptr = task1.get();
  MockTask* task2_ptr = task2.get();

  std::vector<std::unique_ptr<GlicInvokeTask>> tasks;
  tasks.push_back(std::move(task1));
  tasks.push_back(std::move(task2));
  SequentialTaskGroup seq(std::move(tasks));

  EXPECT_EQ(seq.GetLastActiveTaskType(), std::nullopt);

  base::MockCallback<base::OnceClosure> done_cb;
  seq.Start(done_cb.Get());

  EXPECT_EQ(seq.GetLastActiveTaskType(), GlicTaskType::kWaitForClientConnected);

  task1_ptr->Complete();
  EXPECT_EQ(seq.GetLastActiveTaskType(), GlicTaskType::kWaitForClientReady);

  EXPECT_CALL(done_cb, Run()).Times(1);
  task2_ptr->Complete();
  EXPECT_EQ(seq.GetLastActiveTaskType(), GlicTaskType::kWaitForClientReady);
}

TEST(GlicInvokeTaskTest,
     SequentialTaskGroupSkipsSuppressedTasksWithoutTelemetry) {
  base::MockCallback<base::OnceClosure> skipped_start_cb;
  EXPECT_CALL(skipped_start_cb, Run()).Times(0);

  auto task1 = std::make_unique<MockTask>(base::DoNothing(),
                                          /*complete_sync=*/false,
                                          GlicTaskType::kWaitForClientReady);
  auto task2 = std::make_unique<MockTask>(skipped_start_cb.Get(),
                                          /*complete_sync=*/true,
                                          GlicTaskType::kSendToClient);
  task2->set_should_run(false);
  MockTask* task1_ptr = task1.get();

  std::vector<std::optional<GlicTaskType>> recorded_types;
  std::vector<std::unique_ptr<GlicInvokeTask>> tasks;
  tasks.push_back(std::move(task1));
  tasks.push_back(std::move(task2));
  SequentialTaskGroup seq(
      std::move(tasks),
      base::BindRepeating([](std::vector<std::optional<GlicTaskType>>* out,
                             std::optional<GlicTaskType> type,
                             base::TimeDelta) { out->push_back(type); },
                          base::Unretained(&recorded_types)));

  base::MockCallback<base::OnceClosure> done_cb;
  seq.Start(done_cb.Get());
  EXPECT_EQ(seq.GetLastActiveTaskType(), GlicTaskType::kWaitForClientReady);

  EXPECT_CALL(done_cb, Run()).Times(1);
  task1_ptr->Complete();
  EXPECT_EQ(seq.GetLastActiveTaskType(), GlicTaskType::kWaitForClientReady);
  EXPECT_THAT(recorded_types,
              testing::ElementsAre(GlicTaskType::kWaitForClientReady));
}

TEST(GlicInvokeTaskTest, SequentialTaskGroupAllTasksSuppressed) {
  base::MockCallback<base::OnceClosure> skipped_start_cb;
  EXPECT_CALL(skipped_start_cb, Run()).Times(0);

  auto task = std::make_unique<MockTask>(skipped_start_cb.Get(),
                                         /*complete_sync=*/true,
                                         GlicTaskType::kSendToClient);
  task->set_should_run(false);

  std::vector<std::optional<GlicTaskType>> recorded_types;
  std::vector<std::unique_ptr<GlicInvokeTask>> tasks;
  tasks.push_back(std::move(task));
  SequentialTaskGroup seq(
      std::move(tasks),
      base::BindRepeating([](std::vector<std::optional<GlicTaskType>>* out,
                             std::optional<GlicTaskType> type,
                             base::TimeDelta) { out->push_back(type); },
                          base::Unretained(&recorded_types)));

  base::MockCallback<base::OnceClosure> done_cb;
  EXPECT_CALL(done_cb, Run()).Times(1);
  seq.Start(done_cb.Get());
  EXPECT_EQ(seq.GetLastActiveTaskType(), std::nullopt);
  EXPECT_TRUE(recorded_types.empty());
}

TEST(
    GlicInvokeTaskTest,
    SetTabPendingActuationTaskClearsOnSequenceCompletedWhenTaskDidNotActOnTab) {
  content::BrowserTaskEnvironment task_environment;
  base::test::ScopedFeatureList scoped_feature_list{features::kGlicActor};
  TestingProfile profile;

  ui::UnownedUserDataHost user_data_host;
  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));
  testing::NiceMock<actor::ui::MockActorUiTabController> mock_tab_controller(
      mock_tab);

  SetTabPendingActuationTask task(&profile, mock_tab.GetHandle());

  EXPECT_CALL(mock_tab_controller,
              OnUiTabStateChange(
                  testing::Field(&actor::ui::UiTabState::tab_indicator,
                                 actor::ui::TabIndicatorStatus::kDynamic),
                  testing::_))
      .Times(1);

  base::MockCallback<base::OnceClosure> done_cb;
  EXPECT_CALL(done_cb, Run()).Times(1);
  task.Start(done_cb.Get());
  testing::Mock::VerifyAndClearExpectations(&mock_tab_controller);

  // Even when the sequence completes with `success = true`, if no ActorTask
  // transitioned the tab out of pending actuation, `OnSequenceCompleted` must
  // clear the pending actuation state so the spinner is not stuck forever.
  EXPECT_CALL(
      mock_tab_controller,
      OnUiTabStateChange(testing::Field(&actor::ui::UiTabState::tab_indicator,
                                        actor::ui::TabIndicatorStatus::kNone),
                         testing::_))
      .Times(1);
  task.OnSequenceCompleted(/*success=*/true);
  testing::Mock::VerifyAndClearExpectations(&mock_tab_controller);
  EXPECT_FALSE(
      actor::ui::ActorUiStateManager::Get(&profile)->ClearTabPendingActuation(
          mock_tab.GetHandle()));
}

TEST(GlicInvokeTaskTest, EveryTaskTypeHasADistinctDiagnosticString) {
  std::set<std::string_view> seen;
  for (int value = 0; value <= static_cast<int>(GlicTaskType::kMaxValue);
       ++value) {
    const auto task_type = static_cast<GlicTaskType>(value);
    const std::string_view identifier =
        GlicTaskTypeToDiagnosticString(task_type);
    EXPECT_FALSE(identifier.empty()) << "No identifier for task type " << value;
    EXPECT_TRUE(seen.insert(identifier).second)
        << "Duplicate identifier \"" << identifier << "\" for task type "
        << value;
  }
}

}  // namespace glic
