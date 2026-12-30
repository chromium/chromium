// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <memory>
#include <tuple>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_simple_task_runner.h"
#include "remoting/host/input_monitor/local_hotkey_input_monitor.h"
#include "remoting/host/input_monitor/local_input_monitor.h"
#include "remoting/host/input_monitor/local_input_monitor_x11_common.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "ui/events/devices/x11/xinput_util.h"
#include "ui/events/event.h"
#include "ui/gfx/x/connection.h"
#include "ui/gfx/x/event.h"
#include "ui/gfx/x/future.h"
#include "ui/gfx/x/xinput.h"
#include "ui/gfx/x/xproto.h"
#include "ui/gfx/x/xtest.h"

namespace remoting {

class LocalMouseInputMonitorX11Test : public testing::Test {
 public:
  LocalMouseInputMonitorX11Test()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::UI) {}

  void SetUp() override {
    connection_ = x11::Connection::Get();
    ASSERT_NE(connection_, nullptr);
    ASSERT_TRUE(connection_->Ready());
    ASSERT_TRUE(connection_->xinput().present());

    auto reply =
        connection_->xinput().XIQueryDevice({x11::Input::DeviceId::All}).Sync();
    ASSERT_TRUE(reply);
    for (const auto& info : reply->infos) {
      if (info.type == x11::Input::DeviceType::MasterPointer) {
        master_pointer_id_ = info.deviceid;
      } else if (info.name.ends_with("XTEST pointer")) {
        xtest_pointer_id_ = info.deviceid;
      }
    }
    ASSERT_NE(master_pointer_id_, x11::Input::DeviceId{});
    ASSERT_NE(xtest_pointer_id_, x11::Input::DeviceId{});
    ASSERT_NE(xtest_pointer_id_, kLocalPointerId);

    auto task_runner = task_environment_.GetMainThreadTaskRunner();
    monitor_ = LocalInputMonitor::Create(task_runner, task_runner);
    monitor_->StartMonitoring(pointer_move_future_.GetRepeatingCallback(),
                              LocalInputMonitor::KeyPressedCallback(),
                              base::DoNothing());
    FlushTaskRunner();
    connection_->Sync();
    connection_->DispatchAll();
  }

  void TearDown() override {
    monitor_.reset();
    FlushTaskRunner();
  }

  void DispatchRawEvent(x11::Input::RawDeviceEvent::Opcode opcode,
                        x11::Input::DeviceId source_id,
                        uint32_t detail = 0) {
    x11::Input::RawDeviceEvent raw_event;
    raw_event.opcode = opcode;
    raw_event.deviceid = master_pointer_id_;
    raw_event.sourceid = source_id;
    raw_event.detail = detail;

    x11::Event event(false, std::move(raw_event));
    connection_->DispatchEvent(event);
    connection_->Sync();
    connection_->DispatchAll();
    FlushTaskRunner();
  }

  void DispatchRawMotionEvent(x11::Input::DeviceId source_id) {
    DispatchRawEvent(x11::Input::RawDeviceEvent::RawMotion, source_id);
  }

  void InjectXTestMotionEvent(int16_t x, int16_t y) {
    ASSERT_TRUE(connection_->xtest().present());
    connection_->xtest().FakeInput({
        .type = x11::MotionNotifyEvent::opcode,
        .detail = false,
        .root = connection_->default_root(),
        .rootX = x,
        .rootY = y,
    });
    connection_->Sync();
    connection_->DispatchAll();
    FlushTaskRunner();
  }

  void InjectXTestButtonEvent(uint8_t button, bool down) {
    ASSERT_TRUE(connection_->xtest().present());
    uint8_t opcode = down ? x11::ButtonEvent::Press : x11::ButtonEvent::Release;
    connection_->xtest().FakeInput({.type = opcode, .detail = button});
    connection_->Sync();
    connection_->DispatchAll();
    FlushTaskRunner();
  }

  void ExpectRootWindowRawEventMaskSelected() {
    auto reply = connection_->xinput()
                     .XIGetSelectedEvents({connection_->default_root()})
                     .Sync();
    ASSERT_TRUE(reply);

    const x11::Input::EventMask* all_master_mask = nullptr;
    for (const auto& entry : reply->masks) {
      if (entry.deviceid == x11::Input::DeviceId::AllMaster) {
        all_master_mask = &entry;
        break;
      }
    }
    ASSERT_NE(all_master_mask, nullptr);

    base::span<const uint8_t> mask_bytes =
        base::as_byte_span(all_master_mask->mask);
    EXPECT_TRUE(ui::IsXinputMaskSet(mask_bytes,
                                    x11::Input::RawDeviceEvent::RawKeyPress));
    EXPECT_TRUE(ui::IsXinputMaskSet(mask_bytes,
                                    x11::Input::RawDeviceEvent::RawKeyRelease));
    EXPECT_TRUE(ui::IsXinputMaskSet(
        mask_bytes, x11::Input::RawDeviceEvent::RawButtonPress));
    EXPECT_TRUE(ui::IsXinputMaskSet(
        mask_bytes, x11::Input::RawDeviceEvent::RawButtonRelease));
    EXPECT_TRUE(
        ui::IsXinputMaskSet(mask_bytes, x11::Input::RawDeviceEvent::RawMotion));

    const bool supports_touch = connection_->xinput_version() >=
                                x11::Connection::ExtensionVersion{2, 2};
    EXPECT_EQ(ui::IsXinputMaskSet(mask_bytes,
                                  x11::Input::RawDeviceEvent::RawTouchBegin),
              supports_touch);
    EXPECT_EQ(ui::IsXinputMaskSet(mask_bytes,
                                  x11::Input::RawDeviceEvent::RawTouchUpdate),
              supports_touch);
    EXPECT_EQ(ui::IsXinputMaskSet(mask_bytes,
                                  x11::Input::RawDeviceEvent::RawTouchEnd),
              supports_touch);
  }

