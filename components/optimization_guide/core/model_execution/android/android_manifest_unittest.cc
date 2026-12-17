// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/android/android_manifest.h"

#include <optional>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/configs/summarize_solution_config.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/proto/android_solution_config.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/model_execution.pb.h"
#include "components/optimization_guide/proto/model_quality_metadata.pb.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "services/on_device_model/android/model_downloader_android.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

using AICoreModelSpec = ::on_device_model::AICoreModelSpec;

AICoreModelSpec TestModelSpec() {
  return {.name = "model", .version = "1"};
}

proto::SolutionConfig MakeConfig(mojom::OnDeviceFeature feature) {
  proto::SolutionConfig config;
  *config.mutable_feature() = SimpleTestFeatureConfig();
  config.mutable_feature()->set_feature(ToModelExecutionFeatureProto(feature));
  return config;
}

proto::AndroidSolutionConfig MakeAndroidConfig() {
  proto::AndroidSolutionConfig config;
  *config.mutable_solution_config() = BuildAndroidSummarizeSolutionConfig();
  return config;
}

AndroidManifest MakeManifest(proto::AndroidSolutionConfig config) {
  AndroidManifest::ConfigMap configs;
  configs.emplace(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                  std::move(config));
  return AndroidManifest::CreateFromComponent(std::move(configs));
}

TEST(AndroidManifestTest, CopiesAndMovesPreserveSnapshotIdentity) {
  auto original = AndroidManifest::CreateFromBuiltin();
  const auto id = original.id();
  auto copy = original;
  EXPECT_EQ(copy.id(), id);
  auto moved = std::move(copy);
  EXPECT_EQ(moved.id(), id);
  auto assigned = AndroidManifest::CreateFromBuiltin();
  EXPECT_NE(assigned.id(), id);
  assigned = original;
  EXPECT_EQ(assigned.id(), id);
  auto move_assigned = AndroidManifest::CreateFromBuiltin();
  move_assigned = std::move(assigned);
  EXPECT_EQ(move_assigned.id(), id);
}

TEST(AndroidManifestTest, ComponentManifestRetainsBuiltinFallbacks) {
  AndroidManifest::ConfigMap configs;
  proto::AndroidSolutionConfig config;
  *config.mutable_solution_config() = MakeConfig(mojom::OnDeviceFeature::kTest);
  configs.emplace(ToUseCaseName(mojom::OnDeviceFeature::kTest),
                  std::move(config));

  auto manifest = AndroidManifest::CreateFromComponent(std::move(configs));

  // Summarizer falls back to its built-in config.
  EXPECT_TRUE(
      manifest
          .SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                        TestModelSpec())
          .config);
  // The test feature uses the component config.
  EXPECT_TRUE(manifest
                  .SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kTest),
                                TestModelSpec())
                  .config);
  // An unregistered use case returns neither config.
  EXPECT_FALSE(
      manifest.SelectConfig("unknown use case", TestModelSpec()).config);
}

TEST(AndroidManifestTest, EmptyComponentConfigsUseBuiltinConfig) {
  // An empty override map still produces a manifest with built-in configs.
  auto manifest =
      AndroidManifest::CreateFromComponent(AndroidManifest::ConfigMap{});
  const auto selected = manifest.SelectConfig(
      ToUseCaseName(mojom::OnDeviceFeature::kSummarize), TestModelSpec());
  ASSERT_TRUE(selected.config);
  EXPECT_EQ(selected.config->feature().feature(),
            proto::MODEL_EXECUTION_FEATURE_SUMMARIZE);
  EXPECT_EQ(selected.config->feature().input_config().max_execute_tokens(),
            kAndroidMaxExecuteTokens);
  EXPECT_EQ(selected.config->feature().output_config().max_output_tokens(),
            kAndroidMaxOutputTokens);
}

TEST(AndroidManifestTest, LoadReportsMissingFileReadError) {
  base::ScopedTempDir directory;
  ASSERT_TRUE(directory.CreateUniqueTempDir());
  base::expected<proto::AndroidSolutionConfig, AndroidManifest::LoadResult>
      result = AndroidManifest::Load(directory.GetPath());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), AndroidManifest::LoadResult::kReadFailed);
}

TEST(AndroidManifestTest, LoadReportsEmptyDirectoryReadError) {
  base::ScopedTempDir directory;
  ASSERT_TRUE(directory.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(
      directory.GetPath().Append(kAndroidSummarizerConfigFileName),
      MakeAndroidConfig().SerializeAsString()));

  // Save the current working directory so it can be restored later.
  base::FilePath original_directory;
  ASSERT_TRUE(base::GetCurrentDirectory(&original_directory));
  // Change the working directory to the temporary directory that contains the
  // config.
  ASSERT_TRUE(base::SetCurrentDirectory(directory.GetPath()));
  // An empty directory must fail to load even when the working directory has a
  // config.
  auto result = AndroidManifest::Load(base::FilePath());
  // Restore the working directory so it does not affect later tests.
  ASSERT_TRUE(base::SetCurrentDirectory(original_directory));

  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), AndroidManifest::LoadResult::kReadFailed);
}

