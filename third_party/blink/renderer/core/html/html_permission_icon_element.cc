// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_permission_icon_element.h"

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/task/single_thread_task_runner.h"
#include "third_party/blink/public/resources/grit/blink_resources.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/html/html_permission_element_utils.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/data_resource_helper.h"

namespace blink {

namespace {
constexpr float kMaxIconSizeToFontSizeRatio = 1.5;
constexpr float kMaxMarginInlineEndToFontSizeRatio = 3.0;

// Helpers to get svg icon.
const String& LocationPreciseIconSVG() {
  static const base::NoDestructor<String> svg{UncompressResourceAsASCIIString(
      IDR_PERMISSION_ICON_LOCATION_PRECISE_SVG)};
  return *svg;
}

const String& LocationIconSVG() {
  static const base::NoDestructor<String> kLocationIconSVG{
      UncompressResourceAsASCIIString(IDR_PERMISSION_ICON_LOCATION_SVG)};
  return *kLocationIconSVG;
}

const String& CameraIconSVG() {
  static const base::NoDestructor<String> kCameraIconSVG{
      UncompressResourceAsASCIIString(IDR_PERMISSION_ICON_CAMERA_SVG)};
  return *kCameraIconSVG;
}

const String& MicrophoneIconSVG() {
  static const base::NoDestructor<String> kMicrophoneIconSVG{
      UncompressResourceAsASCIIString(IDR_PERMISSION_ICON_MICROPHONE_SVG)};
  return *kMicrophoneIconSVG;
}

const String& InstallIconSVG() {
  static const base::NoDestructor<String> kInstallIconSVG{
      UncompressResourceAsASCIIString(IDR_PERMISSION_ICON_INSTALL_SVG)};
  return *kInstallIconSVG;
}

const String& LaunchIconSVG() {
  static const base::NoDestructor<String> kLaunchIconSVG{
      UncompressResourceAsASCIIString(IDR_PERMISSION_ICON_INSTALL_LAUNCH_SVG)};
  return *kLaunchIconSVG;
}

}  // namespace

HTMLPermissionIconElement::HTMLPermissionIconElement(Document& document)
    : HTMLSpanElement(document) {
  SetIdAttribute(shadow_element_names::kIdPermissionIcon);
  SetShadowPseudoId(shadow_element_names::kIdPermissionIcon);
  SetHasCustomStyleCallbacks();
}

void HTMLPermissionIconElement::SetIcon(PermissionIconType icon_type) {
  pending_icon_type_ = icon_type;
  // We need `PostTask` here because creating a new element (the svg instead of
  // setInnerHtml) starts dispatching events and it hits a DCHECK.
  GetDocument()
      .GetTaskRunner(TaskType::kInternalDefault)
      ->PostTask(FROM_HERE, BindOnce(&HTMLPermissionIconElement::SetPendingIcon,
                                     WrapWeakPersistent(this)));
}

void HTMLPermissionIconElement::SetIconImmediately(
    PermissionIconType icon_type) {
  pending_icon_type_ = icon_type;
  SetIconImpl(icon_type);
}

void HTMLPermissionIconElement::SetPendingIcon() {
  SetIconImpl(pending_icon_type_);
}

void HTMLPermissionIconElement::SetIconImpl(PermissionIconType icon_type) {
  if (current_icon_type_ == icon_type) {
    return;
  }

  switch (icon_type) {
    case PermissionIconType::kLocation: {
      SetInnerHTMLWithoutTrustedTypes(LocationIconSVG());
      break;
    }
    case PermissionIconType::kLocationPrecise: {
      SetInnerHTMLWithoutTrustedTypes(LocationPreciseIconSVG());
      break;
    }
    case PermissionIconType::kCamera: {
      SetInnerHTMLWithoutTrustedTypes(CameraIconSVG());
      break;
    }
    case PermissionIconType::kMicrophone: {
      SetInnerHTMLWithoutTrustedTypes(MicrophoneIconSVG());
      break;
    }
    case PermissionIconType::kInstall: {
      SetInnerHTMLWithoutTrustedTypes(InstallIconSVG());
      break;
    }
    case PermissionIconType::kLaunch: {
      SetInnerHTMLWithoutTrustedTypes(LaunchIconSVG());
      break;
    }

    default:
      return;
  }
  current_icon_type_ = icon_type;
}

void HTMLPermissionIconElement::AdjustStyle(ComputedStyleBuilder& builder) {
  HTMLSpanElement::AdjustStyle(builder);
  if (!builder.Width().IsAuto() && !width_console_error_sent_) {
    width_console_error_sent_ = true;
    const String warning =
        "Setting the width has no effect on the icon size. Please use the "
        "height property to control the icon size.";
    AddConsoleMessage(mojom::blink::ConsoleMessageSource::kRendering,
                      mojom::blink::ConsoleMessageLevel::kWarning, warning);
  }

  float max_height = builder.FontSize() * kMaxIconSizeToFontSizeRatio;

  builder.SetHeight(
      AdjustedBoundedLengthWrapper(builder.Height(),
                                   /*lower_bound=*/0,
                                   /*upper_bound=*/max_height,
                                   /*should_multiply_by_content_size=*/false));
  // Width is set to be same as height, as the icon is always a square.
  builder.SetWidth(builder.Height());

  builder.SetMinHeight(
      AdjustedBoundedLengthWrapper(builder.MinHeight(),
                                   /*lower_bound=*/0,
                                   /*upper_bound=*/max_height,
                                   /*should_multiply_by_content_size=*/false));
  // Min-width is set to be same as min-height, as the icon is always a square.
  builder.SetMinWidth(builder.MinHeight());

  float max_margin = builder.FontSize() * kMaxMarginInlineEndToFontSizeRatio;
  if (builder.Direction() == TextDirection::kLtr) {
    builder.SetMarginLeft(Length(0, Length::Type::kFixed));
    builder.SetMarginRight(AdjustedBoundedLengthWrapper(
        builder.MarginRight(),
        /*lower_bound=*/0,
        /*upper_bound=*/max_margin,
        /*should_multiply_by_content_size=*/false));
  } else {
    builder.SetMarginRight(Length(0, Length::Type::kFixed));
    builder.SetMarginLeft(AdjustedBoundedLengthWrapper(
        builder.MarginLeft(),
        /*lower_bound=*/0,
        /*upper_bound=*/max_margin,
        /*should_multiply_by_content_size=*/false));
  }
}

Length HTMLPermissionIconElement::AdjustedBoundedLengthWrapper(
    const Length& length,
    std::optional<float> lower_bound,
    std::optional<float> upper_bound,
    bool should_multiply_by_content_size) {
  CHECK(lower_bound.has_value() || upper_bound.has_value());
  bool is_content_or_stretch =
      length.HasContentOrIntrinsic() || length.HasStretch();
  if (is_content_or_stretch && !length_console_error_sent_) {
    length_console_error_sent_ = true;
    const String warning =
        "content, intrinsic, or stretch sizes are not supported as values for "
        "the height or min height of the permission element's icon";
    AddConsoleMessage(mojom::blink::ConsoleMessageSource::kRendering,
                      mojom::blink::ConsoleMessageLevel::kWarning, warning);
  }
  return HTMLPermissionElementUtils::AdjustedBoundedLength(
      length, lower_bound, upper_bound, should_multiply_by_content_size);
}

}  // namespace blink
