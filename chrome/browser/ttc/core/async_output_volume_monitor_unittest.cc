// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/async_output_volume_monitor.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/task_environment.h"
#include "base/thread_annotations.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// Thread-safe state shared between the test main thread and the monitor's
// worker sequence. Mutable fields are guarded by `lock`, and `Emit` invokes
// `on_state` after releasing `lock`.
struct FakeBackendState : public base::RefCountedThreadSafe<FakeBackendState> {
  void Emit(std::optional<OutputVolumeState> state) {
    AsyncOutputVolumeMonitor::StateCallback callback;
    {
      base::AutoLock auto_lock(lock);
      callback = on_state;
    }
    ASSERT_TRUE(callback);
    callback.Run(state);
  }

  base::Lock lock;
  AsyncOutputVolumeMonitor::StateCallback on_state GUARDED_BY(lock);
  bool constructed_on_worker GUARDED_BY(lock) = false;
  bool destroyed_on_worker GUARDED_BY(lock) = false;

 private:
  friend class base::RefCountedThreadSafe<FakeBackendState>;
  ~FakeBackendState() = default;
};

class FakeBackend : public AsyncOutputVolumeMonitor::Backend {
 public:
  FakeBackend(scoped_refptr<base::SequencedTaskRunner> main_runner,
              scoped_refptr<FakeBackendState> state,
              AsyncOutputVolumeMonitor::StateCallback on_state)
      : worker_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
        state_(std::move(state)) {
    base::AutoLock lock(state_->lock);
    state_->constructed_on_worker = !main_runner->RunsTasksInCurrentSequence();
    state_->on_state = std::move(on_state);
  }

  ~FakeBackend() override {
    base::AutoLock lock(state_->lock);
    state_->destroyed_on_worker = worker_runner_->RunsTasksInCurrentSequence();
  }

 private:
  const scoped_refptr<base::SequencedTaskRunner> worker_runner_;
  const scoped_refptr<FakeBackendState> state_;
};

class AsyncOutputVolumeMonitorTest : public testing::Test {
 protected:
  std::unique_ptr<AsyncOutputVolumeMonitor> CreateMonitor() {
    auto factory = base::BindOnce(
        [](scoped_refptr<base::SequencedTaskRunner> main_runner,
           scoped_refptr<FakeBackendState> state,
           AsyncOutputVolumeMonitor::StateCallback on_state)
            -> std::unique_ptr<AsyncOutputVolumeMonitor::Backend> {
          return std::make_unique<FakeBackend>(
              std::move(main_runner), std::move(state), std::move(on_state));
        },
        main_runner_, state_);
    return std::make_unique<AsyncOutputVolumeMonitor>(
        base::BindRepeating(&AsyncOutputVolumeMonitorTest::OnStateChanged,
                            base::Unretained(this)),
        std::move(factory));
  }

  void Flush() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void OnStateChanged(const OutputVolumeState& state) {
    EXPECT_TRUE(main_runner_->RunsTasksInCurrentSequence());
    events_.push_back(state);
  }

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<base::SequencedTaskRunner> main_runner_ =
      base::SequencedTaskRunner::GetCurrentDefault();
  scoped_refptr<FakeBackendState> state_ =
      base::MakeRefCounted<FakeBackendState>();
  std::vector<OutputVolumeState> events_;
};

TEST_F(AsyncOutputVolumeMonitorTest, RunsBackendLifecycleOnWorkerSequence) {
  std::unique_ptr<AsyncOutputVolumeMonitor> monitor = CreateMonitor();
  EXPECT_EQ(monitor->GetState(), std::nullopt);
  Flush();
  {
    base::AutoLock lock(state_->lock);
    EXPECT_TRUE(state_->constructed_on_worker);
    EXPECT_FALSE(state_->destroyed_on_worker);
  }

  monitor.reset();
  Flush();
  {
    base::AutoLock lock(state_->lock);
    EXPECT_TRUE(state_->destroyed_on_worker);
  }
}

TEST_F(AsyncOutputVolumeMonitorTest, ForwardsAndDeduplicatesUpdates) {
  std::unique_ptr<AsyncOutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  const OutputVolumeState audible{.muted = false, .level = 0.5f};
  const OutputVolumeState muted{.muted = true, .level = 0.5f};
  state_->Emit(audible);
  state_->Emit(audible);
  state_->Emit(muted);
  Flush();

  EXPECT_EQ(monitor->GetState(), muted);
  EXPECT_THAT(events_, ElementsAre(audible, muted));
}

TEST_F(AsyncOutputVolumeMonitorTest, UnknownStateClearsCacheWithoutNotifying) {
  std::unique_ptr<AsyncOutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  const OutputVolumeState audible{.muted = false, .level = 0.5f};
  state_->Emit(audible);
  Flush();
  EXPECT_EQ(monitor->GetState(), audible);

  state_->Emit(std::nullopt);
  Flush();
  EXPECT_EQ(monitor->GetState(), std::nullopt);
  EXPECT_THAT(events_, ElementsAre(audible));

  // Reporting the prior volume again after an unknown state notifies again.
  state_->Emit(audible);
  Flush();
  EXPECT_EQ(monitor->GetState(), audible);
  EXPECT_THAT(events_, ElementsAre(audible, audible));
}

TEST_F(AsyncOutputVolumeMonitorTest, DropsUpdatesPostedAfterDestruction) {
  std::unique_ptr<AsyncOutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  monitor.reset();
  state_->Emit(OutputVolumeState{.muted = true, .level = 0.2f});
  Flush();
  EXPECT_THAT(events_, IsEmpty());
}

}  // namespace
}  // namespace ttc
