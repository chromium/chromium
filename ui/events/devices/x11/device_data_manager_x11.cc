// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/events/devices/x11/device_data_manager_x11.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <string>
#include <utility>

#include "base/at_exit.h"
#include "base/command_line.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/singleton.h"
#include "base/strings/string_util.h"
#include "base/system/sys_info.h"
#include "base/version.h"
#include "build/build_config.h"
#include "ui/display/display.h"
#include "ui/events/devices/keyboard_device.h"
#include "ui/events/devices/x11/device_list_cache_x11.h"
#include "ui/events/devices/x11/touch_factory_x11.h"
#include "ui/events/devices/x11/xinput_util.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_switches.h"
#include "ui/events/keycodes/keyboard_code_conversion_x.h"
#include "ui/gfx/geometry/point3_f.h"
#include "ui/gfx/x/connection.h"
#include "ui/gfx/x/future.h"

// Constants for checking if a data type lies in the range of CMT/Touch data
// types.
const int kCMTDataTypeStart = ui::DeviceDataManagerX11::DT_CMT_SCROLL_X;
const int kCMTDataTypeEnd = ui::DeviceDataManagerX11::DT_CMT_FINGER_COUNT;
const int kTouchDataTypeStart = ui::DeviceDataManagerX11::DT_TOUCH_MAJOR;
const int kTouchDataTypeEnd = ui::DeviceDataManagerX11::DT_TOUCH_RAW_TIMESTAMP;
const int kStylusDataTypeStart = ui::DeviceDataManagerX11::DT_STYLUS_POSITION_X;
const int kStylusDataTypeEnd = ui::DeviceDataManagerX11::DT_STYLUS_TILT_Y;

namespace ui {

namespace {

const struct {
  const char* name;
  DeviceDataManagerX11::DataType type;
} static constexpr kAtomNameToDataType[] = {
    {"Rel Horiz Wheel", DeviceDataManagerX11::DT_CMT_SCROLL_X},
    {"Rel Vert Wheel", DeviceDataManagerX11::DT_CMT_SCROLL_Y},
    {"Abs Dbl Ordinal X", DeviceDataManagerX11::DT_CMT_ORDINAL_X},
    {"Abs Dbl Ordinal Y", DeviceDataManagerX11::DT_CMT_ORDINAL_Y},
    {"Abs Dbl Start Timestamp", DeviceDataManagerX11::DT_CMT_START_TIME},
    {"Abs Dbl End Timestamp", DeviceDataManagerX11::DT_CMT_END_TIME},
    {"Abs Dbl Fling X Velocity", DeviceDataManagerX11::DT_CMT_FLING_X},
    {"Abs Dbl Fling Y Velocity", DeviceDataManagerX11::DT_CMT_FLING_Y},
    {"Abs Fling State", DeviceDataManagerX11::DT_CMT_FLING_STATE},
    {"Abs Metrics Type", DeviceDataManagerX11::DT_CMT_METRICS_TYPE},
    {"Abs Dbl Metrics Data 1", DeviceDataManagerX11::DT_CMT_METRICS_DATA1},
    {"Abs Dbl Metrics Data 2", DeviceDataManagerX11::DT_CMT_METRICS_DATA2},
    {"Abs Finger Count", DeviceDataManagerX11::DT_CMT_FINGER_COUNT},
    {"Abs MT Touch Major", DeviceDataManagerX11::DT_TOUCH_MAJOR},
    {"Abs MT Touch Minor", DeviceDataManagerX11::DT_TOUCH_MINOR},
    {"Abs MT Orientation", DeviceDataManagerX11::DT_TOUCH_ORIENTATION},
    {"Abs MT Pressure", DeviceDataManagerX11::DT_TOUCH_PRESSURE},
    {"Abs MT Position X", DeviceDataManagerX11::DT_TOUCH_POSITION_X},
    {"Abs MT Position Y", DeviceDataManagerX11::DT_TOUCH_POSITION_Y},
    {"Abs MT Tracking ID", DeviceDataManagerX11::DT_TOUCH_TRACKING_ID},
    {"Touch Timestamp", DeviceDataManagerX11::DT_TOUCH_RAW_TIMESTAMP},
    {"Abs X", DeviceDataManagerX11::DT_STYLUS_POSITION_X},
    {"Abs Y", DeviceDataManagerX11::DT_STYLUS_POSITION_Y},
    {"Abs Pressure", DeviceDataManagerX11::DT_STYLUS_PRESSURE},
    {"Abs Tilt X", DeviceDataManagerX11::DT_STYLUS_TILT_X},
    {"Abs Tilt Y", DeviceDataManagerX11::DT_STYLUS_TILT_Y},
};

template <typename Iterator>
Iterator FindDeviceWithId(Iterator begin,
                          Iterator end,
                          x11::Input::DeviceId id) {
  for (auto it = begin; it != end; ++it) {
    if (static_cast<x11::Input::DeviceId>(it->id) == id)
      return it;
  }
  return end;
}

// Disables high precision scrolling in X11
const char kDisableHighPrecisionScrolling[] =
    "disable-high-precision-scrolling";

bool IsHighPrecisionScrollingDisabled() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      kDisableHighPrecisionScrolling);
}

