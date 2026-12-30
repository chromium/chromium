// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_monitor/local_mouse_input_monitor_x11.h"

#include <sys/select.h>
#include <unistd.h>

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/single_thread_task_runner.h"
#include "remoting/host/input_monitor/local_input_monitor_x11_common.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/x/connection.h"
#include "ui/gfx/x/event.h"
#include "ui/gfx/x/future.h"
#include "ui/gfx/x/xinput.h"
#include "ui/gfx/x/xproto.h"

namespace remoting {

namespace {

std::optional<ui::EventType> RawEventOpcodeToUiEventType(
    x11::Input::RawDeviceEvent::Opcode opcode) {
  switch (opcode) {
    case x11::Input::RawDeviceEvent::RawMotion:
      return ui::EventType::kMouseMoved;
    case x11::Input::RawDeviceEvent::RawButtonPress:
      return ui::EventType::kMousePressed;
    case x11::Input::RawDeviceEvent::RawButtonRelease:
      return ui::EventType::kMouseReleased;
    case x11::Input::RawDeviceEvent::RawTouchBegin:
      return ui::EventType::kTouchPressed;
    case x11::Input::RawDeviceEvent::RawTouchUpdate:
      return ui::EventType::kTouchMoved;
    case x11::Input::RawDeviceEvent::RawTouchEnd:
      return ui::EventType::kTouchReleased;
    case x11::Input::RawDeviceEvent::RawKeyPress:
    case x11::Input::RawDeviceEvent::RawKeyRelease:
      return std::nullopt;
  }
  return std::nullopt;
}

}  // namespace

LocalMouseInputMonitorX11::LocalMouseInputMonitorX11(
    scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> input_task_runner,
    LocalInputMonitor::PointerMoveCallback on_mouse_move,
    base::OnceClosure disconnect_callback)
    : core_(new Core(caller_task_runner,
                     input_task_runner,
                     std::move(on_mouse_move),
                     std::move(disconnect_callback))) {
  core_->Start();
}

LocalMouseInputMonitorX11::~LocalMouseInputMonitorX11() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  core_->Stop();
}

LocalMouseInputMonitorX11::Core::Core(
    scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> input_task_runner,
    LocalInputMonitor::PointerMoveCallback on_mouse_move,
    base::OnceClosure disconnect_callback)
    : caller_task_runner_(caller_task_runner),
      input_task_runner_(input_task_runner),
      on_mouse_move_(std::move(on_mouse_move)),
      disconnect_callback_(std::move(disconnect_callback)) {
  DCHECK(caller_task_runner_->BelongsToCurrentThread());
  CHECK(disconnect_callback_);
}

void LocalMouseInputMonitorX11::Core::Start() {
  DCHECK(caller_task_runner_->BelongsToCurrentThread());

  input_task_runner_->PostTask(FROM_HERE,
                               base::BindOnce(&Core::StartOnInputThread, this));
}

void LocalMouseInputMonitorX11::Core::Stop() {
  DCHECK(caller_task_runner_->BelongsToCurrentThread());

  input_task_runner_->PostTask(FROM_HERE,
                               base::BindOnce(&Core::StopOnInputThread, this));
}

LocalMouseInputMonitorX11::Core::~Core() = default;

void LocalMouseInputMonitorX11::Core::StartOnInputThread() {
  DCHECK(input_task_runner_->BelongsToCurrentThread());
  DCHECK(!connection_);

  connection_ = x11::Connection::Get();

  if (!IsXInputAvailable(connection_)) {
    // Local input could not interrupt the remote user, so report the failure
    // instead of continuing unmonitored.
    caller_task_runner_->PostTask(FROM_HERE, std::move(disconnect_callback_));
    return;
  }

  connection_->AddEventObserver(this);
  xtest_device_ids_ = GetXTestDeviceIds(connection_);

  auto mask = CommonXIEventMaskForRootWindow(connection_->xinput_version());
  connection_->xinput().XISelectEvents(
      {connection_->default_root(),
       {{x11::Input::DeviceId::AllMaster, {mask}}}});
  connection_->Flush();
}

void LocalMouseInputMonitorX11::Core::StopOnInputThread() {
  DCHECK(input_task_runner_->BelongsToCurrentThread());
  connection_->RemoveEventObserver(this);
}

bool LocalMouseInputMonitorX11::Core::IsXTestDevice(
    x11::Input::DeviceId device_id) const {
  DCHECK(input_task_runner_->BelongsToCurrentThread());
  return xtest_device_ids_.contains(device_id);
}

void LocalMouseInputMonitorX11::Core::OnEvent(const x11::Event& event) {
  DCHECK(input_task_runner_->BelongsToCurrentThread());

  const auto* raw = event.As<x11::Input::RawDeviceEvent>();
  // The X server may send unsolicited MappingNotify events without having
  // selected them.
  if (!raw) {
    return;
  }
  std::optional<ui::EventType> event_type =
      RawEventOpcodeToUiEventType(raw->opcode);
  if (!event_type.has_value()) {
    return;
  }
  // Ignore events injected via XTEST so remote input is not mistaken for local
  // pointer activity.
  if (IsXTestDevice(raw->sourceid)) {
    return;
  }

  connection_->QueryPointer({connection_->default_root()})
      .OnResponse(base::BindOnce(
          [](scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner,
             LocalInputMonitor::PointerMoveCallback on_mouse_move,
             ui::EventType event_type, x11::QueryPointerResponse response) {
            if (!response) {
              return;
            }
            webrtc::DesktopVector position(response->root_x, response->root_y);
            caller_task_runner->PostTask(
                FROM_HERE,
                base::BindOnce(std::move(on_mouse_move), position, event_type));
          },
          caller_task_runner_, on_mouse_move_, *event_type));
  connection_->Flush();
}

}  // namespace remoting
