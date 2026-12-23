// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_ANDROID_MANIFEST_MONITOR_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_ANDROID_MANIFEST_MONITOR_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/android/android_manifest.h"

class PrefService;

namespace base {
class SequencedTaskRunner;
class Token;
}  // namespace base

namespace optimization_guide {

class ManifestProvider;

namespace features {
BASE_DECLARE_FEATURE(kAndroidModelConfigComponentLoading);
}  // namespace features

// Manages the active Android manifest snapshot (component updates with lazy
// built-in fallback) and evaluates whether model execution is allowed.
// Must be used and destroyed on its constructing sequence.
class AndroidManifestMonitor {
 public:
  // `local_state` must outlive this monitor. `provider` and
  // `on_manifest_changed` must not be null. Subscribes to `provider` when
  // on-device execution and component config loading are enabled, and invokes
  // `on_manifest_changed` synchronously on this sequence whenever a new
  // manifest snapshot is accepted (lazy built-in fallback creation and failed
  // loads do not notify).
  AndroidManifestMonitor(PrefService& local_state,
                         std::unique_ptr<ManifestProvider> provider,
                         base::RepeatingClosure on_manifest_changed);
  ~AndroidManifestMonitor();

  AndroidManifestMonitor(const AndroidManifestMonitor&) = delete;
  AndroidManifestMonitor& operator=(const AndroidManifestMonitor&) = delete;

  // Creates the built-in fallback on first use if no component has loaded.
  const AndroidManifest& GetManifest() LIFETIME_BOUND;

  // Returns whether `id` matches the currently active manifest snapshot.
  bool IsManifestActive(const base::Token& id) const;

  // Returns whether on-device model execution is currently enabled by feature
  // flag and allowed by enterprise policy.
  bool IsModelAllowed() const;

  // Replaces the active manifest snapshot and notifies `on_manifest_changed_`.
  // Used by the fake broker to supply configurations for test-only features.
  void SetManifestForTesting(AndroidManifest manifest);

 private:
  void OnManifestReady(std::optional<base::FilePath> directory);
  void OnComponentManifestLoaded(
      base::expected<AndroidManifest, AndroidManifest::LoadResult> manifest);
  void ApplyManifest(AndroidManifest manifest);

  const raw_ref<PrefService> local_state_;
  // Supplies notifications when component config directories become available.
  const std::unique_ptr<ManifestProvider> provider_;
  base::RepeatingClosure on_manifest_changed_;
  // Stores the solution configs for Android model execution. Initialized lazily
  // from built-ins unless component configs arrive first; replaced on component
  // updates.
  std::optional<AndroidManifest> manifest_;
  // Loads component configs in notification order so older loads cannot
  // overwrite newer snapshots.
  scoped_refptr<base::SequencedTaskRunner> load_task_runner_;
  base::CallbackListSubscription manifest_ready_subscription_;
  base::WeakPtrFactory<AndroidManifestMonitor> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_ANDROID_MANIFEST_MONITOR_H_
