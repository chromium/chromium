// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"

#include <string_view>

#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if !BUILDFLAG(IS_ANDROID)
#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "chrome/browser/lifetime/browser_shutdown.h"  // nogncheck
#include "chrome/test/base/testing_browser_process.h"  // nogncheck
#include "content/public/test/mock_render_process_host.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace webui {
namespace {

// The host of a Top Chrome WebUI that has moved to TopChromeWebUIProfile.
#if BUILDFLAG(IS_ANDROID)
constexpr const char* kMovedWebUIHost = chrome::kChromeUITabStripNtbHost;
#else
constexpr const char* kMovedWebUIHost = chrome::kChromeUIWebUIToolbarHost;
#endif

GURL GetMovedWebUiUrl(std::string_view scheme) {
  return GURL(base::StrCat(
      {scheme, url::kStandardSchemeSeparator, kMovedWebUIHost, "/"}));
}

class TopChromeWebUIProfileTest : public testing::Test {
 protected:
  TopChromeWebUIProfileTest() {
    feature_list_.InitAndEnableFeature(features::kTopChromeWebUISharedRenderer);
  }

  void TearDown() override {
    content::RenderProcessHost::SetRunRendererInProcess(false);
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile user_profile_;
};

// With --single-process, the only renderer process can't host the WebUIs of
// another BrowserContext, so the WebUIs stay in the user profile.
TEST_F(TopChromeWebUIProfileTest, UsesUserProfileInSingleProcess) {
  content::RenderProcessHost::SetRunRendererInProcess(true);
  EXPECT_FALSE(ShouldUseTopChromeWebUIProfile());
  EXPECT_EQ(&user_profile_,
            &GetProfileForTopChromeWebUIContents(
                &user_profile_, GetMovedWebUiUrl(content::kChromeUIScheme)));
}

// Only the WebUIs that have moved to TopChromeWebUIProfile are created there.
TEST_F(TopChromeWebUIProfileTest, UsesTopChromeWebUIProfileForMovedWebUIs) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  EXPECT_TRUE(ShouldUseTopChromeWebUIProfile());
  EXPECT_EQ(GetTopChromeWebUIProfile(),
            &GetProfileForTopChromeWebUIContents(
                &user_profile_, GetMovedWebUiUrl(content::kChromeUIScheme)));
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(GetTopChromeWebUIProfile(),
            &GetProfileForTopChromeWebUIContents(
                &user_profile_, GURL(chrome::kChromeUIOmniboxPopupURL)));
  EXPECT_EQ(GetTopChromeWebUIProfile(),
            &GetProfileForTopChromeWebUIContents(
                &user_profile_, GURL(chrome::kChromeUITabSearchURL)));
#endif
  EXPECT_EQ(&user_profile_,
            &GetProfileForTopChromeWebUIContents(
                &user_profile_, GURL("chrome://not-moved.top-chrome/")));
  EXPECT_EQ(
      &user_profile_,
      &GetProfileForTopChromeWebUIContents(
          &user_profile_, GetMovedWebUiUrl(content::kChromeUIUntrustedScheme)));
  EXPECT_EQ(&user_profile_, &GetProfileForTopChromeWebUIContents(
                                &user_profile_, GURL(url::kAboutBlankURL)));
}

#if !BUILDFLAG(IS_ANDROID)
// `MockRenderProcessHost` subclass that faithfully tracks `DisableRefCounts()`
// and enforces `RenderProcessHostImpl`'s refcount `CHECK`s.
class KeepAliveTestRenderProcessHost : public content::MockRenderProcessHost {
 public:
  // Creates a mock host associated with `browser_context`.
  explicit KeepAliveTestRenderProcessHost(
      content::BrowserContext* browser_context)
      : content::MockRenderProcessHost(browser_context) {}

  // Marks refcounts disabled on the first call (mirroring
  // `RenderProcessHostImpl::DisableRefCounts()` where the first call clears
  // refcounts and invokes `Cleanup()`, and repeat calls are no-ops).
  void DisableRefCounts() override {
    if (are_ref_counts_disabled_) {
      return;
    }
    are_ref_counts_disabled_ = true;
    content::MockRenderProcessHost::DisableRefCounts();
    if (cleanup_on_disable_) {
      Cleanup();
    }
  }

