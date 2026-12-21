// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_OPTIMIZATION_GUIDE_MODEL_EXECUTION_ON_DEVICE_MODEL_UI_METADATA_H_
#define CHROME_BROWSER_OPTIMIZATION_GUIDE_MODEL_EXECUTION_ON_DEVICE_MODEL_UI_METADATA_H_

#include <string>
#include <vector>

#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"

namespace optimization_guide {

// Localized UI metadata for an on-device base model shown on user-facing
// surfaces such as chrome://settings/ai/ondeviceai and download notifications.
struct OnDeviceModelUiMetadata {
  OnDeviceModelUiMetadata();
  OnDeviceModelUiMetadata(OnDeviceModelCategory category,
                          std::u16string category_title,
                          std::u16string category_description,
                          std::u16string model_display_name,
                          std::vector<std::u16string> details);
  OnDeviceModelUiMetadata(const OnDeviceModelUiMetadata&);
  OnDeviceModelUiMetadata& operator=(const OnDeviceModelUiMetadata&);
  OnDeviceModelUiMetadata(OnDeviceModelUiMetadata&&);
  OnDeviceModelUiMetadata& operator=(OnDeviceModelUiMetadata&&);
  ~OnDeviceModelUiMetadata();

  // High-level capability category used for grouping and metrics.
  OnDeviceModelCategory category = OnDeviceModelCategory::kGeneralPurpose;
  // Localized user-facing title of the capability (e.g. "General-purpose
  // writing").
  std::u16string category_title;
  // Localized description of what the capability does.
  std::u16string category_description;
  // User-facing display name of the underlying model (e.g. "Gemma 4").
  std::u16string model_display_name;
  // Localized bullet points explaining specific use cases and scope when
  // expanded in Settings.
  std::vector<std::u16string> details;
};

// Returns whether `base_model` in `category` is enabled for user-facing
// surfaces by client-side feature flags. Passed to `ManifestBrokerState` to
// gate `kDownloadable` visibility and `InstallCapability()`.
bool IsOnDeviceModelEnabled(OnDeviceBaseModel base_model,
                            OnDeviceModelCategory category);

// Returns localized UI metadata for a visible `model_info` returned by
// `OnDeviceModelControl`.
OnDeviceModelUiMetadata GetOnDeviceModelUiMetadata(
    const OnDeviceModelControl::ModelInfo& model_info);

}  // namespace optimization_guide

#endif  // CHROME_BROWSER_OPTIMIZATION_GUIDE_MODEL_EXECUTION_ON_DEVICE_MODEL_UI_METADATA_H_