TEST(AndroidManifestTest, LoadReportsOversizedReadError) {
  base::ScopedTempDir directory;
  ASSERT_TRUE(directory.CreateUniqueTempDir());
  const base::FilePath path =
      directory.GetPath().Append(kAndroidSummarizerConfigFileName);
  auto config = MakeAndroidConfig();
  config.mutable_solution_config()
      ->mutable_feature()
      ->mutable_input_config()
      ->set_request_base_name(std::string(1024 * 1024, 'x'));
  ASSERT_TRUE(base::WriteFile(path, config.SerializeAsString()));

  base::expected<proto::AndroidSolutionConfig, AndroidManifest::LoadResult>
      result = AndroidManifest::Load(directory.GetPath());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), AndroidManifest::LoadResult::kReadFailed);
}

TEST(AndroidManifestTest, LoadReportsParseError) {
  base::ScopedTempDir directory;
  ASSERT_TRUE(directory.CreateUniqueTempDir());
  const auto path =
      directory.GetPath().Append(kAndroidSummarizerConfigFileName);
  ASSERT_TRUE(base::WriteFile(path, "invalid protobuf"));
  base::expected<proto::AndroidSolutionConfig, AndroidManifest::LoadResult>
      result = AndroidManifest::Load(directory.GetPath());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), AndroidManifest::LoadResult::kParseFailed);
}

TEST(AndroidManifestTest, LoadReportsMissingFeatureError) {
  base::ScopedTempDir directory;
  ASSERT_TRUE(directory.CreateUniqueTempDir());
  const base::FilePath path =
      directory.GetPath().Append(kAndroidSummarizerConfigFileName);
  // An empty protobuf and a config without a feature are both invalid.
  ASSERT_TRUE(base::WriteFile(path, ""));
  base::expected<proto::AndroidSolutionConfig, AndroidManifest::LoadResult>
      result = AndroidManifest::Load(directory.GetPath());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), AndroidManifest::LoadResult::kMissingFeature);

  proto::AndroidSolutionConfig config;
  config.mutable_solution_config()
      ->mutable_model_versions()
      ->set_text_safety_model_version(1);
  ASSERT_TRUE(base::WriteFile(path, config.SerializeAsString()));
  result = AndroidManifest::Load(directory.GetPath());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), AndroidManifest::LoadResult::kMissingFeature);

  config = MakeAndroidConfig();
  config.mutable_solution_config()->mutable_feature()->clear_feature();
  ASSERT_TRUE(base::WriteFile(path, config.SerializeAsString()));
  result = AndroidManifest::Load(directory.GetPath());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), AndroidManifest::LoadResult::kMissingFeature);
}

TEST(AndroidManifestTest, LoadReportsMismatchedFeatureError) {
  base::ScopedTempDir directory;
  ASSERT_TRUE(directory.CreateUniqueTempDir());
  const base::FilePath path =
      directory.GetPath().Append(kAndroidSummarizerConfigFileName);
  auto config = MakeAndroidConfig();
  config.mutable_solution_config()->mutable_feature()->set_feature(
      proto::MODEL_EXECUTION_FEATURE_TEST);
  ASSERT_TRUE(base::WriteFile(path, config.SerializeAsString()));
  base::expected<proto::AndroidSolutionConfig, AndroidManifest::LoadResult>
      result = AndroidManifest::Load(directory.GetPath());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), AndroidManifest::LoadResult::kFeatureMismatch);
}

TEST(AndroidManifestTest, LoadsAndroidConfigWithModelRequirements) {
  base::ScopedTempDir directory;
  ASSERT_TRUE(directory.CreateUniqueTempDir());
  auto android_config = MakeAndroidConfig();
  android_config.mutable_solution_config()
      ->mutable_feature()
      ->mutable_input_config()
      ->set_max_execute_tokens(456);
  android_config.mutable_model_requirements()->set_model_name("model");
  android_config.mutable_model_requirements()->set_model_version("1");
  const auto path =
      directory.GetPath().Append(kAndroidSummarizerConfigFileName);
  ASSERT_TRUE(base::WriteFile(path, android_config.SerializeAsString()));

  auto result = AndroidManifest::Load(directory.GetPath());
  ASSERT_TRUE(result);
  EXPECT_EQ(
      result->solution_config().feature().input_config().max_execute_tokens(),
      456u);
  EXPECT_EQ(result->model_requirements().model_name(), "model");
  EXPECT_EQ(result->model_requirements().model_version(), "1");
}