  // Returns whether `DisableRefCounts()` has been called on this host.
  bool AreRefCountsDisabled() override { return are_ref_counts_disabled_; }

  // Enforces `RenderProcessHostImpl`'s refcount preconditions before
  // incrementing.
  void IncrementPendingReuseRefCount() override {
    ASSERT_FALSE(are_ref_counts_disabled_);
    ASSERT_FALSE(IsDeletingSoon());
    content::MockRenderProcessHost::IncrementPendingReuseRefCount();
  }

  // Enforces that refcounts are still enabled and records decrement calls.
  // When `cleanup_on_zero_refcount_` is set and the refcount reaches zero,
  // invokes `Cleanup()` to match `RenderProcessHostImpl`, then invokes any
  // registered `on_decrement_` callback to simulate observer/teardown
  // re-entrancy triggered by cleanup.
  void DecrementPendingReuseRefCount() override {
    ASSERT_FALSE(are_ref_counts_disabled_);
    ++decrement_count_;
    content::MockRenderProcessHost::DecrementPendingReuseRefCount();
    if (cleanup_on_zero_refcount_ && GetPendingReuseRefCountForTesting() == 0) {
      Cleanup();
    }
    if (on_decrement_) {
      std::move(on_decrement_).Run();
    }
  }

  // Enables calling `Cleanup()` when the pending-reuse refcount drops to zero.
  void set_cleanup_on_zero_refcount(bool enabled) {
    cleanup_on_zero_refcount_ = enabled;
  }

  // Enables calling `Cleanup()` on the first `DisableRefCounts()` call.
  void set_cleanup_on_disable(bool enabled) { cleanup_on_disable_ = enabled; }

  // Registers a one-shot callback invoked inside
  // `DecrementPendingReuseRefCount()` to test re-entrancy.
  void set_on_decrement(base::OnceClosure on_decrement) {
    on_decrement_ = std::move(on_decrement);
  }

  // Returns the number of `DecrementPendingReuseRefCount()` calls observed.
  int decrement_count() const { return decrement_count_; }

 private:
  // Tracks whether `DisableRefCounts()` was invoked.
  bool are_ref_counts_disabled_ = false;
  // Whether dropping `pending_reuse_ref_count_` to zero triggers `Cleanup()`.
  bool cleanup_on_zero_refcount_ = false;
  // Whether the first `DisableRefCounts()` call triggers `Cleanup()`.
  bool cleanup_on_disable_ = false;
  // Optional callback run during `DecrementPendingReuseRefCount()`.
  base::OnceClosure on_decrement_;
  // Counts explicit `DecrementPendingReuseRefCount()` invocations.
  int decrement_count_ = 0;
};

// Test fixture for `MaybeKeepTopChromeWebUIProcessAlive()`.
class TopChromeWebUIProcessKeepAliveTest : public testing::Test {
 protected:
  // Configures `kTopChromeWebUISharedRenderer` and toggles
  // `kTopChromeWebUIKeepProcessAlive` according to `enable_keep_process_alive`
  // before `task_environment_` starts background threads.
  explicit TopChromeWebUIProcessKeepAliveTest(
      bool enable_keep_process_alive = true) {
    if (enable_keep_process_alive) {
      feature_list_.InitWithFeatures(
          {features::kTopChromeWebUISharedRenderer,
           features::kTopChromeWebUIKeepProcessAlive},
          {});
    } else {
      feature_list_.InitWithFeatures(
          {features::kTopChromeWebUISharedRenderer},
          {features::kTopChromeWebUIKeepProcessAlive});
    }
  }

  void TearDown() override {
    content::RenderProcessHost::SetMaxRendererProcessCount(0);
    browser_shutdown::ResetShutdownGlobalsForTesting();
    TestingBrowserProcess::GetGlobal()->SetShuttingDown(false);
  }

