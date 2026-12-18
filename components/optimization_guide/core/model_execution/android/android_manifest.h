// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_ANDROID_MANIFEST_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_ANDROID_MANIFEST_H_

#include <optional>
#include <string>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/token.h"
#include "base/types/expected.h"
#include "components/optimization_guide/proto/android_solution_config.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-forward.h"

namespace base {
class TaskRunner;
}  // namespace base

namespace on_device_model {
struct AICoreModelSpec;
}  // namespace on_device_model

namespace optimization_guide {

// The Summarizer config file name in the component installation directory.
inline constexpr base::FilePath::CharType kAndroidSummarizerConfigFileName[] =
    FILE_PATH_LITERAL("android_summarizer_solution_config.binarypb");

// Describes how to construct ModelBroker solutions using AICore-owned models.
class AndroidManifest {
 public:
  using FeatureRoutingConfigMap =
      base::flat_map<mojom::OnDeviceFeature, proto::Any>;
  // Keyed by use case name (see ToUseCaseName()).
  using ConfigMap = base::flat_map<std::string, proto::AndroidSolutionConfig>;

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(LoadResult)
  enum class LoadResult {
    kSuccess = 0,
    kReadFailed = 1,
    kParseFailed = 2,
    kMissingFeature = 3,
    kFeatureMismatch = 4,
    kMaxValue = kFeatureMismatch,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OptimizationGuideAndroidManifestLoadResult)

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ConfigCompatibility)
  enum class ConfigCompatibility {
    kCompatible = 0,
    kModelNameMismatch = 1,
    kModelVersionMismatch = 2,
    kModelVersionUnavailable = 3,
    kMaxValue = kModelVersionUnavailable,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OptimizationGuideAndroidConfigCompatibility)

  struct SelectedConfig {
    raw_ptr<const proto::SolutionConfig> config = nullptr;
    std::optional<ConfigCompatibility> compatibility;
  };

  AndroidManifest(const AndroidManifest&);
  AndroidManifest& operator=(const AndroidManifest&);
  AndroidManifest(AndroidManifest&&);
  AndroidManifest& operator=(AndroidManifest&&);
  ~AndroidManifest();

  // Reads the component config on `task_runner` and invokes `callback` on the
  // calling sequence. Adds no ordering guarantees beyond `task_runner`, so
  // callers that require ordered loads should pass a `SequencedTaskRunner`.
  static void Load(
      base::TaskRunner& task_runner,
      const base::FilePath& directory,
      base::OnceCallback<void(base::expected<AndroidManifest, LoadResult>)>
          callback);
  static AndroidManifest CreateFromBuiltin();
  static FeatureRoutingConfigMap GetFeatureRoutingConfigs();
  // Creates a manifest using `component_configs`, retaining built-in
  // fallbacks for use cases omitted from `component_configs` or
  // incompatible with the model.
  static AndroidManifest CreateManifestForTesting(ConfigMap component_configs);

  // Selects a compatible component config for the use case, or its built-in
  // fallback. Returns a `SelectedConfig` struct where `config` is null when
  // neither is available and `compatibility` is set to the component comparison
  // result, or nullopt when there is no component config.
  SelectedConfig SelectConfig(
      const std::string& use_case_name,
      const ::on_device_model::AICoreModelSpec& model_spec) const;

  // Unique snapshot ID for this manifest.
  const base::Token& id() const { return id_; }

 private:
  AndroidManifest();

  static base::expected<AndroidManifest, LoadResult> LoadOnBackground(
      const base::FilePath& directory);

  ConfigMap builtin_configs_;
  ConfigMap component_configs_;
  base::Token id_ = base::Token::CreateRandom();
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_ANDROID_MANIFEST_H_
