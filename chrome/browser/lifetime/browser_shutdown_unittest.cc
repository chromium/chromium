// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/browser_shutdown.h"

#include <utility>

#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "build/build_config.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/test/test_cookie_manager.h"
#include "services/network/test/test_network_context.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace browser_shutdown {
namespace {

class FlushCountingCookieManager : public network::TestCookieManager {
 public:
  explicit FlushCountingCookieManager(base::OnceClosure on_flush)
      : on_flush_(std::move(on_flush)) {}

  void FlushCookieStore(FlushCookieStoreCallback callback) override {
    ++flush_count_;
    if (callback) {
      std::move(callback).Run();
    }
    if (on_flush_) {
      std::move(on_flush_).Run();
    }
  }

  int flush_count() const { return flush_count_; }

 private:
  int flush_count_ = 0;
  base::OnceClosure on_flush_;
};

class CookieManagerTestNetworkContext : public network::TestNetworkContext {
 public:
  explicit CookieManagerTestNetworkContext(
      network::mojom::CookieManager* cookie_manager)
      : cookie_manager_receiver_(cookie_manager) {}

  void GetCookieManager(
      mojo::PendingReceiver<network::mojom::CookieManager> receiver) override {
    cookie_manager_receiver_.Bind(std::move(receiver));
  }

 private:
  mojo::Receiver<network::mojom::CookieManager> cookie_manager_receiver_;
};

TEST(BrowserShutdownTest, OnShutdownStartingFlushesLoadedStoragePartitions) {
  content::BrowserTaskEnvironment task_environment;
  ResetShutdownGlobalsForTesting();
  absl::Cleanup cleanup = [] { ResetShutdownGlobalsForTesting(); };

  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());
  TestingProfile* profile = profile_manager.CreateTestingProfile("user");
  ASSERT_NE(profile, nullptr);

  content::StoragePartition* default_partition =
      profile->GetDefaultStoragePartition();
  ASSERT_NE(default_partition, nullptr);

  base::RunLoop flush_loop;
  FlushCountingCookieManager cookie_manager(flush_loop.QuitClosure());
  CookieManagerTestNetworkContext network_context(&cookie_manager);
  mojo::Receiver<network::mojom::NetworkContext> network_context_receiver(
      &network_context);
  default_partition->SetNetworkContextForTesting(
      network_context_receiver.BindNewPipeAndPassRemote());