  // Creates a `KeepAliveTestRenderProcessHost` in `browser_context`, optionally
  // marked for Top Chrome WebUI and initialized.
  std::unique_ptr<KeepAliveTestRenderProcessHost> CreateHost(
      content::BrowserContext* browser_context,
      bool is_for_top_chrome_webui = true,
      bool initialize = true) {
    auto host =
        std::make_unique<KeepAliveTestRenderProcessHost>(browser_context);
    host->SetIsForTopChromeWebUI(is_for_top_chrome_webui);
    if (initialize) {
      host->Init();
    }
    return host;
  }

  // Scoped feature flags for the test case.
  base::test::ScopedFeatureList feature_list_;
  // Browser UI/IO task environment required by `TestingProfile` and
  // `MockRenderProcessHost`.
  content::BrowserTaskEnvironment task_environment_;
  // Regular user profile distinct from `TopChromeWebUIProfile`.
  TestingProfile user_profile_;
};

// Test fixture with `kTopChromeWebUIKeepProcessAlive` disabled before
// `BrowserTaskEnvironment` starts.
class TopChromeWebUIProcessKeepAliveDisabledTest
    : public TopChromeWebUIProcessKeepAliveTest {
 protected:
  // Initializes the fixture with `kTopChromeWebUIKeepProcessAlive` disabled.
  TopChromeWebUIProcessKeepAliveDisabledTest()
      : TopChromeWebUIProcessKeepAliveTest(
            /*enable_keep_process_alive=*/false) {}
};

TEST_F(TopChromeWebUIProcessKeepAliveDisabledTest, FeatureDisabledDoesNotPin) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;

