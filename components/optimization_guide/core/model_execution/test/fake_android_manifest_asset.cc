// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/test/fake_android_manifest_asset.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "components/optimization_guide/core/model_execution/android/android_manifest.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/proto/android_solution_config.pb.h"

namespace optimization_guide {

FakeAndroidManifestAsset::FakeAndroidManifestAsset() = default;
FakeAndroidManifestAsset::~FakeAndroidManifestAsset() = default;

void FakeAndroidManifestAsset::AddAndroidSolutionConfig(
    const std::string& use_case,
    proto::AndroidSolutionConfig config) {
  auto feature = GetFeatureForUseCase(use_case);
  CHECK(feature);
  CHECK_EQ(config.solution_config().feature().feature(),
           ToModelExecutionFeatureProto(*feature));
  configs_.insert_or_assign(use_case, std::move(config));
}

AndroidManifest FakeAndroidManifestAsset::CreateManifest() const {
  return AndroidManifest::CreateManifestForTesting(configs_);
}

}  // namespace optimization_guide
