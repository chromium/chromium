// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_monitor/raw_input_handler.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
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

}  // namespace remoting