  OnShutdownStarting(ShutdownType::kEndSession);
  EXPECT_TRUE(HasShutdownStarted());
  flush_loop.Run();
  EXPECT_EQ(cookie_manager.flush_count(), 1);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
TEST(BrowserShutdownTest, PendingRestartReasonCommitAbortAndSessionEnd) {
  base::test::ScopedFeatureList feature_list(
      features::kRecordStartupRestartReason);
  content::BrowserTaskEnvironment task_environment;
  ResetShutdownGlobalsForTesting();
  absl::Cleanup cleanup = [] { ResetShutdownGlobalsForTesting(); };

  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_NE(local_state, nullptr);
  ASSERT_NE(local_state->FindPreference(prefs::kPendingRestartReason), nullptr);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));

  // Setting a pending reason keeps it in memory until shutdown commits to
  // restarting.
  SetPendingRestartReason(chrome::RestartReason::kMenuRelaunch);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));

  // Entering a quit sequence preserves the pending reason and committing to
  // restart persists it to Local State.
  SetTryingToQuit(true);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, true);
  EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kRestartLastSession);
  EXPECT_TRUE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  EXPECT_EQ(local_state->GetInteger(prefs::kPendingRestartReason),
            static_cast<int>(chrome::RestartReason::kMenuRelaunch));

  // Aborting a quit clears the pending reason so a subsequent untagged restart
  // clears the pref instead of persisting the aborted tag.
  SetPendingRestartReason(chrome::RestartReason::kScheduledNow);
  SetTryingToQuit(false);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, true);
  EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kRestartLastSession);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));

  // An early non-browser `kNoRestart` exit (`ShutdownType::kNotValid`) clears
  // in-memory state while preserving an existing persisted pref.
  local_state->SetInteger(
      prefs::kPendingRestartReason,
      static_cast<int>(chrome::RestartReason::kMenuRelaunch));
  SetPendingRestartReason(chrome::RestartReason::kScheduledNow);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, false);
  EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kNoRestart);
  EXPECT_TRUE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  EXPECT_EQ(local_state->GetInteger(prefs::kPendingRestartReason),
            static_cast<int>(chrome::RestartReason::kMenuRelaunch));

  // An untagged restart (no in-memory pending reason after the `kNoRestart`
  // call above) clears any pre-existing stale pref in Local State.
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, true);
  EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kRestartLastSession);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));

  // A normal non-restart browser exit (`kWindowClose`, `kBrowserExit`, or
  // `kSilentExit`) clears any pre-existing stale pref so it does not leak
  // across normal sessions.
  for (ShutdownType exit_type :
       {ShutdownType::kWindowClose, ShutdownType::kBrowserExit,
        ShutdownType::kSilentExit}) {
    local_state->SetInteger(
        prefs::kPendingRestartReason,
        static_cast<int>(chrome::RestartReason::kMenuRelaunch));
    SetPendingRestartReason(chrome::RestartReason::kScheduledNow);
    local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, false);
    auto reset_type = SetShutdownTypeForTesting(exit_type);
    EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kNoRestart);
    EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  }

  // Clearing before `RecordShutdownInfoPrefs()` (as `SessionEnding()` does)
  // suppresses an armed restart and clears any stale pref even when
  // `g_shutdown_type` was already set to `kWindowClose`.
  local_state->SetInteger(
      prefs::kPendingRestartReason,
      static_cast<int>(chrome::RestartReason::kMenuRelaunch));
  SetPendingRestartReason(chrome::RestartReason::kScheduledNow);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, true);
  {
    auto reset_type = SetShutdownTypeForTesting(ShutdownType::kWindowClose);
    ClearPendingRestartReason();
    EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kRestartLastSession);
    EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  }

  // `ShutdownType::kEndSession` suppresses persistence of an armed restart and
  // clears any stale pref directly in `RecordShutdownInfoPrefs()`.
  local_state->SetInteger(
      prefs::kPendingRestartReason,
      static_cast<int>(chrome::RestartReason::kMenuRelaunch));
  SetPendingRestartReason(chrome::RestartReason::kScheduledNow);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, true);
  {
    auto reset_type = SetShutdownTypeForTesting(ShutdownType::kEndSession);
    EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kRestartLastSession);
    EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
  }
}

TEST(BrowserShutdownTest, PendingRestartReasonDisabledClearsStalePref) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kRecordStartupRestartReason);

  content::BrowserTaskEnvironment task_environment;
  ResetShutdownGlobalsForTesting();
  absl::Cleanup cleanup = [] { ResetShutdownGlobalsForTesting(); };

  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_NE(local_state, nullptr);
  ASSERT_NE(local_state->FindPreference(prefs::kPendingRestartReason), nullptr);
  local_state->SetInteger(
      prefs::kPendingRestartReason,
      static_cast<int>(chrome::RestartReason::kScheduledNow));

  SetPendingRestartReason(chrome::RestartReason::kMenuRelaunch);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, true);
  EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kRestartLastSession);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
}

TEST(BrowserShutdownTest,
     AbortedBackgroundRestartDoesNotLeakIntoSubsequentForegroundRestart) {
  content::BrowserTaskEnvironment task_environment;
  ResetShutdownGlobalsForTesting();
  absl::Cleanup cleanup = [] { ResetShutdownGlobalsForTesting(); };

  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_NE(local_state, nullptr);

  local_state->SetBoolean(prefs::kWasRestarted, true);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, true);
  local_state->SetBoolean(prefs::kRestartInBackgroundOnShutdown, true);

  // Aborting a background restart must clear `kRestartInBackgroundOnShutdown`
  // so a later foreground restart is not upgraded to a background relaunch.
  SetTryingToQuit(false);

  // A subsequent foreground restart commits as `kRestartLastSession`.
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, true);
  EXPECT_EQ(RecordShutdownInfoPrefs(), RestartMode::kRestartLastSession);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

}  // namespace
}  // namespace browser_shutdown