  void FlushTaskRunner() {
    base::RunLoop run_loop;
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

 protected:
  // Headless Xorg (used by testing/xvfb.py on CQ bots) only creates the master
  // devices and the virtual XTEST devices, with no physical pointer attached.
  // Use a distinct synthetic DeviceId to represent a physical pointer when
  // dispatching RawDeviceEvents.
  static constexpr x11::Input::DeviceId kLocalPointerId{100};

  base::test::SingleThreadTaskEnvironment task_environment_;
  raw_ptr<x11::Connection> connection_ = nullptr;
  x11::Input::DeviceId master_pointer_id_{};
  x11::Input::DeviceId xtest_pointer_id_{};
  x11::Input::DeviceId local_pointer_id_{kLocalPointerId};
  base::test::TestFuture<const webrtc::DesktopVector&, ui::EventType>
      pointer_move_future_;
  std::unique_ptr<LocalInputMonitor> monitor_;
};

TEST_F(LocalMouseInputMonitorX11Test, ReportsErrorWhenXInputIsUnavailable) {
  auto xinput_unavailable = ForceXInputUnavailableForTesting();
  auto input_task_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
  base::test::TestFuture<void> error_future;
  std::unique_ptr<LocalInputMonitor> monitor = LocalInputMonitor::Create(
      input_task_runner, task_environment_.GetMainThreadTaskRunner());
  monitor->StartMonitoring(base::DoNothing(),
                           LocalInputMonitor::KeyPressedCallback(),
                           error_future.GetRepeatingCallback());

  // The error must be posted to the caller's task runner, not run on the input
  // task runner.
  input_task_runner->RunPendingTasks();
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_TRUE(error_future.Wait());

  monitor.reset();
  input_task_runner->RunPendingTasks();
}

TEST_F(LocalMouseInputMonitorX11Test, LocalMotionTriggersCallback) {
  DispatchRawMotionEvent(local_pointer_id_);

  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(pointer_move_future_.Get<1>(), ui::EventType::kMouseMoved);
}

TEST_F(LocalMouseInputMonitorX11Test,
       RemoteInjectedXTestMotionDoesNotTriggerCallback) {
  DispatchRawMotionEvent(xtest_pointer_id_);
  InjectXTestMotionEvent(100, 100);
  InjectXTestMotionEvent(101, 100);

  EXPECT_FALSE(pointer_move_future_.IsReady());

  // Subsequent local motion should still be detected.
  DispatchRawMotionEvent(local_pointer_id_);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(pointer_move_future_.Get<1>(), ui::EventType::kMouseMoved);
}

TEST_F(LocalMouseInputMonitorX11Test,
       CommonXIEventMaskGatesTouchEventsOnXInputVersion) {
  auto mask_2_1 = CommonXIEventMaskForRootWindow({2, 1});
  auto bytes_2_1 = base::byte_span_from_ref(mask_2_1);
  EXPECT_TRUE(
      ui::IsXinputMaskSet(bytes_2_1, x11::Input::RawDeviceEvent::RawKeyPress));
  EXPECT_TRUE(ui::IsXinputMaskSet(bytes_2_1,
                                  x11::Input::RawDeviceEvent::RawKeyRelease));
  EXPECT_TRUE(ui::IsXinputMaskSet(bytes_2_1,
                                  x11::Input::RawDeviceEvent::RawButtonPress));
  EXPECT_TRUE(ui::IsXinputMaskSet(
      bytes_2_1, x11::Input::RawDeviceEvent::RawButtonRelease));
  EXPECT_TRUE(
      ui::IsXinputMaskSet(bytes_2_1, x11::Input::RawDeviceEvent::RawMotion));
  EXPECT_FALSE(ui::IsXinputMaskSet(bytes_2_1,
                                   x11::Input::RawDeviceEvent::RawTouchBegin));
  EXPECT_FALSE(ui::IsXinputMaskSet(bytes_2_1,
                                   x11::Input::RawDeviceEvent::RawTouchUpdate));
  EXPECT_FALSE(
      ui::IsXinputMaskSet(bytes_2_1, x11::Input::RawDeviceEvent::RawTouchEnd));

  auto mask_2_2 = CommonXIEventMaskForRootWindow({2, 2});
  auto bytes_2_2 = base::byte_span_from_ref(mask_2_2);
  EXPECT_TRUE(ui::IsXinputMaskSet(bytes_2_2,
                                  x11::Input::RawDeviceEvent::RawTouchBegin));
  EXPECT_TRUE(ui::IsXinputMaskSet(bytes_2_2,
                                  x11::Input::RawDeviceEvent::RawTouchUpdate));
  EXPECT_TRUE(
      ui::IsXinputMaskSet(bytes_2_2, x11::Input::RawDeviceEvent::RawTouchEnd));
}

TEST_F(LocalMouseInputMonitorX11Test,
       RootWindowEventMaskIncludesButtonAndTouchEvents) {
  ExpectRootWindowRawEventMaskSelected();

  // Clear the root-window AllMaster mask and verify that starting
  // LocalHotkeyInputMonitor on the same X11 connection re-applies the full
  // shared pointer, button, and touch mask without clobbering pointer events.
  connection_->xinput().XISelectEvents(
      {connection_->default_root(), {{x11::Input::DeviceId::AllMaster, {}}}});
  connection_->Sync();

  auto task_runner = task_environment_.GetMainThreadTaskRunner();
  std::unique_ptr<LocalHotkeyInputMonitor> hotkey_monitor =
      LocalHotkeyInputMonitor::Create(task_runner, task_runner, task_runner,
                                      base::DoNothing());
  FlushTaskRunner();
  connection_->Sync();
  connection_->DispatchAll();

  ExpectRootWindowRawEventMaskSelected();

  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonPress,
                   local_pointer_id_, /*detail=*/1);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMousePressed);

  hotkey_monitor.reset();
  FlushTaskRunner();
}