// Identical to double_to_fp3232 from xserver's inpututils.c
x11::Input::Fp3232 DoubleToFp3232(double in) {
  x11::Input::Fp3232 ret;

  double tmp = floor(in);
  int32_t integral = tmp;

  tmp = (in - integral) * (1ULL << 32);
  uint32_t frac_d = tmp;

  ret.integral = integral;
  ret.frac = frac_d;
  return ret;
}

// Identical to FP3232_TO_DOUBLE from libxi's XExtInt.c
double Fp3232ToDouble(const x11::Input::Fp3232& x) {
  return static_cast<double>(x.integral) +
         static_cast<double>(x.frac) / (1ULL << 32);
}

bool GetSourceId(const x11::Event& x11_event, uint16_t* sourceid) {
  x11::Input::DeviceId source{};
  if (auto* dev = x11_event.As<x11::Input::DeviceEvent>())
    source = dev->sourceid;
  else if (auto* dev_change = x11_event.As<x11::Input::DeviceChangedEvent>())
    source = dev_change->sourceid;
  else if (auto* crossing = x11_event.As<x11::Input::CrossingEvent>())
    source = crossing->sourceid;
  else
    return false;
  *sourceid = static_cast<uint16_t>(source);
  return true;
}

}  // namespace

bool DeviceDataManagerX11::IsCMTDataType(const int type) {
  return (type >= kCMTDataTypeStart) && (type <= kCMTDataTypeEnd);
}

bool DeviceDataManagerX11::IsTouchDataType(const int type) {
  return (type >= kTouchDataTypeStart) && (type <= kTouchDataTypeEnd);
}

bool DeviceDataManagerX11::IsStylusDataType(const int type) {
  return (type >= kStylusDataTypeStart) && (type <= kStylusDataTypeEnd);
}

// static
void DeviceDataManagerX11::CreateInstance() {
  if (HasInstance())
    return;

  new DeviceDataManagerX11();

  // TODO(bruthig): Replace the DeleteInstance callbacks with explicit calls.
  base::AtExitManager::RegisterTask(
      base::BindOnce(DeviceDataManager::DeleteInstance));
}

// static
DeviceDataManagerX11* DeviceDataManagerX11::GetInstance() {
  return static_cast<DeviceDataManagerX11*>(DeviceDataManager::GetInstance());
}

DeviceDataManagerX11::DeviceDataManagerX11()
    : high_precision_scrolling_disabled_(IsHighPrecisionScrollingDisabled()) {
  CHECK(x11::Connection::Get());

  SelectDeviceEvents(x11::Input::XIEventMask::Hierarchy |
                     x11::Input::XIEventMask::DeviceChanged);

  UpdateDeviceList(x11::Connection::Get());
  UpdateButtonMap();
}

DeviceDataManagerX11::~DeviceDataManagerX11() {
  SelectDeviceEvents({});
}

bool DeviceDataManagerX11::IsXInput2Available() const {
  return x11::Connection::Get()->xinput_version() >=
         std::pair<uint32_t, uint32_t>{2, 2};
}

void DeviceDataManagerX11::UpdateDeviceList(x11::Connection* connection) {
  const XDeviceList& dev_list =
      ui::DeviceListCacheX11::GetInstance()->GetXDeviceList(connection);
  if (!IsXInput2Available()) {
    UpdateDeviceListFromLists(connection, dev_list, {});
    return;
  }
  UpdateDeviceListFromLists(
      connection, dev_list,
      ui::DeviceListCacheX11::GetInstance()->GetXI2DeviceList(connection));
}

