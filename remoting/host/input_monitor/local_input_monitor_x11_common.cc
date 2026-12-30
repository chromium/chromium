// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_monitor/local_input_monitor_x11_common.h"

#include "base/auto_reset.h"
#include "base/check_is_test.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "ui/gfx/x/future.h"

namespace remoting {

namespace {

bool g_force_xinput_unavailable_for_testing = false;

}  // namespace

x11::Input::XIEventMask CommonXIEventMaskForRootWindow(
    x11::Connection::ExtensionVersion xinput_version) {
  x11::Input::XIEventMask mask{};
  auto mask_bytes = base::byte_span_from_ref(mask);
  ui::SetXinputMask(mask_bytes, x11::Input::RawDeviceEvent::RawKeyPress);
  ui::SetXinputMask(mask_bytes, x11::Input::RawDeviceEvent::RawKeyRelease);
  ui::SetXinputMask(mask_bytes, x11::Input::RawDeviceEvent::RawButtonPress);
  ui::SetXinputMask(mask_bytes, x11::Input::RawDeviceEvent::RawButtonRelease);
  ui::SetXinputMask(mask_bytes, x11::Input::RawDeviceEvent::RawMotion);
  if (xinput_version >= x11::Connection::ExtensionVersion{2, 2}) {
    ui::SetXinputMask(mask_bytes, x11::Input::RawDeviceEvent::RawTouchBegin);
    ui::SetXinputMask(mask_bytes, x11::Input::RawDeviceEvent::RawTouchUpdate);
    ui::SetXinputMask(mask_bytes, x11::Input::RawDeviceEvent::RawTouchEnd);
  }
  return mask;
}

base::flat_set<x11::Input::DeviceId> GetXTestDeviceIds(
    x11::Connection* connection) {
  base::flat_set<x11::Input::DeviceId> xtest_device_ids;
  auto reply =
      connection->xinput().XIQueryDevice({x11::Input::DeviceId::All}).Sync();
  if (!reply) {
    LOG(ERROR) << "XIQueryDevice failed.";
    return xtest_device_ids;
  }
  for (const auto& info : reply->infos) {
    if (info.name.ends_with("XTEST keyboard") ||
        info.name.ends_with("XTEST pointer")) {
      xtest_device_ids.insert(info.deviceid);
    }
  }
  return xtest_device_ids;
}

bool IsXInputAvailable(x11::Connection* connection) {
  bool available = connection->xinput().present();
  if (g_force_xinput_unavailable_for_testing) {
    CHECK_IS_TEST();
    available = false;
  }
  LOG_IF(ERROR, !available) << "X Input extension not available.";
  return available;
}

base::AutoReset<bool> ForceXInputUnavailableForTesting() {
  return base::AutoReset<bool>(&g_force_xinput_unavailable_for_testing, true);
}

}  // namespace remoting
