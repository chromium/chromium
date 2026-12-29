// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_monitor/raw_input_handler.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "ui/events/types/event_type.h"

namespace remoting {

namespace {

class TestRawInputHandler : public RawInputHandler {
 public:
  TestRawInputHandler(
      scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner,
      std::uint16_t hid_usage)
      : RawInputHandler(std::move(ui_task_runner), hid_usage) {}
  ~TestRawInputHandler() override = default;

  // RawInputHandler implementation.
  void OnInputEvent(const RAWINPUT& event) override {}
};

class ErrorCountingObserver : public RawInputHandler::Observer {
 public:
  ErrorCountingObserver() = default;
  ~ErrorCountingObserver() override = default;

  // RawInputHandler::Observer implementation.
  void OnMouseMove(const webrtc::DesktopVector&, ui::EventType) override {}
  void OnKeyboardInput(std::uint32_t usb_keycode) override {}
  void OnError() override { ++error_count_; }

  int error_count() const { return error_count_; }

 private:
  int error_count_ = 0;
};

// Forwards tasks to another task runner, and can pause a thread that is about
// to post one.
class PausingTaskRunner : public base::SingleThreadTaskRunner {
 public:
  explicit PausingTaskRunner(
      scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : task_runner_(std::move(task_runner)) {}

  // Makes the next post block, before forwarding its task, until `Resume()` is
  // called or a short timeout expires.
  void PauseNextPost() { pause_next_post_ = true; }
  void WaitUntilPaused() { paused_.Wait(); }
  void Resume() { resumed_.Signal(); }

  // base::SingleThreadTaskRunner implementation.
  bool PostDelayedTask(const base::Location& from_here,
                       base::OnceClosure task,
                       base::TimeDelta delay) override {
    if (pause_next_post_.exchange(false)) {
      paused_.Signal();
      resumed_.TimedWait(TestTimeouts::tiny_timeout());
    }
    return task_runner_->PostDelayedTask(from_here, std::move(task), delay);
  }
  bool PostNonNestableDelayedTask(const base::Location& from_here,
                                  base::OnceClosure task,
                                  base::TimeDelta delay) override {
    return task_runner_->PostNonNestableDelayedTask(from_here, std::move(task),
                                                    delay);
  }
  bool RunsTasksInCurrentSequence() const override {
    return task_runner_->RunsTasksInCurrentSequence();
  }

 private:
  ~PausingTaskRunner() override = default;

  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
  std::atomic<bool> pause_next_post_ = false;
  base::WaitableEvent paused_;
  base::WaitableEvent resumed_;
};

// Returns the window registered to receive raw input for `hid_usage` on the
// generic desktop page, or null if there is none.
HWND GetRawInputWindow(std::uint16_t hid_usage) {
  UINT count = 0;
  GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE));
  if (count == 0) {
    return nullptr;
  }
  std::vector<RAWINPUTDEVICE> devices(count);
  if (GetRegisteredRawInputDevices(devices.data(), &count,
                                   sizeof(RAWINPUTDEVICE)) ==
      static_cast<UINT>(-1)) {
    return nullptr;
  }
  for (const RAWINPUTDEVICE& device : devices) {
    if (device.usUsagePage == 1 && device.usUsage == hid_usage) {
      return device.hwndTarget;
    }
  }
  return nullptr;
}

}  // namespace

class RawInputHandlerTest : public testing::Test {
 protected:
  // `RegisterRawInputDevices()` rejects a usage of 0 unless `RIDEV_PAGEONLY` is
  // set, which `RawInputHandler` never does, so registration always fails.
  static constexpr std::uint16_t kInvalidUsage = 0;

  // Can be registered with no gamepad attached. Unlike the mouse and keyboard
  // usages, no other code in this test binary registers it.
  static constexpr std::uint16_t kGamepadUsage = 5;