void DeviceDataManagerX11::UpdateDeviceListFromLists(
    x11::Connection* connection,
    const XDeviceList& dev_list,
    const XIDeviceList& info_list) {
  cmt_devices_.clear();
  touchpads_.clear();
  stylus_.clear();
  erasers_.clear();
  master_pointers_.clear();
  valuator_count_.clear();
  valuator_lookup_.clear();
  data_type_lookup_.clear();
  scroll_data_.clear();
  last_seen_valuator_.clear();

  // Classify devices from XInput 1 device type atoms. Touchpads (on evdev),
  // touchscreens, and tablet pucks/pads (on libinput/wacom) may expose an
  // "Abs Pressure" valuator without being pens, while styluses without pressure
  // or tilt axes only expose "Abs X" and "Abs Y" valuators alongside a
  // stylus/eraser/tablet device type.
  x11::Atom xi_touchpad = connection->GetAtom("TOUCHPAD");
  x11::Atom xi_touchscreen = connection->GetAtom("TOUCHSCREEN");
  x11::Atom xi_stylus = connection->GetAtom("STYLUS");
  x11::Atom xi_eraser = connection->GetAtom("ERASER");
  x11::Atom xi_tablet = connection->GetAtom("TABLET");
  x11::Atom xi_cursor = connection->GetAtom("CURSOR");
  x11::Atom xi_pad = connection->GetAtom("PAD");
  base::flat_set<x11::Input::DeviceId> xi_stylus_devices;
  base::flat_set<x11::Input::DeviceId> xi_eraser_devices;
  base::flat_set<x11::Input::DeviceId> non_stylus_devices;
  for (const auto& device : dev_list) {
    const auto device_id = static_cast<x11::Input::DeviceId>(device.device_id);
    if (device.device_type == xi_touchpad) {
      touchpads_.insert(device_id);
      non_stylus_devices.insert(device_id);
    } else if (device.device_type == xi_touchscreen ||
               device.device_type == xi_cursor ||
               device.device_type == xi_pad) {
      non_stylus_devices.insert(device_id);
    } else if (device.device_type == xi_stylus ||
               device.device_type == xi_eraser ||
               device.device_type == xi_tablet) {
      xi_stylus_devices.insert(device_id);
      if (device.device_type == xi_eraser) {
        xi_eraser_devices.insert(device_id);
      }
    }
  }

  if (info_list.empty()) {
    return;
  }

  // Update the structs with new valuator information
  base::flat_map<x11::Atom, DataType> atom_to_data_type;
  for (const auto& map_entry : kAtomNameToDataType) {
    atom_to_data_type[connection->GetAtom(map_entry.name)] = map_entry.type;
  }

  for (const auto& info : info_list) {
    if (info.type == x11::Input::DeviceType::MasterPointer)
      master_pointers_.push_back(info.deviceid);

    // We currently handle only slave, non-keyboard devices
    if (info.type != x11::Input::DeviceType::SlavePointer &&
        info.type != x11::Input::DeviceType::FloatingSlave) {
      continue;
    }

    const auto deviceid = info.deviceid;
    bool possible_stylus = xi_stylus_devices.contains(deviceid);
    bool not_stylus = non_stylus_devices.contains(deviceid);
    bool possible_cmt = false;
    bool not_cmt = false;

    for (const auto& device_class : info.classes) {
      if (device_class.valuator.has_value()) {
        ++valuator_count_[deviceid];
      } else if (device_class.scroll.has_value()) {
        not_cmt = true;
      } else if (device_class.touch.has_value()) {
        not_stylus = true;
      }
    }

    // Skip devices that don't use any valuator
    const int* count = base::FindOrNull(valuator_count_, deviceid);
    if (!count) {
      continue;
    }

    valuator_lookup_[deviceid].resize(DT_LAST_ENTRY);
    data_type_lookup_[deviceid].resize(*count, DT_LAST_ENTRY);
    for (const auto& device_class : info.classes) {
      if (device_class.valuator.has_value()) {
        auto dt = UpdateValuatorClassDevice(*device_class.valuator,
                                            atom_to_data_type, deviceid);
        // Do not treat "Abs X" / "Abs Y" alone as stylus indicators, since
        // absolute mice (remote desktop, VMs, XWayland pointers) expose them.
        if (IsStylusDataType(dt) && dt != DT_STYLUS_POSITION_X &&
            dt != DT_STYLUS_POSITION_Y) {
          possible_stylus = true;
        }
        if (IsCMTDataType(dt))
          possible_cmt = true;
      } else if (device_class.scroll.has_value()) {
        UpdateScrollClassDevice(*device_class.scroll, deviceid);
      }
    }
    UpdateScrollClassValuators(deviceid, info.classes);

    if (possible_stylus && !not_stylus) {
      stylus_.insert(deviceid);
      // XWayland ("xwayland-tablet eraser") does not set the ERASER type atom,
      // so also match the device name, as GTK does.
      if (xi_eraser_devices.contains(deviceid) ||
          base::ToLowerASCII(info.name).find("eraser") != std::string::npos) {
        erasers_.insert(deviceid);
      }
    }

    if (possible_cmt && !not_cmt)
      cmt_devices_.insert(deviceid);
  }
}

bool DeviceDataManagerX11::GetSlotNumber(const x11::Input::DeviceEvent& xiev,
                                         int* slot) {
  ui::TouchFactory* factory = ui::TouchFactory::GetInstance();
  if (!factory->IsMultiTouchDevice(xiev.sourceid)) {
    *slot = 0;
    return true;
  }
  return factory->QuerySlotForTrackingID(xiev.detail, slot);
}

void DeviceDataManagerX11::GetEventRawData(const x11::Event& x11_event,
                                           EventData* data) {
  auto* xiev = x11_event.As<x11::Input::DeviceEvent>();
  if (!xiev)
    return;

  auto sourceid = xiev->sourceid;
  const int* count = base::FindOrNull(valuator_count_, sourceid);
  if (!count) {
    return;
  }
  const std::vector<int>* data_types =
      base::FindOrNull(data_type_lookup_, sourceid);
  if (!data_types) {
    return;
  }
  data->clear();
  auto valuators_iter = xiev->axisvalues.begin();
  for (int i = 0; i <= *count; ++i) {
    if (IsXinputMaskSet(base::as_byte_span(xiev->valuator_mask), i)) {
      int type = (*data_types)[i];
      if (type != DT_LAST_ENTRY) {
        double valuator = Fp3232ToDouble(*valuators_iter);
        (*data)[type] = valuator;
        if (IsTouchDataType(type)) {
          int slot = -1;
          if (GetSlotNumber(*xiev, &slot) && slot >= 0) {
            auto& slot_valuators = last_seen_valuator_[sourceid][slot];
            if (slot_valuators.empty()) {
              slot_valuators.resize(DT_LAST_ENTRY, 0);
            }
            slot_valuators[type] = valuator;
          }
        }
      }
      ++valuators_iter;
    }
  }
}

