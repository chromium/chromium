// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_WM_CORE_SHADOW_TYPES_H_
#define UI_WM_CORE_SHADOW_TYPES_H_

#include "base/component_export.h"
#include "ui/aura/window.h"
#include "ui/base/class_property.h"

namespace wm {

// Indicates an elevation should be chosen based on the window. This is used
// by wm::DecorationController, but is not a valid elevation to pass to
// wm::Shadow.
constexpr int kShadowElevationDefault = -1;

// Different types of drop shadows that can be drawn under a window by the
// shell. Used as a value for the kShadowElevationKey property.
constexpr int kShadowElevationNone = 0;

// The shadow elevation for popups such as toasts and notifiers.
constexpr int kShadowElevationPopup = 4;

// Standard shadow elevations used by the the aura window manager. The value is
// used to initialize an instance of wm::Shadow and controls the offset and blur
// of the shadow style created by gfx::ShadowValue::MakeMdShadowValues() or
// gfx::ShadowValue::MakeChromeOSSystemUIShadowValues().
constexpr int kShadowElevationMenuOrTooltip = 6;
#if BUILDFLAG(IS_CHROMEOS)
constexpr int kShadowElevationInactiveWindow = 12;
#else
constexpr int kShadowElevationInactiveWindow = 8;
#endif
constexpr int kShadowElevationActiveWindow = 24;

COMPONENT_EXPORT(UI_WM)
void SetShadowElevation(aura::Window* window, int elevation);

// Returns the default shadow elevaltion value for |window|.
COMPONENT_EXPORT(UI_WM)
int GetDefaultShadowElevationForWindow(const aura::Window* window);

// Returns the shadow elevation property value for |window|, converting
// |kShadowElevationDefault| to the appropriate value.
COMPONENT_EXPORT(UI_WM)
int GetShadowElevationConvertDefault(const aura::Window* window);

// A property key describing the drop shadow that should be displayed under the
// window. A null value is interpreted as using the default.
COMPONENT_EXPORT(UI_WM)
extern const aura::WindowProperty<int>* const kShadowElevationKey;

// Describes whether a highlight border is displayed around a window and how it
// is positioned relative to the window bounds. Used as the value for
// `kWindowHighlightBorderKey`.
enum class HighlightBorderType {
  kNone,
  // Both outer and inner rings sit inside the window bounds.
  kInside,
  // Outer ring sits outside and inner ring sits inside the window bounds.
  kCentered,
  // Both outer and inner rings sit outside the window bounds.
  kOutside,
};

// A property key describing whether a highlight border should be displayed
// around the window and how it is positioned relative to the window bounds.
COMPONENT_EXPORT(UI_WM)
extern const aura::WindowProperty<HighlightBorderType>* const
    kWindowHighlightBorderKey;

}  // namespace wm

DECLARE_EXPORTED_UI_CLASS_PROPERTY_TYPE(COMPONENT_EXPORT(UI_WM),
                                        wm::HighlightBorderType)

#endif  // UI_WM_CORE_SHADOW_TYPES_H_