TEST(AndroidManifestTest, SelectsConfigBasedOnModelSpec) {
  auto config = MakeAndroidConfig();
  config.mutable_solution_config()
      ->mutable_feature()
      ->mutable_input_config()
      ->set_max_execute_tokens(1234);
  config.mutable_model_requirements()->set_model_name("model");
  config.mutable_model_requirements()->set_model_version("1");
  auto manifest = MakeManifest(std::move(config));

  const auto selected =
      manifest.SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                            {.name = "model", .version = "1"});
  ASSERT_TRUE(selected.config);
  EXPECT_EQ(selected.config->feature().input_config().max_execute_tokens(),
            1234u);

  // A mismatched model name or version selects the built-in config.
  const auto fallback_for_name_mismatch =
      manifest.SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                            {.name = "other", .version = "1"});
  ASSERT_TRUE(fallback_for_name_mismatch.config);
  EXPECT_EQ(fallback_for_name_mismatch.config->feature()
                .input_config()
                .max_execute_tokens(),
            kAndroidMaxExecuteTokens);

  const auto fallback_for_version_mismatch =
      manifest.SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                            {.name = "model", .version = "2"});
  ASSERT_TRUE(fallback_for_version_mismatch.config);
  EXPECT_EQ(fallback_for_version_mismatch.config->feature()
                .input_config()
                .max_execute_tokens(),
            kAndroidMaxExecuteTokens);
}

TEST(AndroidManifestTest,
     RequiredModelVersionFallsBackWhenReportedVersionUnavailable) {
  auto config = MakeAndroidConfig();
  config.mutable_model_requirements()->set_model_name("model");
  config.mutable_model_requirements()->set_model_version("1");
  config.mutable_solution_config()
      ->mutable_feature()
      ->mutable_input_config()
      ->set_max_execute_tokens(1234);
  auto manifest = MakeManifest(std::move(config));

  // Required model version is specified, but the reported version is
  // unavailable. Falls back to the built-in config.
  const auto selected =
      manifest.SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                            {.name = "model", .version = ""});
  ASSERT_TRUE(selected.config);
  EXPECT_EQ(selected.config->feature().input_config().max_execute_tokens(),
            kAndroidMaxExecuteTokens);
}

TEST(AndroidManifestTest, NameOnlyRequirementMatchesAnyModelSpecVersion) {
  auto config = MakeAndroidConfig();
  config.mutable_model_requirements()->set_model_name("model");
  config.mutable_solution_config()
      ->mutable_feature()
      ->mutable_input_config()
      ->set_max_execute_tokens(1234);
  auto manifest = MakeManifest(std::move(config));
  // Name-only requirement matches empty version.
  auto selected =
      manifest.SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                            {.name = "model", .version = ""});
  ASSERT_TRUE(selected.config);
  EXPECT_EQ(selected.config->feature().input_config().max_execute_tokens(),
            1234u);

  // Name-only requirement matches version "1".
  selected =
      manifest.SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                            {.name = "model", .version = "1"});
  ASSERT_TRUE(selected.config);
  EXPECT_EQ(selected.config->feature().input_config().max_execute_tokens(),
            1234u);
}

TEST(AndroidManifestTest, EmptyRequirementsMatchAnyModel) {
  auto config = MakeAndroidConfig();
  config.mutable_solution_config()
      ->mutable_feature()
      ->mutable_input_config()
      ->set_max_execute_tokens(1234);
  auto manifest = MakeManifest(std::move(config));
  const auto selected =
      manifest.SelectConfig(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                            {.name = "another", .version = "2"});
  ASSERT_TRUE(selected.config);
  EXPECT_EQ(selected.config->feature().input_config().max_execute_tokens(),
            1234u);
}

TEST(AndroidManifestTest, ReportsComponentConfigCompatibility) {
  const auto use_case = ToUseCaseName(mojom::OnDeviceFeature::kSummarize);
  using ConfigCompatibility = AndroidManifest::ConfigCompatibility;

  auto builtin_manifest = AndroidManifest::CreateFromBuiltin();
  const auto built_result =
      builtin_manifest.SelectConfig(use_case, TestModelSpec());
  EXPECT_TRUE(built_result.config);
  EXPECT_FALSE(built_result.compatibility);

  auto config = MakeAndroidConfig();
  config.mutable_model_requirements()->set_model_name("model");
  config.mutable_model_requirements()->set_model_version("1");
  auto manifest = MakeManifest(std::move(config));
  const auto compatible_result =
      manifest.SelectConfig(use_case, TestModelSpec());
  EXPECT_TRUE(compatible_result.config);
  EXPECT_EQ(compatible_result.compatibility, ConfigCompatibility::kCompatible);
  const auto name_mismatch_result =
      manifest.SelectConfig(use_case, {.name = "other", .version = "1"});
  EXPECT_TRUE(name_mismatch_result.config);
  EXPECT_EQ(name_mismatch_result.compatibility,
            ConfigCompatibility::kModelNameMismatch);
  const auto version_mismatch_result =
      manifest.SelectConfig(use_case, {.name = "model", .version = "2"});
  EXPECT_TRUE(version_mismatch_result.config);
  EXPECT_EQ(version_mismatch_result.compatibility,
            ConfigCompatibility::kModelVersionMismatch);
  const auto version_unavailable_result =
      manifest.SelectConfig(use_case, {.name = "model", .version = ""});
  EXPECT_TRUE(version_unavailable_result.config);
  EXPECT_EQ(version_unavailable_result.compatibility,
            ConfigCompatibility::kModelVersionUnavailable);
}

}  // namespace
}  // namespace optimization_guide