  auto host = CreateHost(GetTopChromeWebUIProfile());
  MaybeKeepTopChromeWebUIProcessAlive(host.get());
  EXPECT_EQ(0, host->GetPendingReuseRefCountForTesting());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       RejectsNullWrongProfileAndNonTopChromeHostWithEmptySlot) {
  // No-op when `TopChromeWebUIProfile` has not been created yet.
  auto user_host = CreateHost(&user_profile_);
  MaybeKeepTopChromeWebUIProcessAlive(user_host.get());
  EXPECT_EQ(0, user_host->GetPendingReuseRefCountForTesting());

  ScopedTopChromeWebUIProfileForTesting scoped_profile;

  // Null host is ignored.
  MaybeKeepTopChromeWebUIProcessAlive(nullptr);

  // Host belonging to a regular user profile is ignored.
  MaybeKeepTopChromeWebUIProcessAlive(user_host.get());
  EXPECT_EQ(0, user_host->GetPendingReuseRefCountForTesting());

  // Host in `TopChromeWebUIProfile` with `IsForTopChromeWebUI() == false`
  // (e.g. a `kDedicatedProcess` WebUI) is rejected even when the slot is empty.
  auto non_top_chrome_host =
      CreateHost(GetTopChromeWebUIProfile(), /*is_for_top_chrome_webui=*/false);
  MaybeKeepTopChromeWebUIProcessAlive(non_top_chrome_host.get());
  EXPECT_EQ(0, non_top_chrome_host->GetPendingReuseRefCountForTesting());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest, SetHostMovesPinAndIsIdempotent) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  auto host_a = CreateHost(GetTopChromeWebUIProfile());
  auto host_b = CreateHost(GetTopChromeWebUIProfile());

  MaybeKeepTopChromeWebUIProcessAlive(host_a.get());
  EXPECT_EQ(1, host_a->GetPendingReuseRefCountForTesting());

  // Calling again with the already-pinned host is a no-op.
  MaybeKeepTopChromeWebUIProcessAlive(host_a.get());
  EXPECT_EQ(1, host_a->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(0, host_a->decrement_count());

  // Pinning a new host moves the single keep-alive slot from `host_a` to
  // `host_b`.
  MaybeKeepTopChromeWebUIProcessAlive(host_b.get());
  EXPECT_EQ(0, host_a->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(1, host_a->decrement_count());
  EXPECT_EQ(1, host_b->GetPendingReuseRefCountForTesting());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest, SetHostIsReentrancySafe) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  auto host_a = CreateHost(GetTopChromeWebUIProfile());
  auto host_b = CreateHost(GetTopChromeWebUIProfile());
  auto host_c = CreateHost(GetTopChromeWebUIProfile());

  MaybeKeepTopChromeWebUIProcessAlive(host_a.get());
  ASSERT_EQ(1, host_a->GetPendingReuseRefCountForTesting());

  // Re-entering `MaybeKeepTopChromeWebUIProcessAlive(host_c)` while releasing
  // `host_a` during the `host_a` -> `host_b` swap must leave `host_c` pinned
  // and cleanly release both `host_a` and `host_b`.
  host_a->set_on_decrement(base::BindLambdaForTesting(
      [&]() { MaybeKeepTopChromeWebUIProcessAlive(host_c.get()); }));
  MaybeKeepTopChromeWebUIProcessAlive(host_b.get());
  EXPECT_EQ(0, host_a->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(0, host_b->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(1, host_c->GetPendingReuseRefCountForTesting());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       SetHostSurvivesProfileDestructionDuringRelease) {
  std::optional<ScopedTopChromeWebUIProfileForTesting> scoped_profile(
      std::in_place);
  auto host_a = CreateHost(GetTopChromeWebUIProfile());
  auto host_b = CreateHost(GetTopChromeWebUIProfile());
  // Mirror `RenderProcessHostImpl` cleanup-on-zero so both hosts unregister
  // before `~TopChromeWebUIProfileImpl()` checks for dangling hosts.
  host_a->set_cleanup_on_zero_refcount(true);
  host_b->set_cleanup_on_zero_refcount(true);

  MaybeKeepTopChromeWebUIProcessAlive(host_a.get());
  ASSERT_EQ(1, host_a->GetPendingReuseRefCountForTesting());

  // Tearing down `TopChromeWebUIProfile` (and therefore the keep-alive object)
  // while `host_a` is decremented must release `host_b` without UAF.
  host_a->set_on_decrement(
      base::BindLambdaForTesting([&]() { scoped_profile.reset(); }));
  MaybeKeepTopChromeWebUIProcessAlive(host_b.get());
  EXPECT_EQ(0, host_a->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(0, host_b->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(1, host_b->decrement_count());
  EXPECT_TRUE(host_a->IsDeletingSoon());
  EXPECT_TRUE(host_b->IsDeletingSoon());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       ReleasesOnRenderProcessExitedAndAllowsRepinning) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  auto host_a = CreateHost(GetTopChromeWebUIProfile());
  auto host_b = CreateHost(GetTopChromeWebUIProfile());

  MaybeKeepTopChromeWebUIProcessAlive(host_a.get());
  ASSERT_EQ(1, host_a->GetPendingReuseRefCountForTesting());

  host_a->SimulateCrash();
  EXPECT_EQ(0, host_a->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(1, host_a->decrement_count());

  // A dead host cannot be re-pinned, but a healthy replacement host can.
  MaybeKeepTopChromeWebUIProcessAlive(host_a.get());
  EXPECT_EQ(0, host_a->GetPendingReuseRefCountForTesting());

  MaybeKeepTopChromeWebUIProcessAlive(host_b.get());
  EXPECT_EQ(1, host_b->GetPendingReuseRefCountForTesting());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       ClearsOnRenderProcessHostDestroyedWithoutExit) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  auto host_a = CreateHost(GetTopChromeWebUIProfile());
  MaybeKeepTopChromeWebUIProcessAlive(host_a.get());
  ASSERT_EQ(1, host_a->GetPendingReuseRefCountForTesting());

  // Destroying `MockRenderProcessHost` directly fires
  // `RenderProcessHostDestroyed()` without `RenderProcessExited()`.
  host_a.reset();

  auto host_b = CreateHost(GetTopChromeWebUIProfile());
  MaybeKeepTopChromeWebUIProcessAlive(host_b.get());
  EXPECT_EQ(1, host_b->GetPendingReuseRefCountForTesting());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest, SkipsIneligibleHosts) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  auto pinned_host = CreateHost(GetTopChromeWebUIProfile());
  MaybeKeepTopChromeWebUIProcessAlive(pinned_host.get());
  ASSERT_EQ(1, pinned_host->GetPendingReuseRefCountForTesting());

  // Uninitialized host (`!IsInitializedAndNotDead()`).
  auto uninitialized_host =
      CreateHost(GetTopChromeWebUIProfile(), /*is_for_top_chrome_webui=*/true,
                 /*initialize=*/false);
  MaybeKeepTopChromeWebUIProcessAlive(uninitialized_host.get());
  EXPECT_EQ(0, uninitialized_host->GetPendingReuseRefCountForTesting());

  // Host with `ShutdownRequested() == true`.
  auto shutting_down_host = CreateHost(GetTopChromeWebUIProfile());
  shutting_down_host->Shutdown(0);
  ASSERT_TRUE(shutting_down_host->ShutdownRequested());
  MaybeKeepTopChromeWebUIProcessAlive(shutting_down_host.get());
  EXPECT_EQ(0, shutting_down_host->GetPendingReuseRefCountForTesting());

  // Host with `AreRefCountsDisabled() == true`.
  auto disabled_refcounts_host = CreateHost(GetTopChromeWebUIProfile());
  disabled_refcounts_host->DisableRefCounts();
  ASSERT_TRUE(disabled_refcounts_host->AreRefCountsDisabled());
  MaybeKeepTopChromeWebUIProcessAlive(disabled_refcounts_host.get());
  EXPECT_EQ(0, disabled_refcounts_host->GetPendingReuseRefCountForTesting());

  // Host with `IsDeletingSoon() == true`.
  auto deleting_soon_host = CreateHost(GetTopChromeWebUIProfile());
  deleting_soon_host->Cleanup();
  ASSERT_TRUE(deleting_soon_host->IsDeletingSoon());
  MaybeKeepTopChromeWebUIProcessAlive(deleting_soon_host.get());
  EXPECT_EQ(0, deleting_soon_host->GetPendingReuseRefCountForTesting());

  // None of the ineligible attempts should have evicted `pinned_host`.
  EXPECT_EQ(1, pinned_host->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(0, pinned_host->decrement_count());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       ProcessLimitReachedPreventsPinningAndReleasesExistingPin) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  auto host = CreateHost(GetTopChromeWebUIProfile());

  MaybeKeepTopChromeWebUIProcessAlive(host.get());
  ASSERT_EQ(1, host->GetPendingReuseRefCountForTesting());

  // Setting the max renderer count to 1 while `host` is registered causes
  // `IsProcessLimitReached()` to return true, releasing the existing pin and
  // preventing re-pinning.
  content::RenderProcessHost::SetMaxRendererProcessCount(1);
  ASSERT_TRUE(content::RenderProcessHost::IsProcessLimitReached());
  MaybeKeepTopChromeWebUIProcessAlive(host.get());
  EXPECT_EQ(0, host->GetPendingReuseRefCountForTesting());
  EXPECT_EQ(1, host->decrement_count());

  // Lifting the limit allows the next commit to pin again.
  content::RenderProcessHost::SetMaxRendererProcessCount(0);
  ASSERT_FALSE(content::RenderProcessHost::IsProcessLimitReached());
  MaybeKeepTopChromeWebUIProcessAlive(host.get());
  EXPECT_EQ(1, host->GetPendingReuseRefCountForTesting());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       BrowserShutdownAndIsShuttingDownPreventPinning) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  auto host = CreateHost(GetTopChromeWebUIProfile());

  // `g_browser_process->IsShuttingDown()` (e.g. `BrowserProcessImpl::Unpin()`)
  // prevents pinning even while `HasShutdownStarted()` is false.
  TestingBrowserProcess::GetGlobal()->SetShuttingDown(true);
  ASSERT_FALSE(browser_shutdown::HasShutdownStarted());
  MaybeKeepTopChromeWebUIProcessAlive(host.get());
  EXPECT_EQ(0, host->GetPendingReuseRefCountForTesting());
  TestingBrowserProcess::GetGlobal()->SetShuttingDown(false);

  // `browser_shutdown::IsTryingToQuit()` prevents pinning.
  browser_shutdown::SetTryingToQuit(true);
  MaybeKeepTopChromeWebUIProcessAlive(host.get());
  EXPECT_EQ(0, host->GetPendingReuseRefCountForTesting());
  browser_shutdown::ResetShutdownGlobalsForTesting();
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       ProfileShutdownStartedPreventsPinning) {
  ScopedTopChromeWebUIProfileForTesting scoped_profile;
  auto host = CreateHost(GetTopChromeWebUIProfile());

  GetTopChromeWebUIProfile()->NotifyWillBeDestroyed();
  ASSERT_TRUE(GetTopChromeWebUIProfile()->ShutdownStarted());

  MaybeKeepTopChromeWebUIProcessAlive(host.get());
  EXPECT_EQ(0, host->GetPendingReuseRefCountForTesting());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       DisableRefCountsWhilePinnedSkipsDecrement) {
  std::optional<ScopedTopChromeWebUIProfileForTesting> scoped_profile(
      std::in_place);
  auto host_a = CreateHost(GetTopChromeWebUIProfile());
  MaybeKeepTopChromeWebUIProcessAlive(host_a.get());
  ASSERT_EQ(1, host_a->GetPendingReuseRefCountForTesting());

  host_a->DisableRefCounts();
  ASSERT_TRUE(host_a->AreRefCountsDisabled());

  // Releasing while refcounts are disabled must not call
  // `DecrementPendingReuseRefCount()`.
  ReleaseTopChromeWebUIProcessKeepAliveForTesting(host_a.get());
  EXPECT_EQ(0, host_a->decrement_count());
  host_a.reset();

  // First `DisableRefCounts()` call triggering `Cleanup()` (mirroring
  // `RenderProcessHostImpl`) must also skip `DecrementPendingReuseRefCount()`.
  auto host_b = CreateHost(GetTopChromeWebUIProfile());
  host_b->set_cleanup_on_disable(true);
  MaybeKeepTopChromeWebUIProcessAlive(host_b.get());
  ASSERT_EQ(1, host_b->GetPendingReuseRefCountForTesting());
  host_b->DisableRefCounts();
  ASSERT_TRUE(host_b->AreRefCountsDisabled());
  EXPECT_TRUE(host_b->IsDeletingSoon());
  EXPECT_EQ(0, host_b->decrement_count());

  // Destroying `TopChromeWebUIProfile` afterwards is a no-op for `host_b`.
  scoped_profile.reset();
  EXPECT_EQ(0, host_b->decrement_count());
}

TEST_F(TopChromeWebUIProcessKeepAliveTest,
       DestroyTopChromeWebUIProfileReleasesRefCountAndClearsStateFirst) {
  std::optional<ScopedTopChromeWebUIProfileForTesting> scoped_profile(
      std::in_place);
  auto host = CreateHost(GetTopChromeWebUIProfile());
  auto other_host = CreateHost(GetTopChromeWebUIProfile());
  host->set_cleanup_on_zero_refcount(true);
  other_host->set_cleanup_on_zero_refcount(true);
  MaybeKeepTopChromeWebUIProcessAlive(host.get());
  ASSERT_EQ(1, host->GetPendingReuseRefCountForTesting());
  ASSERT_EQ(0, host->decrement_count());

  bool saw_null_profile_during_release = false;
  host->set_on_decrement(base::BindLambdaForTesting([&]() {
    saw_null_profile_during_release = (GetTopChromeWebUIProfile() == nullptr);
    MaybeKeepTopChromeWebUIProcessAlive(other_host.get());
    other_host->Cleanup();
  }));

  // `DestroyTopChromeWebUIProfile()` clears the global pointer before running
  // teardown so re-entrant callbacks observe null and cannot re-pin, and
  // reverse-order member destruction decrements the refcount cleanly before
  // `BrowserContext::NotifyWillBeDestroyed()` disables refcounts.
  scoped_profile.reset();
  EXPECT_TRUE(saw_null_profile_during_release);
  EXPECT_EQ(1, host->decrement_count());
  EXPECT_EQ(0, host->GetPendingReuseRefCountForTesting());
  EXPECT_TRUE(host->IsDeletingSoon());
  EXPECT_EQ(0, other_host->GetPendingReuseRefCountForTesting());
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace webui