bool DeviceDataManagerX11::GetEventData(const x11::Event& x11_event,
                                        const DataType type,
                                        double* value) {
  auto* xiev = x11_event.As<x11::Input::DeviceEvent>();
  if (!xiev)
    return false;

  auto sourceid = xiev->sourceid;
  const auto* valuator_info = base::FindOrNull(valuator_lookup_, sourceid);
  if (!valuator_info || type >= valuator_info->size()) {
    return false;
  }

  if (type == DT_TOUCH_TRACKING_ID) {
    // With XInput2 MT, Tracking ID is provided in the detail field for touch
    // events.
    if (xiev->opcode == x11::Input::DeviceEvent::TouchBegin ||
        xiev->opcode == x11::Input::DeviceEvent::TouchEnd ||
        xiev->opcode == x11::Input::DeviceEvent::TouchUpdate) {
      *value = xiev->detail;
    } else {
      *value = 0;
    }
    return true;
  }

  int val_index = (*valuator_info)[type].number;
  int slot = 0;
  if (val_index >= 0) {
    if (IsXinputMaskSet(base::as_byte_span(xiev->valuator_mask), val_index)) {
      auto valuators_iter = xiev->axisvalues.begin();
      while (val_index--) {
        if (IsXinputMaskSet(base::as_byte_span(xiev->valuator_mask),
                            val_index)) {
          ++valuators_iter;
        }
      }
      *value = Fp3232ToDouble(*valuators_iter);
      if (IsTouchDataType(type)) {
        if (GetSlotNumber(*xiev, &slot) && slot >= 0) {
          auto& slot_valuators = last_seen_valuator_[sourceid][slot];
          if (slot_valuators.empty()) {
            slot_valuators.resize(DT_LAST_ENTRY, 0);
          }
          slot_valuators[type] = *value;
        }
      }
      return true;
    } else if (IsTouchDataType(type)) {
      if (GetSlotNumber(*xiev, &slot) && slot >= 0) {
        if (const auto* slot_map =
                base::FindOrNull(last_seen_valuator_, sourceid)) {
          if (const auto* slot_valuators = base::FindOrNull(*slot_map, slot)) {
            *value = (*slot_valuators)[type];
          }
        }
      }
    }
  }

  return false;
}

bool DeviceDataManagerX11::IsXIDeviceEvent(const x11::Event& x11_event) const {
  return x11_event.As<x11::Input::DeviceEvent>();
}

bool DeviceDataManagerX11::IsStylusXInputEvent(
    const x11::Event& x11_event) const {
  uint16_t source_id;
  if (!GetSourceId(x11_event, &source_id)) {
    return false;
  }
  return stylus_.contains(static_cast<x11::Input::DeviceId>(source_id));
}

bool DeviceDataManagerX11::IsEraserXInputEvent(
    const x11::Event& x11_event) const {
  uint16_t source_id;
  if (!GetSourceId(x11_event, &source_id)) {
    return false;
  }
  return erasers_.contains(static_cast<x11::Input::DeviceId>(source_id));
}

bool DeviceDataManagerX11::IsTouchpadXInputEvent(
    const x11::Event& x11_event) const {
  uint16_t source_id;
  if (!GetSourceId(x11_event, &source_id)) {
    return false;
  }
  return touchpads_.contains(static_cast<x11::Input::DeviceId>(source_id));
}

bool DeviceDataManagerX11::IsCMTDeviceEvent(const x11::Event& x11_event) const {
  uint16_t source_id;
  if (!GetSourceId(x11_event, &source_id)) {
    return false;
  }
  return cmt_devices_.contains(static_cast<x11::Input::DeviceId>(source_id));
}

int DeviceDataManagerX11::GetScrollClassEventDetail(
    const x11::Event& x11_event) const {
  auto* xievent = x11_event.As<x11::Input::DeviceEvent>();
  if (!xievent)
    return SCROLL_TYPE_NO_SCROLL;
  auto sourceid = xievent->sourceid;
  const ScrollInfo* scroll_info = base::FindOrNull(scroll_data_, sourceid);
  if (!scroll_info) {
    return SCROLL_TYPE_NO_SCROLL;
  }
  int horizontal_id = scroll_info->horizontal.number;
  int vertical_id = scroll_info->vertical.number;
  return (horizontal_id != -1 &&
                  IsXinputMaskSet(base::as_byte_span(xievent->valuator_mask),
                                  horizontal_id)
              ? SCROLL_TYPE_HORIZONTAL
              : 0) |
         (vertical_id != -1 &&
                  IsXinputMaskSet(base::as_byte_span(xievent->valuator_mask),
                                  vertical_id)
              ? SCROLL_TYPE_VERTICAL
              : 0);
}

