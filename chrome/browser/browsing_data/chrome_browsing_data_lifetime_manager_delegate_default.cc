// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
#include "chrome/browser/browsing_data/chrome_browsing_data_lifetime_manager_delegate.h"
// clang-format on

#include <memory>

#include "base/functional/callback.h"
#include "build/build_config.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace {

#if !BUILDFLAG(IS_ANDROID)
class DefaultOnExitDeletionHandle
    : public ChromeBrowsingDataLifetimeManagerDelegate::OnExitDeletionHandle {
 public:
  DefaultOnExitDeletionHandle()
      : keep_alive_(KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER,
                    KeepAliveRestartOption::DISABLED) {}
  ~DefaultOnExitDeletionHandle() override = default;

  bool IsHoldingKeepAlive() const override { return true; }
  void OnCompleted() override {}

 private:
  ScopedKeepAlive keep_alive_;
};
#endif  // !BUILDFLAG(IS_ANDROID)

class DefaultBrowsingDataLifetimeManagerDelegate
    : public ChromeBrowsingDataLifetimeManagerDelegate {
 public:
  DefaultBrowsingDataLifetimeManagerDelegate() = default;
  ~DefaultBrowsingDataLifetimeManagerDelegate() override = default;

  void OnClearBrowsingDataOnExitPolicyConfigured() override {}

  bool ShouldDeferOnExitDeletion(bool keep_browser_alive) const override {
    return false;
  }

  std::unique_ptr<OnExitDeletionHandle> CreateOnExitDeletionHandle(
      bool keep_browser_alive,
      base::OnceClosure on_keep_alive_released) override {
#if BUILDFLAG(IS_ANDROID)
    return nullptr;
#else
    if (!keep_browser_alive) {
      return nullptr;
    }
    return std::make_unique<DefaultOnExitDeletionHandle>();
#endif  // BUILDFLAG(IS_ANDROID)
  }
};

}  // namespace

ChromeBrowsingDataLifetimeManagerDelegate::OnExitDeletionHandle::
    ~OnExitDeletionHandle() = default;

// static
std::unique_ptr<ChromeBrowsingDataLifetimeManagerDelegate>
ChromeBrowsingDataLifetimeManagerDelegate::Create() {
  return std::make_unique<DefaultBrowsingDataLifetimeManagerDelegate>();
}

ChromeBrowsingDataLifetimeManagerDelegate::
    ~ChromeBrowsingDataLifetimeManagerDelegate() = default;
