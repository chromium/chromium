// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/android/android_manifest_monitor.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/token.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/android/android_manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_provider.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/prefs/pref_service.h"

namespace optimization_guide {

namespace features {
// TODO(crbug.com/584946010): Enable only after component configs are served
// and validated.
BASE_FEATURE(kAndroidModelConfigComponentLoading,
             base::FEATURE_DISABLED_BY_DEFAULT);
}  // namespace features

AndroidManifestMonitor::AndroidManifestMonitor(
    PrefService& local_state,
    std::unique_ptr<ManifestProvider> provider,
    base::RepeatingClosure on_manifest_changed)
    : local_state_(local_state),
      provider_(std::move(provider)),
      on_manifest_changed_(std::move(on_manifest_changed)) {
  CHECK(provider_);
  CHECK(on_manifest_changed_);

  if (features::IsOnDeviceExecutionEnabled() &&
      base::FeatureList::IsEnabled(
          features::kAndroidModelConfigComponentLoading)) {
    // TODO(crbug.com/585244210): Use BrokerInit's task runner to support
    // priority increases for manifest loading.
    load_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
        {base::MayBlock(), base::TaskPriority::BEST_EFFORT});
    manifest_ready_subscription_ = provider_->ListenForManifestReady(
        base::BindRepeating(&AndroidManifestMonitor::OnManifestReady,
                            weak_ptr_factory_.GetWeakPtr()));
  }
}

AndroidManifestMonitor::~AndroidManifestMonitor() = default;

const AndroidManifest& AndroidManifestMonitor::GetManifest() {
  if (!manifest_) {
    manifest_ = AndroidManifest::CreateFromBuiltin();
  }
  return *manifest_;
}

bool AndroidManifestMonitor::IsManifestActive(const base::Token& id) const {
  return manifest_ && manifest_->id() == id;
}

bool AndroidManifestMonitor::IsModelAllowed() const {
  return features::IsOnDeviceExecutionEnabled() &&
         model_execution::prefs::
                 GetGenAILocalFoundationalModelEnterprisePolicySettings(
                     &local_state_.get()) ==
             model_execution::prefs::
                 GenAILocalFoundationalModelEnterprisePolicySettings::kAllowed;
}

void AndroidManifestMonitor::SetManifestForTesting(AndroidManifest manifest) {
  CHECK_IS_TEST();
  ApplyManifest(std::move(manifest));
}

void AndroidManifestMonitor::OnManifestReady(
    std::optional<base::FilePath> directory) {
  if (!directory) {
    return;
  }
  AndroidManifest::Load(
      *load_task_runner_, *directory,
      base::BindOnce(&AndroidManifestMonitor::OnComponentManifestLoaded,
                     weak_ptr_factory_.GetWeakPtr()));
}

void AndroidManifestMonitor::OnComponentManifestLoaded(
    base::expected<AndroidManifest, AndroidManifest::LoadResult> manifest) {
  if (!manifest) {
    // kSuccess is a histogram result, not a valid error, so error() should
    // never return kSuccess.
    CHECK_NE(manifest.error(), AndroidManifest::LoadResult::kSuccess);
  }
  base::UmaHistogramEnumeration(
      "OptimizationGuide.ModelExecution.AndroidManifestLoadResult",
      manifest ? AndroidManifest::LoadResult::kSuccess : manifest.error());
  if (manifest) {
    ApplyManifest(std::move(*manifest));
  }
}

void AndroidManifestMonitor::ApplyManifest(AndroidManifest manifest) {
  // TODO(crbug.com/598348058): Avoid replacing an unchanged snapshot.
  manifest_ = std::move(manifest);
  on_manifest_changed_.Run();
}

}  // namespace optimization_guide