TEST_F(LocalMouseInputMonitorX11Test,
       LocalButtonAndScrollEventsTriggerCallback) {
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonPress,
                   local_pointer_id_, /*detail=*/1);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMousePressed);

  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonRelease,
                   local_pointer_id_, /*detail=*/1);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMouseReleased);

  // Legacy X11 scroll wheel events are delivered as button 4/5 press/release.
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonPress,
                   local_pointer_id_, /*detail=*/4);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMousePressed);

  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonRelease,
                   local_pointer_id_, /*detail=*/4);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMouseReleased);

  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonPress,
                   local_pointer_id_, /*detail=*/5);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMousePressed);

  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonRelease,
                   local_pointer_id_, /*detail=*/5);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMouseReleased);
}

TEST_F(LocalMouseInputMonitorX11Test, LocalTouchEventsTriggerCallback) {
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawTouchBegin, local_pointer_id_,
                   /*detail=*/1);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kTouchPressed);

  DispatchRawEvent(x11::Input::RawDeviceEvent::RawTouchUpdate,
                   local_pointer_id_, /*detail=*/1);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kTouchMoved);

  DispatchRawEvent(x11::Input::RawDeviceEvent::RawTouchEnd, local_pointer_id_,
                   /*detail=*/1);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kTouchReleased);
}

TEST_F(LocalMouseInputMonitorX11Test,
       RemoteInjectedXTestButtonEventsDoNotTriggerCallback) {
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonPress,
                   xtest_pointer_id_, /*detail=*/1);
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonRelease,
                   xtest_pointer_id_, /*detail=*/1);
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonPress,
                   xtest_pointer_id_, /*detail=*/4);
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonRelease,
                   xtest_pointer_id_, /*detail=*/4);
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawTouchBegin, xtest_pointer_id_,
                   /*detail=*/1);
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawTouchEnd, xtest_pointer_id_,
                   /*detail=*/1);

  InjectXTestButtonEvent(/*button=*/1, /*down=*/true);
  InjectXTestButtonEvent(/*button=*/1, /*down=*/false);
  InjectXTestButtonEvent(/*button=*/4, /*down=*/true);
  InjectXTestButtonEvent(/*button=*/4, /*down=*/false);

  EXPECT_FALSE(pointer_move_future_.IsReady());

  // Subsequent stationary local button input should still be detected.
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonPress,
                   local_pointer_id_, /*detail=*/1);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMousePressed);
}

TEST_F(LocalMouseInputMonitorX11Test, RawKeyEventsDoNotTriggerPointerCallback) {
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawKeyPress, local_pointer_id_,
                   /*detail=*/38);
  DispatchRawEvent(x11::Input::RawDeviceEvent::RawKeyRelease, local_pointer_id_,
                   /*detail=*/38);

  EXPECT_FALSE(pointer_move_future_.IsReady());

  DispatchRawEvent(x11::Input::RawDeviceEvent::RawButtonPress,
                   local_pointer_id_, /*detail=*/1);
  ASSERT_TRUE(pointer_move_future_.Wait());
  EXPECT_EQ(std::get<1>(pointer_move_future_.Take()),
            ui::EventType::kMousePressed);
}

}  // namespace remoting