int DeviceDataManagerX11::GetScrollClassDeviceDetail(
    const x11::Event& x11_event) const {
  auto* xiev = x11_event.As<x11::Input::DeviceEvent>();
  if (!xiev)
    return SCROLL_TYPE_NO_SCROLL;

  auto sourceid = xiev->sourceid;
  const ScrollInfo* device_data = base::FindOrNull(scroll_data_, sourceid);
  if (!device_data) {
    return SCROLL_TYPE_NO_SCROLL;
  }
  return (device_data->vertical.number >= 0 ? SCROLL_TYPE_VERTICAL : 0) |
         (device_data->horizontal.number >= 0 ? SCROLL_TYPE_HORIZONTAL : 0);
}

bool DeviceDataManagerX11::IsCMTGestureEvent(const x11::Event& xev) const {
  return (IsScrollEvent(xev) || IsFlingEvent(xev) || IsCMTMetricsEvent(xev));
}

bool DeviceDataManagerX11::HasEventData(const x11::Event& xev,
                                        const DataType type) const {
  auto* xiev = xev.As<x11::Input::DeviceEvent>();
  if (!xiev)
    return false;
  auto sourceid = xiev->sourceid;
  const auto* valuators = base::FindOrNull(valuator_lookup_, sourceid);
  if (!valuators || type >= valuators->size()) {
    return false;
  }
  const int idx = (*valuators)[type].number;
  return (idx >= 0) &&
         IsXinputMaskSet(base::as_byte_span(xiev->valuator_mask), idx);
}

bool DeviceDataManagerX11::IsScrollEvent(const x11::Event& x11_event) const {
  if (!IsCMTDeviceEvent(x11_event))
    return false;

  return (HasEventData(x11_event, DT_CMT_SCROLL_X) ||
          HasEventData(x11_event, DT_CMT_SCROLL_Y));
}

bool DeviceDataManagerX11::IsFlingEvent(const x11::Event& x11_event) const {
  if (!IsCMTDeviceEvent(x11_event))
    return false;

  return (HasEventData(x11_event, DT_CMT_FLING_X) &&
          HasEventData(x11_event, DT_CMT_FLING_Y) &&
          HasEventData(x11_event, DT_CMT_FLING_STATE));
}

bool DeviceDataManagerX11::IsCMTMetricsEvent(
    const x11::Event& x11_event) const {
  if (!IsCMTDeviceEvent(x11_event))
    return false;

  return (HasEventData(x11_event, DT_CMT_METRICS_TYPE) &&
          HasEventData(x11_event, DT_CMT_METRICS_DATA1) &&
          HasEventData(x11_event, DT_CMT_METRICS_DATA2));
}

bool DeviceDataManagerX11::HasGestureTimes(const x11::Event& x11_event) const {
  if (!IsCMTDeviceEvent(x11_event))
    return false;

  return (HasEventData(x11_event, DT_CMT_START_TIME) &&
          HasEventData(x11_event, DT_CMT_END_TIME));
}

void DeviceDataManagerX11::GetScrollOffsets(const x11::Event& xev,
                                            float* x_offset,
                                            float* y_offset,
                                            float* x_offset_ordinal,
                                            float* y_offset_ordinal,
                                            int* finger_count) {
  *x_offset = 0;
  *y_offset = 0;
  *x_offset_ordinal = 0;
  *y_offset_ordinal = 0;
  *finger_count = 2;

  EventData data;
  GetEventRawData(xev, &data);

  if (const double* val = base::FindOrNull(data, DT_CMT_SCROLL_X)) {
    *x_offset = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_SCROLL_Y)) {
    *y_offset = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_ORDINAL_X)) {
    *x_offset_ordinal = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_ORDINAL_Y)) {
    *y_offset_ordinal = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_FINGER_COUNT)) {
    *finger_count = static_cast<int>(*val);
  }
}

