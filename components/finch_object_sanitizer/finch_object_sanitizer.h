// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FINCH_OBJECT_SANITIZER_FINCH_OBJECT_SANITIZER_H_
#define COMPONENTS_FINCH_OBJECT_SANITIZER_FINCH_OBJECT_SANITIZER_H_

#include "base/feature_list.h"
#include "components/finch_object_sanitizer/config.h"

namespace finch_object_sanitizer {

BASE_DECLARE_FEATURE(kFinchObjectSanitizer);

inline constexpr char kFinchObjectSanitizerConfigParamName[] = "config";

// Initializes FinchObjectSanitizer for the current process based on feature
// flags and field-trial configuration. Idempotent.
void Initialize();

// Installs the given config into the allocator shim. Returns true if installed,
// false if empty, already installed, or unsupported on this build.
bool InstallForTesting(const Config& config);

// Uninstalls the allocator dispatch from the shim. Leaves the published config
// in place to ensure ongoing allocations do not crash.
void UninstallForTesting();

// Test helper that installs a configuration and uninstalls it on destruction.
class ScopedFinchObjectSanitizerForTesting {
 public:
  explicit ScopedFinchObjectSanitizerForTesting(const Config& config);
  ~ScopedFinchObjectSanitizerForTesting();

  ScopedFinchObjectSanitizerForTesting(
      const ScopedFinchObjectSanitizerForTesting&) = delete;
  ScopedFinchObjectSanitizerForTesting& operator=(
      const ScopedFinchObjectSanitizerForTesting&) = delete;

 private:
  bool installed_ = false;
};

}  // namespace finch_object_sanitizer

#endif  // COMPONENTS_FINCH_OBJECT_SANITIZER_FINCH_OBJECT_SANITIZER_H_
