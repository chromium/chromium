// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_COMMON_EXTENSIONS_GLIC_TAB_PICKER_FEATURES_H_
#define CHROME_COMMON_EXTENSIONS_GLIC_TAB_PICKER_FEATURES_H_

#include "base/metrics/field_trial_params.h"

namespace extensions {

enum class GlicTabPickerMode {
  // Native Chrome tab picker modal (`openPinnedTabPicker`).
  kModal,
  // Unbounded component-extension `tab_picker.html` iframe submenu.
  kIframe,
  // Gemini Web native picker delegating candidate retrieval via service worker.
  kWeb,
};

extern const base::FeatureParam<GlicTabPickerMode>
    kGlicTabSharingPickerModeParam;

inline constexpr char kGlicTabPickerModeModal[] = "modal";
inline constexpr char kGlicTabPickerModeIframe[] = "iframe";
inline constexpr char kGlicTabPickerModeWeb[] = "web";

// Returns true when the GPCE `tab_picker.html` iframe tab picker is enabled
// (both `kApiGlicPrivate` and `kApiGlicPrivateTabSharing` are enabled and
// `tab_picker_mode` is `kIframe`).
bool IsGlicTabPickerIframeModeEnabled();

// Returns true when the native Gemini Web tab picker mode (`kWeb`) is enabled
// (both `kApiGlicPrivate` and `kApiGlicPrivateTabSharing` are enabled and
// `tab_picker_mode` is `kWeb`).
bool IsGlicTabPickerWebModeEnabled();

}  // namespace extensions

#endif  // CHROME_COMMON_EXTENSIONS_GLIC_TAB_PICKER_FEATURES_H_