void DeviceDataManagerX11::GetScrollClassOffsets(const x11::Event& x11_event,
                                                 double* x_offset,
                                                 double* y_offset) {
  CHECK_NE(SCROLL_TYPE_NO_SCROLL, GetScrollClassDeviceDetail(x11_event),
           base::NotFatalUntil::M163);

  *x_offset = 0;
  *y_offset = 0;

  auto* xiev = x11_event.As<x11::Input::DeviceEvent>();
  if (!xiev)
    return;

  auto sourceid = xiev->sourceid;
  ScrollInfo* info = base::FindOrNull(scroll_data_, sourceid);
  if (!info) {
    return;
  }
  const int* count = base::FindOrNull(valuator_count_, sourceid);
  if (!count) {
    return;
  }
  auto valuators_iter = xiev->axisvalues.begin();

  const int horizontal_number = info->horizontal.number;
  const int vertical_number = info->vertical.number;

  for (int i = 0; i <= *count; ++i) {
    if (!IsXinputMaskSet(base::as_byte_span(xiev->valuator_mask), i)) {
      continue;
    }
    auto valuator = Fp3232ToDouble(*valuators_iter);
    if (i == horizontal_number)
      *x_offset = ExtractAndUpdateScrollOffset(&info->horizontal, valuator);
    else if (i == vertical_number)
      *y_offset = ExtractAndUpdateScrollOffset(&info->vertical, valuator);
    ++valuators_iter;
  }

  // The X server applies the core pointer button mapping to the emulated wheel
  // buttons (4-7) but not to scroll valuators. Honor a swapped mapping (e.g.
  // "xmodmap -e 'pointer = 1 2 3 5 4'") by inverting the scroll axis.
  if (GetMappedButton(4) == 5 && GetMappedButton(5) == 4) {
    *y_offset = -*y_offset;
  }
  if (GetMappedButton(6) == 7 && GetMappedButton(7) == 6) {
    *x_offset = -*x_offset;
  }
}

void DeviceDataManagerX11::InvalidateScrollClasses(
    x11::Input::DeviceId device_id) {
  if (device_id == kAllDevices) {
    if (scroll_data_.empty()) {
      return;
    }
    for (auto& i : scroll_data_) {
      i.second.horizontal.seen = false;
      i.second.vertical.seen = false;
    }
  } else {
    ScrollInfo* info = base::FindOrNull(scroll_data_, device_id);
    if (!info) {
      return;
    }
    info->horizontal.seen = false;
    info->vertical.seen = false;
  }

  if (!IsXInput2Available()) {
    return;
  }

  const auto query_id =
      device_id == kAllDevices ? x11::Input::DeviceId::All : device_id;
  if (auto reply =
          x11::Connection::Get()->xinput().XIQueryDevice(query_id).Sync()) {
    for (const auto& info : reply->infos) {
      UpdateScrollClassValuators(info.deviceid, info.classes);
    }
  }
}

void DeviceDataManagerX11::UpdateScrollClassValuators(
    x11::Input::DeviceId device_id,
    const std::vector<x11::Input::DeviceClass>& classes) {
  ScrollInfo* info = base::FindOrNull(scroll_data_, device_id);
  if (!info) {
    return;
  }
  info->horizontal.seen = false;
  info->vertical.seen = false;
  for (const auto& device_class : classes) {
    if (!device_class.valuator.has_value()) {
      continue;
    }
    const auto& valuator = *device_class.valuator;
    if (valuator.number == info->vertical.number) {
      info->vertical.position = Fp3232ToDouble(valuator.value);
      info->vertical.seen = true;
    } else if (valuator.number == info->horizontal.number) {
      info->horizontal.position = Fp3232ToDouble(valuator.value);
      info->horizontal.seen = true;
    }
  }
}

void DeviceDataManagerX11::GetFlingData(const x11::Event& xev,
                                        float* vx,
                                        float* vy,
                                        float* vx_ordinal,
                                        float* vy_ordinal,
                                        bool* is_cancel) {
  *vx = 0;
  *vy = 0;
  *vx_ordinal = 0;
  *vy_ordinal = 0;
  *is_cancel = false;

  EventData data;
  GetEventRawData(xev, &data);

  if (const double* val = base::FindOrNull(data, DT_CMT_FLING_X)) {
    *vx = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_FLING_Y)) {
    *vy = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_FLING_STATE)) {
    *is_cancel = !!static_cast<unsigned int>(*val);
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_ORDINAL_X)) {
    *vx_ordinal = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_ORDINAL_Y)) {
    *vy_ordinal = *val;
  }
}

void DeviceDataManagerX11::GetMetricsData(const x11::Event& xev,
                                          GestureMetricsType* type,
                                          float* data1,
                                          float* data2) {
  *type = kGestureMetricsTypeUnknown;
  *data1 = 0;
  *data2 = 0;

  EventData data;
  GetEventRawData(xev, &data);

  if (const double* val = base::FindOrNull(data, DT_CMT_METRICS_TYPE)) {
    *type = static_cast<int>(*val) == 0 ? kGestureMetricsTypeNoisyGround
                                        : kGestureMetricsTypeUnknown;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_METRICS_DATA1)) {
    *data1 = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_METRICS_DATA2)) {
    *data2 = *val;
  }
}

int DeviceDataManagerX11::GetMappedButton(int button) {
  return button > 0 && static_cast<unsigned int>(button) <= button_map_.size()
             ? button_map_[button - 1]
             : button;
}

void DeviceDataManagerX11::UpdateButtonMap() {
  if (auto reply = x11::Connection::Get()->GetPointerMapping().Sync())
    button_map_ = std::move(reply->map);
}

