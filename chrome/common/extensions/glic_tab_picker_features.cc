// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/extensions/glic_tab_picker_features.h"

#include "base/feature_list.h"
#include "extensions/common/extension_features.h"

namespace extensions {

const base::FeatureParam<GlicTabPickerMode>::Option
    kGlicTabSharingPickerModeOptions[] = {
        {GlicTabPickerMode::kModal, kGlicTabPickerModeModal},
        {GlicTabPickerMode::kIframe, kGlicTabPickerModeIframe},
        {GlicTabPickerMode::kWeb, kGlicTabPickerModeWeb}};

const base::FeatureParam<GlicTabPickerMode> kGlicTabSharingPickerModeParam{
    &extensions_features::kApiGlicPrivateTabSharing, "tab_picker_mode",
    GlicTabPickerMode::kModal, &kGlicTabSharingPickerModeOptions};

bool IsGlicTabPickerIframeModeEnabled() {
  if (!base::FeatureList::IsEnabled(extensions_features::kApiGlicPrivate) ||
      !base::FeatureList::IsEnabled(
          extensions_features::kApiGlicPrivateTabSharing)) {
    return false;
  }
  return kGlicTabSharingPickerModeParam.Get() == GlicTabPickerMode::kIframe;
}

bool IsGlicTabPickerWebModeEnabled() {
  if (!base::FeatureList::IsEnabled(extensions_features::kApiGlicPrivate) ||
      !base::FeatureList::IsEnabled(
          extensions_features::kApiGlicPrivateTabSharing)) {
    return false;
  }
  return kGlicTabSharingPickerModeParam.Get() == GlicTabPickerMode::kWeb;
}

}  // namespace extensions
