// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/android/android_manifest.h"

#include <stddef.h>

#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/configs/summarize_solution_config.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/proto/android_solution_config.pb.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/model_execution.pb.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "services/on_device_model/android/model_downloader_android.h"

namespace optimization_guide {
namespace {

using AICoreModelSpec = ::on_device_model::AICoreModelSpec;
using ConfigCompatibility = AndroidManifest::ConfigCompatibility;

// Config files are tidy, so limit memory use when reading
// corrupt or oversized files to avoid excessive memory consumption.
constexpr size_t kMaxConfigBytes = 1024 * 1024;

ConfigCompatibility GetCompatibility(
    const proto::AndroidModelRequirements& requirements,
    const AICoreModelSpec& model_spec) {
  // Without a required model name, any model is considered compatible.
  if (requirements.model_name().empty()) {
    return ConfigCompatibility::kCompatible;
  }
  if (requirements.model_name() != model_spec.name) {
    return ConfigCompatibility::kModelNameMismatch;
  }
  if (!requirements.model_version().empty()) {
    if (model_spec.version.empty()) {
      return ConfigCompatibility::kModelVersionUnavailable;
    }
    if (requirements.model_version() != model_spec.version) {
      return ConfigCompatibility::kModelVersionMismatch;
    }
  }
  return ConfigCompatibility::kCompatible;
}

template <typename Config>
proto::Any MakeFeatureRoutingConfig(mojom::OnDeviceFeature feature) {
  Config config;
  config.set_default_use_case(ToUseCaseName(feature));
  proto::Any packed_config;
  packed_config.set_type_url(
      base::StrCat({"type.googleapis.com/", config.GetTypeName()}));
  config.SerializeToString(packed_config.mutable_value());
  return packed_config;
}

}  // namespace

AndroidManifest::AndroidManifest() = default;
AndroidManifest::AndroidManifest(const AndroidManifest&) = default;
AndroidManifest& AndroidManifest::operator=(const AndroidManifest&) = default;
AndroidManifest::AndroidManifest(AndroidManifest&&) = default;
AndroidManifest& AndroidManifest::operator=(AndroidManifest&&) = default;
AndroidManifest::~AndroidManifest() = default;

base::expected<proto::AndroidSolutionConfig, AndroidManifest::LoadResult>
AndroidManifest::Load(const base::FilePath& directory) {
  if (directory.empty()) {
    return base::unexpected(LoadResult::kReadFailed);
  }
  std::string bytes;
  if (!base::ReadFileToStringWithMaxSize(
          directory.Append(kAndroidSummarizerConfigFileName), &bytes,
          kMaxConfigBytes)) {
    return base::unexpected(LoadResult::kReadFailed);
  }
  proto::AndroidSolutionConfig config;
  if (!config.ParseFromString(bytes)) {
    return base::unexpected(LoadResult::kParseFailed);
  }
  const auto& solution = config.solution_config();
  if (!solution.has_feature() || !solution.feature().has_feature()) {
    return base::unexpected(LoadResult::kMissingFeature);
  }
  if (solution.feature().feature() !=
      proto::MODEL_EXECUTION_FEATURE_SUMMARIZE) {
    return base::unexpected(LoadResult::kFeatureMismatch);
  }
  return config;
}

AndroidManifest AndroidManifest::CreateFromBuiltin() {
  AndroidManifest manifest;
  proto::AndroidSolutionConfig config;
  *config.mutable_solution_config() = BuildAndroidSummarizeSolutionConfig();
  manifest.builtin_configs_.emplace(
      ToUseCaseName(mojom::OnDeviceFeature::kSummarize), std::move(config));
  return manifest;
}

AndroidManifest AndroidManifest::CreateFromComponent(
    ConfigMap component_configs) {
  // Keep built-in fallbacks for missing or incompatible component configs.
  auto manifest = CreateFromBuiltin();
  manifest.component_configs_ = std::move(component_configs);
  return manifest;
}

AndroidManifest::FeatureRoutingConfigMap
AndroidManifest::GetFeatureRoutingConfigs() {
  FeatureRoutingConfigMap configs;
  configs.emplace(mojom::OnDeviceFeature::kSummarize,
                  MakeFeatureRoutingConfig<proto::SummarizerFeatureConfig>(
                      mojom::OnDeviceFeature::kSummarize));
  return configs;
}

const proto::SolutionConfig* AndroidManifest::SelectConfig(
    const std::string& use_case_name,
    const AICoreModelSpec& model_spec) const {
  // Prefer a compatible component config over the built-in fallback.
  auto component = component_configs_.find(use_case_name);
  if (component != component_configs_.end()) {
    auto compatibility =
        GetCompatibility(component->second.model_requirements(), model_spec);
    // TODO(crbug.com/592051714): Record compatibility only when the selection
    // changes.
    base::UmaHistogramEnumeration(
        "OptimizationGuide.ModelExecution.AndroidConfigCompatibility",
        compatibility);
    if (compatibility == ConfigCompatibility::kCompatible) {
      return &component->second.solution_config();
    }
  }

  auto builtin = builtin_configs_.find(use_case_name);
  if (builtin != builtin_configs_.end()) {
    return &builtin->second.solution_config();
  }
  return nullptr;
}

}  // namespace optimization_guide