void DeviceDataManagerX11::GetGestureTimes(const x11::Event& xev,
                                           double* start_time,
                                           double* end_time) {
  *start_time = 0;
  *end_time = 0;

  EventData data;
  GetEventRawData(xev, &data);

  if (const double* val = base::FindOrNull(data, DT_CMT_START_TIME)) {
    *start_time = *val;
  }
  if (const double* val = base::FindOrNull(data, DT_CMT_END_TIME)) {
    *end_time = *val;
  }
}

bool DeviceDataManagerX11::NormalizeData(x11::Input::DeviceId deviceid,
                                         const DataType type,
                                         double* value) {
  double max_value;
  double min_value;
  if (GetDataRange(deviceid, type, &min_value, &max_value)) {
    *value = (*value - min_value) / (max_value - min_value);
    CHECK(*value >= 0.0 && *value <= 1.0, base::NotFatalUntil::M163);
    return true;
  }
  return false;
}

bool DeviceDataManagerX11::GetDataRange(x11::Input::DeviceId deviceid,
                                        const DataType type,
                                        double* min,
                                        double* max) {
  const auto* valuator_info = base::FindOrNull(valuator_lookup_, deviceid);
  if (!valuator_info || type >= valuator_info->size()) {
    return false;
  }
  const auto& info = (*valuator_info)[type];
  if (info.number >= 0) {
    *min = info.min;
    *max = info.max;
    return true;
  }
  return false;
}

void DeviceDataManagerX11::SetDeviceListForTest(
    const std::vector<int>& touchscreen,
    const std::vector<int>& cmt_devices,
    const std::vector<int>& other_devices) {
  valuator_count_.clear();
  valuator_lookup_.clear();
  data_type_lookup_.clear();
  scroll_data_.clear();
  last_seen_valuator_.clear();
  stylus_.clear();
  touchpads_.clear();

  for (auto deviceid : touchscreen) {
    InitializeValuatorsForTest(static_cast<x11::Input::DeviceId>(deviceid),
                               kTouchDataTypeStart, kTouchDataTypeEnd, 0, 1000);
  }

  cmt_devices_.clear();
  for (auto deviceid : cmt_devices) {
    cmt_devices_.insert(static_cast<x11::Input::DeviceId>(deviceid));
    touchpads_.insert(static_cast<x11::Input::DeviceId>(deviceid));
    InitializeValuatorsForTest(static_cast<x11::Input::DeviceId>(deviceid),
                               kCMTDataTypeStart, kCMTDataTypeEnd, -1000, 1000);
  }

  for (auto deviceid : other_devices) {
    InitializeValuatorsForTest(static_cast<x11::Input::DeviceId>(deviceid),
                               kCMTDataTypeStart, kCMTDataTypeEnd, -1000, 1000);
  }
}

void DeviceDataManagerX11::SetValuatorDataForTest(
    x11::Input::DeviceEvent* devev,
    DataType type,
    double value) {
  auto device = devev->deviceid;
  int index = valuator_lookup_[device][type].number;
  CHECK(!IsXinputMaskSet(base::as_byte_span(devev->valuator_mask), index));
  CHECK(index >= 0 && index < valuator_count_[device]);
  SetXinputMask(base::as_writable_byte_span(devev->valuator_mask), index);

  int valuator_index = 0;
  for (int i = 0; i < index; ++i) {
    if (IsXinputMaskSet(base::as_byte_span(devev->valuator_mask), i)) {
      valuator_index++;
    }
  }
  for (int i = DT_LAST_ENTRY - 1; i > valuator_index; --i) {
    devev->axisvalues[i] = devev->axisvalues[i - 1];
  }

  devev->axisvalues[valuator_index] = DoubleToFp3232(value);
}

void DeviceDataManagerX11::InitializeValuatorsForTest(
    x11::Input::DeviceId deviceid,
    int start_valuator,
    int end_valuator,
    double min_value,
    double max_value) {
  valuator_lookup_[deviceid].resize(DT_LAST_ENTRY);
  data_type_lookup_[deviceid].resize(DT_LAST_ENTRY, DT_LAST_ENTRY);
  last_seen_valuator_[deviceid].clear();
  for (int j = start_valuator; j <= end_valuator; ++j) {
    auto& valuator_info = valuator_lookup_[deviceid][j];
    valuator_info.number = valuator_count_[deviceid];
    valuator_info.min = min_value;
    valuator_info.max = max_value;
    data_type_lookup_[deviceid][valuator_count_[deviceid]] = j;
    valuator_count_[deviceid]++;
  }
}

DeviceDataManagerX11::DataType DeviceDataManagerX11::UpdateValuatorClassDevice(
    const x11::Input::DeviceClass::Valuator& valuator_class_info,
    const base::flat_map<x11::Atom, DataType>& atom_to_data_type,
    x11::Input::DeviceId deviceid) {
  auto it = atom_to_data_type.find(valuator_class_info.label);
  if (it == atom_to_data_type.end()) {
    return DT_LAST_ENTRY;
  }
  int data_type = it->second;

  auto& valuator_info = valuator_lookup_[deviceid][data_type];
  valuator_info.number = valuator_class_info.number;
  valuator_info.min = Fp3232ToDouble(valuator_class_info.min);
  valuator_info.max = Fp3232ToDouble(valuator_class_info.max);
  data_type_lookup_[deviceid][valuator_class_info.number] = data_type;
  return static_cast<DataType>(data_type);
}