  // Runs every task that is already queued on the main thread.
  void FlushMainThread() {
    base::RunLoop run_loop;
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
};

// The handlers are process-lifetime singletons in production, so a failure must
// be reported once for each attempt to start listening, not once per process.
TEST_F(RawInputHandlerTest, ReportsEachRegistrationFailureOnce) {
  auto handler = std::make_unique<TestRawInputHandler>(
      task_environment_.GetMainThreadTaskRunner(), kInvalidUsage);

  ErrorCountingObserver first_observer;
  handler->AddObserver(&first_observer);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return first_observer.error_count() > 0; }));
  FlushMainThread();
  EXPECT_EQ(first_observer.error_count(), 1);
  handler->RemoveObserver(&first_observer);

  ErrorCountingObserver second_observer;
  handler->AddObserver(&second_observer);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return second_observer.error_count() > 0; }));
  FlushMainThread();
  EXPECT_EQ(second_observer.error_count(), 1);
  EXPECT_EQ(first_observer.error_count(), 1);
  handler->RemoveObserver(&second_observer);

  // Destroying `handler` posts the destruction of its core to the main thread.
  handler.reset();
  FlushMainThread();
}

// An observer added while a failed one is still registered must also learn that
// input is not being monitored.
TEST_F(RawInputHandlerTest, ReportsFailureToObserverAddedAfterEarlierFailure) {
  auto handler = std::make_unique<TestRawInputHandler>(
      task_environment_.GetMainThreadTaskRunner(), kInvalidUsage);

  ErrorCountingObserver first_observer;
  handler->AddObserver(&first_observer);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return first_observer.error_count() > 0; }));
  FlushMainThread();

  ErrorCountingObserver second_observer;
  handler->AddObserver(&second_observer);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return second_observer.error_count() > 0; }));

  handler->RemoveObserver(&first_observer);
  handler->RemoveObserver(&second_observer);
  handler.reset();
  FlushMainThread();
}

// Adding an observer while already listening must not replace the window that
// receives raw input.
TEST_F(RawInputHandlerTest, KeepsListeningWhenAnotherObserverIsAdded) {
  auto handler = std::make_unique<TestRawInputHandler>(
      task_environment_.GetMainThreadTaskRunner(), kGamepadUsage);

  ErrorCountingObserver first_observer;
  handler->AddObserver(&first_observer);
  FlushMainThread();
  const HWND window = GetRawInputWindow(kGamepadUsage);
  EXPECT_NE(window, nullptr);

  ErrorCountingObserver second_observer;
  handler->AddObserver(&second_observer);
  FlushMainThread();
  EXPECT_EQ(GetRawInputWindow(kGamepadUsage), window);

  handler->RemoveObserver(&first_observer);
  FlushMainThread();
  EXPECT_EQ(GetRawInputWindow(kGamepadUsage), window);

  handler->RemoveObserver(&second_observer);
  FlushMainThread();
  EXPECT_EQ(GetRawInputWindow(kGamepadUsage), nullptr);
  EXPECT_EQ(first_observer.error_count(), 0);
  EXPECT_EQ(second_observer.error_count(), 0);

  handler.reset();
  FlushMainThread();
}

// If one thread removes the last observer while another adds a new one, the
// handler must still be listening afterwards.
TEST_F(RawInputHandlerTest, KeepsListeningWhenAddRacesWithRemove) {
  auto task_runner = base::MakeRefCounted<PausingTaskRunner>(
      task_environment_.GetMainThreadTaskRunner());
  auto handler =
      std::make_unique<TestRawInputHandler>(task_runner, kGamepadUsage);
  base::Thread other_thread("RawInputHandlerTest");
  ASSERT_TRUE(other_thread.Start());

  ErrorCountingObserver first_observer;
  other_thread.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting(
                     [&]() { handler->AddObserver(&first_observer); }));
  other_thread.FlushForTesting();
  FlushMainThread();
  EXPECT_NE(GetRawInputWindow(kGamepadUsage), nullptr);

  // Pause the other thread after it empties the observer list but before it
  // posts the task to stop listening. `AddObserver()` must wait for that post.
  // If it does not, the stop task is posted last and ends listening.
  task_runner->PauseNextPost();
  other_thread.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting(
                     [&]() { handler->RemoveObserver(&first_observer); }));
  task_runner->WaitUntilPaused();
  ErrorCountingObserver second_observer;
  handler->AddObserver(&second_observer);
  task_runner->Resume();
  other_thread.FlushForTesting();
  FlushMainThread();
  EXPECT_NE(GetRawInputWindow(kGamepadUsage), nullptr);

  handler->RemoveObserver(&second_observer);
  handler.reset();
  FlushMainThread();
}

}  // namespace remoting
