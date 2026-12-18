// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "headless/lib/browser/protocol/emulation_handler.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/check_deref.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "components/devtools/protocol_helpers/bounds_validation.h"
#include "ui/display/display.h"
#include "ui/display/display_util.h"
#include "ui/display/headless/headless_screen_manager.h"
#include "ui/display/headless/headless_screen_util.h"
#include "ui/display/mojom/screen_orientation.mojom-shared.h"
#include "ui/display/screen.h"
#include "ui/display/screen_info.h"
#include "ui/display/util/display_util.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"

namespace headless::protocol {

namespace {

const std::vector<display::Display>& GetAllDisplays() {
  // In Chrome, the screen is a collection of displays, whereas in protocol /
  // Web Platform we only have a collection of screens. So the protocol screen
  // is referring to Chrome's display. This is consistent with
  // window.getScreenDetails() API naming conventions.
  display::Screen& screen = CHECK_DEREF(display::Screen::Get());
  return screen.GetAllDisplays();
}

std::optional<display::Display> GetDisplay(int64_t display_id) {
  for (const display::Display& display : GetAllDisplays()) {
    if (display.id() == display_id) {
      return display;
    }
  }

  return std::nullopt;
}

bool IsPrimaryDisplay(int64_t display_id) {
  display::Screen& screen = CHECK_DEREF(display::Screen::Get());
  return screen.GetPrimaryDisplay().id() == display_id;
}

std::string GetProtocolScreenOrientation(
    display::mojom::ScreenOrientation screen_orientation) {
  switch (screen_orientation) {
    case display::mojom::ScreenOrientation::kPortraitPrimary:
      return Emulation::ScreenOrientation::TypeEnum::PortraitPrimary;
    case display::mojom::ScreenOrientation::kPortraitSecondary:
      return Emulation::ScreenOrientation::TypeEnum::PortraitSecondary;
    case display::mojom::ScreenOrientation::kLandscapePrimary:
      return Emulation::ScreenOrientation::TypeEnum::LandscapePrimary;
    case display::mojom::ScreenOrientation::kLandscapeSecondary:
      return Emulation::ScreenOrientation::TypeEnum::LandscapeSecondary;
    case display::mojom::ScreenOrientation::kUndefined:
      NOTREACHED();
  }
}

std::unique_ptr<protocol::Emulation::ScreenOrientation> CreateScreenOrientation(
    const display::ScreenInfo& screen_info) {
  return Emulation::ScreenOrientation::Create()
      .SetType(GetProtocolScreenOrientation(screen_info.orientation_type))
      .SetAngle(screen_info.orientation_angle)
      .Build();
}

std::unique_ptr<protocol::Emulation::ScreenInfo> CreateScreenInfo(
    const display::Display& display) {
  display::ScreenInfo screen_info;
  display::DisplayUtil::DisplayToScreenInfo(&screen_info, display);

  // The display::Display rotation is the physical display rotation, while the
  // display::ScreenInfo orientation is the rotation required by the content to
  // be shown properly on the screen, see DisplayUtil::DisplayToScreenInfo().
#if defined(USE_AURA)
  if (screen_info.orientation_angle == 90) {
    screen_info.orientation_angle = 270;
  } else if (screen_info.orientation_angle == 270) {
    screen_info.orientation_angle = 90;
  }
#endif

  return Emulation::ScreenInfo::Create()
      .SetLeft(screen_info.rect.x())
      .SetTop(screen_info.rect.y())
      .SetWidth(screen_info.rect.width())
      .SetHeight(screen_info.rect.height())
      .SetAvailLeft(screen_info.available_rect.x())
      .SetAvailTop(screen_info.available_rect.y())
      .SetAvailWidth(screen_info.available_rect.width())
      .SetAvailHeight(screen_info.available_rect.height())
      .SetDevicePixelRatio(screen_info.device_scale_factor)
      .SetOrientation(CreateScreenOrientation(screen_info))
      .SetColorDepth(screen_info.depth)
      .SetIsExtended(screen_info.is_extended)
      .SetIsInternal(screen_info.is_internal)
      .SetIsPrimary(screen_info.is_primary)
      .SetLabel(screen_info.label)
      .SetId(base::NumberToString(screen_info.display_id))
      .Build();
}

}  // namespace

EmulationHandler::EmulationHandler() = default;

EmulationHandler::~EmulationHandler() = default;

void EmulationHandler::Wire(UberDispatcher* dispatcher) {
  Emulation::Dispatcher::wire(dispatcher, this);
}

Response EmulationHandler::Disable() {
  return Response::Success();
}

Response EmulationHandler::GetScreenInfos(
    std::unique_ptr<protocol::Array<protocol::Emulation::ScreenInfo>>*
        out_screen_infos) {
  *out_screen_infos =
      std::make_unique<protocol::Array<protocol::Emulation::ScreenInfo>>();

  for (const display::Display& display : GetAllDisplays()) {
    (*out_screen_infos)->push_back(CreateScreenInfo(display));
  }

  return Response::Success();
}

Response EmulationHandler::AddScreen(
    int left,
    int top,
    int width,
    int height,
    std::unique_ptr<protocol::Emulation::WorkAreaInsets> work_area_insets,
    std::optional<double> device_pixel_ratio,
    std::optional<int> rotation,
    std::optional<int> color_depth,
    std::optional<String> label,
    std::optional<bool> is_internal,
    std::unique_ptr<protocol::Emulation::ScreenInfo>* out_screen_info) {
  CHECK(display::Screen::Get()->IsHeadless());

  gfx::Insets insets;
  if (work_area_insets) {
    insets.set_top(work_area_insets->GetTop(0));
    insets.set_left(work_area_insets->GetLeft(0));
    insets.set_bottom(work_area_insets->GetBottom(0));
    insets.set_right(work_area_insets->GetRight(0));
  }

  if (Response response = devtools::protocol_helpers::ValidateScreenGeometry(
          left, top, width, height,
          work_area_insets ? work_area_insets->GetTop() : std::nullopt,
          work_area_insets ? work_area_insets->GetLeft() : std::nullopt,
          work_area_insets ? work_area_insets->GetBottom() : std::nullopt,
          work_area_insets ? work_area_insets->GetRight() : std::nullopt,
          device_pixel_ratio);
      !response.IsSuccess()) {
    return response;
  }

  gfx::Rect bounds(left, top, width, height);

  display::Display display;
  headless::SetDisplayGeometry(display, bounds, insets,
                               device_pixel_ratio.value_or(1.0f));
  if (display.bounds().IsEmpty() || display.work_area().IsEmpty()) {
    return Response::InvalidParams("Screen work area cannot be empty");
  }

  if (rotation) {
    if (!display::Display::IsValidRotation(*rotation)) {
      return Response::InvalidParams("Invalid screen rotation: " +
                                     base::NumberToString(*rotation));
    }
    display.SetRotationAsDegree(*rotation);
  }

  display.set_color_depth(color_depth.value_or(24));
  display.set_label(label.value_or(""));

  int64_t display_id =
      display::HeadlessScreenManager::Get()->AddDisplay(display);

  auto new_display = GetDisplay(display_id);
  if (!new_display) {
    return Response::InvalidParams("Failed to add screen id: " +
                                   base::NumberToString(display_id));
  }

  CHECK_EQ(new_display->id(), display_id);

  if (is_internal.value_or(false)) {
    display::AddInternalDisplayId(display_id);
  }

  *out_screen_info = CreateScreenInfo(*new_display);

  return Response::Success();
}

Response EmulationHandler::UpdateScreen(
    const String& screen_id,
    std::optional<int> left,
    std::optional<int> top,
    std::optional<int> width,
    std::optional<int> height,
    std::unique_ptr<protocol::Emulation::WorkAreaInsets> work_area_insets,
    std::optional<double> device_pixel_ratio,
    std::optional<int> rotation,
    std::optional<int> color_depth,
    std::optional<String> label,
    std::optional<bool> is_internal,
    std::unique_ptr<protocol::Emulation::ScreenInfo>* out_screen_info) {
  CHECK(display::Screen::Get()->IsHeadless());

  int64_t display_id;
  if (!base::StringToInt64(screen_id, &display_id)) {
    return Response::InvalidParams("Invalid screen id: " + screen_id);
  }

  std::optional<display::Display> display = GetDisplay(display_id);
  if (!display) {
    return Response::InvalidParams("Unknown screen id: " + screen_id);
  }

  if (IsPrimaryDisplay(display_id) &&
      (left.value_or(0) != 0 || top.value_or(0) != 0)) {
    return Response::InvalidParams("Primary screen origin must be at 0,0");
  }

  std::optional<int> top_work_area_inset;
  std::optional<int> left_work_area_inset;
  std::optional<int> bottom_work_area_inset;
  std::optional<int> right_work_area_inset;
  if (work_area_insets) {
    top_work_area_inset = work_area_insets->GetTop();
    left_work_area_inset = work_area_insets->GetLeft();
    bottom_work_area_inset = work_area_insets->GetBottom();
    right_work_area_inset = work_area_insets->GetRight();
  }

  if (Response response = devtools::protocol_helpers::ValidateScreenGeometry(
          left, top, width, height, top_work_area_inset, left_work_area_inset,
          bottom_work_area_inset, right_work_area_inset, device_pixel_ratio);
      !response.IsSuccess()) {
    return response;
  }

  if (rotation) {
    if (!display::Display::IsValidRotation(*rotation)) {
      return Response::InvalidParams("Invalid screen rotation: " +
                                     base::NumberToString(*rotation));
    }
  }

  display::Display validated_display = *display;
  headless::UpdateDisplay(validated_display, left, top, width, height,
                          top_work_area_inset, left_work_area_inset,
                          bottom_work_area_inset, right_work_area_inset,
                          device_pixel_ratio, rotation, color_depth, label,
                          /*is_internal=*/std::nullopt);
  if (validated_display.bounds().IsEmpty() ||
      validated_display.work_area().IsEmpty()) {
    return Response::InvalidParams("Screen work area cannot be empty");
  }

  headless::UpdateDisplay(
      *display, left, top, width, height, top_work_area_inset,
      left_work_area_inset, bottom_work_area_inset, right_work_area_inset,
      device_pixel_ratio, rotation, color_depth, label, is_internal);

  display::HeadlessScreenManager::Get()->UpdateDisplay(*display);

  auto updated_display = GetDisplay(display_id);
  if (!updated_display) {
    return Response::InvalidParams("Failed to update screen id: " +
                                   base::NumberToString(display_id));
  }

  CHECK_EQ(updated_display->id(), display_id);

  *out_screen_info = CreateScreenInfo(*updated_display);

  return Response::Success();
}

Response EmulationHandler::RemoveScreen(const String& screen_id) {
  CHECK(display::Screen::Get()->IsHeadless());

  int64_t display_id;
  if (!base::StringToInt64(screen_id, &display_id)) {
    return Response::InvalidParams("Invalid screen id: " + screen_id);
  }

  if (!GetDisplay(display_id)) {
    return Response::InvalidParams("Unknown screen id: " + screen_id);
  }

  if (GetAllDisplays().size() == 1) {
    return Response::InvalidParams(
        "Cannot remove the only screen in the system");
  }

  if (IsPrimaryDisplay(display_id)) {
    return Response::InvalidParams("Cannot remove the primary screen");
  }

  display::HeadlessScreenManager::Get()->RemoveDisplay(display_id);

  return Response::Success();
}

Response EmulationHandler::SetPrimaryScreen(const String& screen_id) {
  CHECK(display::Screen::Get()->IsHeadless());

  int64_t display_id;
  if (!base::StringToInt64(screen_id, &display_id)) {
    return Response::InvalidParams("Invalid screen id: " + screen_id);
  }

  if (!GetDisplay(display_id)) {
    return Response::InvalidParams("Unknown screen id: " + screen_id);
  }

  display::HeadlessScreenManager::Get()->SetPrimaryDisplay(display_id);

  return Response::Success();
}

}  // namespace headless::protocol