void DeviceDataManagerX11::UpdateScrollClassDevice(
    const x11::Input::DeviceClass::Scroll& scroll_class_info,
    x11::Input::DeviceId deviceid) {
  if (high_precision_scrolling_disabled_)
    return;

  ScrollInfo& info = scroll_data_[deviceid];
  switch (scroll_class_info.scroll_type) {
    case x11::Input::ScrollType::Vertical:
      info.vertical.number = scroll_class_info.number;
      info.vertical.increment = Fp3232ToDouble(scroll_class_info.increment);
      info.vertical.position = 0;
      info.vertical.seen = false;
      break;
    case x11::Input::ScrollType::Horizontal:
      info.horizontal.number = scroll_class_info.number;
      info.horizontal.increment = Fp3232ToDouble(scroll_class_info.increment);
      info.horizontal.position = 0;
      info.horizontal.seen = false;
      break;
  }
}

double DeviceDataManagerX11::ExtractAndUpdateScrollOffset(
    ScrollInfo::AxisInfo* axis,
    double valuator) const {
  double offset = 0;
  if (axis->seen)
    offset = axis->position - valuator;
  axis->seen = true;
  axis->position = valuator;
  return offset / axis->increment;
}

void DeviceDataManagerX11::SetDisabledKeyboardAllowedKeys(
    std::unique_ptr<std::set<KeyboardCode>> excepted_keys) {
  CHECK(!excepted_keys.get() || !blocked_keyboard_allowed_keys_.get(),
        base::NotFatalUntil::M163);
  blocked_keyboard_allowed_keys_ = std::move(excepted_keys);
}

void DeviceDataManagerX11::DisableDevice(x11::Input::DeviceId deviceid) {
  blocked_devices_.insert(deviceid);
  // TODO(rsadam@): Support blocking touchscreen devices.
  std::vector<KeyboardDevice> keyboards = GetKeyboardDevices();
  auto it = FindDeviceWithId(keyboards.begin(), keyboards.end(), deviceid);
  if (it != std::end(keyboards)) {
    blocked_keyboard_devices_.emplace(deviceid, *it);
    keyboards.erase(it);
    DeviceDataManager::OnKeyboardDevicesUpdated(keyboards);
  }
}

void DeviceDataManagerX11::EnableDevice(x11::Input::DeviceId deviceid) {
  blocked_devices_.erase(deviceid);
  auto it = blocked_keyboard_devices_.find(deviceid);
  if (it != blocked_keyboard_devices_.end()) {
    std::vector<KeyboardDevice> devices = GetKeyboardDevices();
    // Add device to current list of active devices.
    devices.push_back((*it).second);
    blocked_keyboard_devices_.erase(it);
    DeviceDataManager::OnKeyboardDevicesUpdated(devices);
  }
}

bool DeviceDataManagerX11::IsEventBlocked(const x11::Event& x11_event) {
  auto* xievent = x11_event.As<x11::Input::DeviceEvent>();
  if (!xievent)
    return false;
  // Allow any key events from blocked_keyboard_allowed_keys_.
  if (blocked_keyboard_allowed_keys_ &&
      (xievent->opcode == x11::Input::DeviceEvent::KeyPress ||
       xievent->opcode == x11::Input::DeviceEvent::KeyRelease) &&
      blocked_keyboard_allowed_keys_->find(KeyboardCodeFromXKeyEvent(
          x11_event)) != blocked_keyboard_allowed_keys_->end()) {
    return false;
  }

  return blocked_devices_.contains(xievent->sourceid);
}

void DeviceDataManagerX11::OnKeyboardDevicesUpdated(
    const std::vector<KeyboardDevice>& devices) {
  std::vector<KeyboardDevice> keyboards(devices);
  for (auto blocked_iter = blocked_keyboard_devices_.begin();
       blocked_iter != blocked_keyboard_devices_.end();) {
    // Check if the blocked device still exists in list of devices.
    x11::Input::DeviceId device_id = blocked_iter->first;
    auto it = FindDeviceWithId(keyboards.begin(), keyboards.end(), device_id);
    // If the device no longer exists, unblock it, else filter it out from our
    // active list.
    if (it == keyboards.end()) {
      blocked_devices_.erase((*blocked_iter).first);
      blocked_keyboard_devices_.erase(blocked_iter++);
    } else {
      keyboards.erase(it);
      ++blocked_iter;
    }
  }
  // Notify base class of updated list.
  DeviceDataManager::OnKeyboardDevicesUpdated(keyboards);
}

void DeviceDataManagerX11::SelectDeviceEvents(
    x11::Input::XIEventMask event_mask) {
  auto* connection = x11::Connection::Get();
  x11::Input::EventMask mask{x11::Input::DeviceId::All, {event_mask}};
  connection->xinput().XISelectEvents({connection->default_root(), {mask}});
}

}  // namespace ui
