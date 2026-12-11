// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"

#include <memory>
#include <string_view>

#include "base/check.h"
#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/top_chrome_webui_profile_impl.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/url_constants.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include <utility>

#include "base/callback_list.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/browser_process.h"                    // nogncheck
#include "chrome/browser/lifetime/browser_shutdown.h"          // nogncheck
#include "chrome/browser/lifetime/termination_notification.h"  // nogncheck
#include "content/public/browser/render_process_host_observer.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace webui {

namespace {

#if !BUILDFLAG(IS_ANDROID)
// Holds a pending-reuse reference on at most one active shared Top Chrome WebUI
// `RenderProcessHost` in `TopChromeWebUIProfile` so it survives zero-window
// states (such as the macOS Dock, Windows/Linux background mode and
// system-tray/Glic keep-alive, and ChromeOS zero-window states) until a
// replacement process is pinned, the renderer process limit triggers eviction,
// the renderer exits, application termination starts, or
// `TopChromeWebUIProfile` is destroyed.
//
// On desktop platforms, `browser_shutdown::OnShutdownStarting()` invokes
// `FastShutdownIfPossible(/*ignore_pending_reuse=*/false)` before
// `NotifyAppTerminating()`, so a zero-window pinned renderer skips fast
// shutdown (matching `NtpRendererKeepAlive`) and instead exits cleanly when
// `NotifyAppTerminating()` or `DestroyTopChromeWebUIProfile()` releases the
// pin.
//
// TODO(crbug.com/531575122): Release the pin on moderate+ memory pressure
// (`base::MemoryConsumer`) and when a shared Top Chrome WebUI becomes
// unresponsive before ramping.
// TODO(crbug.com/531575122): Add Task Manager labeling for a pinned renderer
// with no `WebContents` before ramping (currently `FallbackTaskProvider` shows
// an unlabeled "Renderer" row when no normal window is open).
class TopChromeWebUIProcessKeepAlive
    : public content::RenderProcessHostObserver {
 public:
  TopChromeWebUIProcessKeepAlive() = default;
  TopChromeWebUIProcessKeepAlive(const TopChromeWebUIProcessKeepAlive&) =
      delete;
  TopChromeWebUIProcessKeepAlive& operator=(
      const TopChromeWebUIProcessKeepAlive&) = delete;

  ~TopChromeWebUIProcessKeepAlive() override { Release(); }

  // Moves the single pending-reuse reference to `process`. Caller guarantees
  // `process` is an active, eligible shared Top Chrome WebUI host belonging to
  // `TopChromeWebUIProfile`, shutdown has not started, and the renderer process
  // limit has not been reached.
  void SetHost(content::RenderProcessHost* process) {
    CHECK(process);
    CHECK(process->IsForTopChromeWebUI());
    Profile* top_chrome_profile = GetTopChromeWebUIProfile();
    CHECK(top_chrome_profile);
    CHECK_EQ(process->GetBrowserContext(), top_chrome_profile);
    CHECK(!top_chrome_profile->ShutdownStarted());
    CHECK(!content::RenderProcessHost::IsProcessLimitReached());
    CHECK(process->IsInitializedAndNotDead());
    CHECK(!process->IsDeletingSoon());
    CHECK(!process->AreRefCountsDisabled());
    CHECK(!process->ShutdownRequested());
    CHECK(!browser_shutdown::HasShutdownStarted());
    CHECK(!browser_shutdown::IsTryingToQuit());
    CHECK(!g_browser_process || !g_browser_process->IsShuttingDown());

    if (kept_alive_process_ == process) {
      return;
    }
    // Pin and observe `process` before decrementing `old_host`, because
    // `DecrementPendingReuseRefCount()` may synchronously trigger
    // `old_host->Cleanup()` and observer/teardown callbacks that could re-enter
    // `SetHost()` or destroy `this`.
    content::RenderProcessHost* old_host =
        std::exchange(kept_alive_process_, process);
    observation_.Reset();
    process->IncrementPendingReuseRefCount();
    observation_.Observe(process);
    MaybeDecrementPendingReuseRefCount(old_host);
  }

  // Releases the pinned process if it matches `process`.
  void ReleaseIfMatches(content::RenderProcessHost* process) {
    if (process && process == kept_alive_process_) {
      Release();
    }
  }

  // Releases any currently pinned process.
  void Release() {
    observation_.Reset();
    MaybeDecrementPendingReuseRefCount(
        std::exchange(kept_alive_process_, nullptr));
  }

  // content::RenderProcessHostObserver:
  void RenderProcessExited(
      content::RenderProcessHost* host,
      const content::ChildProcessTerminationInfo& info) override {
    CHECK_EQ(kept_alive_process_, host);
    Release();
  }

  void RenderProcessHostDestroyed(content::RenderProcessHost* host) override {
    CHECK_EQ(kept_alive_process_, host);
    observation_.Reset();
    kept_alive_process_ = nullptr;
  }

 private:
  // Decrements `host`'s pending-reuse refcount if `host` is still alive and
  // accepting refcount changes.
  static void MaybeDecrementPendingReuseRefCount(
      content::RenderProcessHost* host) {
    if (host && !host->IsDeletingSoon() && !host->AreRefCountsDisabled()) {
      host->DecrementPendingReuseRefCount();
    }
  }

  // The single active `RenderProcessHost` with a held pending-reuse reference,
  // or nullptr if none is currently pinned.
  raw_ptr<content::RenderProcessHost> kept_alive_process_ = nullptr;

  // Observation tracking exit or destruction of `kept_alive_process_`.
  base::ScopedObservation<content::RenderProcessHost,
                          content::RenderProcessHostObserver>
      observation_{this};
};
#endif  // !BUILDFLAG(IS_ANDROID)

// Bundles `TopChromeWebUIProfileImpl` with its lazily created keep-alive helper
// so reverse-order member destruction structurally releases any held
// `RenderProcessHost` pending-reuse refcount before destroying the profile.
struct TopChromeWebUIProfileState {
  // The shared process-wide `TopChromeWebUIProfileImpl` instance.
  std::unique_ptr<TopChromeWebUIProfileImpl> profile;

#if !BUILDFLAG(IS_ANDROID)
  // Whether `browser_shutdown::NotifyAppTerminating()` has fired; tracked on
  // the state so termination signaled before the first pin still blocks later
  // commits from pinning.
  bool is_terminating = false;

  // Subscription registered at profile creation when
  // `features::kTopChromeWebUIKeepProcessAlive` is enabled so early
  // `NotifyAppTerminating()` signals are observed even before `keep_alive` is
  // lazily allocated.
  base::CallbackListSubscription app_terminating_subscription;

  // Lazily created on the first eligible
  // `MaybeKeepTopChromeWebUIProcessAlive()` call when
  // `features::kTopChromeWebUIKeepProcessAlive` is enabled.
  std::unique_ptr<TopChromeWebUIProcessKeepAlive> keep_alive;
#endif  // !BUILDFLAG(IS_ANDROID)
};

std::unique_ptr<TopChromeWebUIProfileState>& GetTopChromeWebUIProfileState() {
  static base::NoDestructor<std::unique_ptr<TopChromeWebUIProfileState>> state;
  return *state;
}

// Returns whether the Top Chrome WebUI at `url` has moved to this profile. The
// WebUIs here share renderer processes and WebUIDataSources across the windows
// of all profiles, so they must not depend on the profile of the WebUI. They
// get the user profile from webui::GetUserProfile() instead.
bool IsInTopChromeWebUIProfile(const GURL& url) {
  if (!url.SchemeIs(content::kChromeUIScheme)) {
    return false;
  }
  static constexpr auto kHosts = base::MakeFixedFlatSet<std::string_view>({
#if BUILDFLAG(IS_ANDROID)
      chrome::kChromeUITabStripNtbHost,
#else
      chrome::kChromeUIOmniboxPopupHost,
      chrome::kChromeUITabSearchHost,
      chrome::kChromeUIWebUIToolbarHost,
#endif  // BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
      chrome::kChromeUIDefaultBrowserModalHost,
#endif
  });
  return kHosts.contains(url.host());
}

}  // namespace

bool ShouldUseTopChromeWebUIProfile() {
  return base::FeatureList::IsEnabled(
             features::kTopChromeWebUISharedRenderer) &&
         !content::RenderProcessHost::run_renderer_in_process();
}

void CreateTopChromeWebUIProfile() {
  std::unique_ptr<TopChromeWebUIProfileState>& state =
      GetTopChromeWebUIProfileState();
  CHECK(!state);
  state = std::make_unique<TopChromeWebUIProfileState>();
  state->profile = std::make_unique<TopChromeWebUIProfileImpl>();
#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(features::kTopChromeWebUIKeepProcessAlive)) {
    TopChromeWebUIProfileState* raw_state = state.get();
    raw_state->app_terminating_subscription =
        browser_shutdown::AddAppTerminatingCallback(base::BindOnce(
            [](TopChromeWebUIProfileState* profile_state) {
              profile_state->is_terminating = true;
              if (profile_state->keep_alive) {
                profile_state->keep_alive->Release();
              }
            },
            base::Unretained(raw_state)));
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void DestroyTopChromeWebUIProfile() {
  // `std::unique_ptr::reset()` clears the global pointer before running
  // `~TopChromeWebUIProfileState()`, so re-entrant teardown callbacks see null.
  // Reverse-order member destruction releases `keep_alive` before destroying
  // `profile`, covering tests (`ScopedTopChromeWebUIProfileForTesting`) and any
  // teardown path bypassing `NotifyAppTerminating()`.
  GetTopChromeWebUIProfileState().reset();
}

Profile* GetTopChromeWebUIProfile() {
  std::unique_ptr<TopChromeWebUIProfileState>& state =
      GetTopChromeWebUIProfileState();
  return state ? state->profile.get() : nullptr;
}

Profile& GetProfileForTopChromeWebUIContents(Profile* user_profile,
                                             const GURL& url) {
  CHECK(user_profile);
  CHECK(!user_profile->IsTopChromeWebUIProfile());
  if (!ShouldUseTopChromeWebUIProfile() || !IsInTopChromeWebUIProfile(url)) {
    return *user_profile;
  }
  Profile* profile = GetTopChromeWebUIProfile();
  CHECK(profile);
  return *profile;
}

#if !BUILDFLAG(IS_ANDROID)
void MaybeKeepTopChromeWebUIProcessAlive(content::RenderProcessHost* process) {
  if (!base::FeatureList::IsEnabled(
          features::kTopChromeWebUIKeepProcessAlive)) {
    return;
  }
  std::unique_ptr<TopChromeWebUIProfileState>& state =
      GetTopChromeWebUIProfileState();
  if (!state || !state->profile || state->is_terminating || !process ||
      browser_shutdown::HasShutdownStarted() ||
      browser_shutdown::IsTryingToQuit() ||
      (g_browser_process && g_browser_process->IsShuttingDown()) ||
      state->profile->ShutdownStarted() || !process->IsForTopChromeWebUI() ||
      process->GetBrowserContext() != state->profile.get()) {
    return;
  }
  // `IsProcessLimitReached()` guards explicit `--renderer-process-limit` or OS
  // `RLIMIT_NPROC` caps at commit time.
  if (content::RenderProcessHost::IsProcessLimitReached()) {
    if (state->keep_alive) {
      state->keep_alive->Release();
    }
    return;
  }
  // Skip dead, shutting-down, or tearing-down hosts so we never keep a doomed
  // renderer alive or violate `IncrementPendingReuseRefCount()`'s shutdown
  // `CHECK`s.
  if (!process->IsInitializedAndNotDead() || process->IsDeletingSoon() ||
      process->AreRefCountsDisabled() || process->ShutdownRequested()) {
    return;
  }
  if (!state->keep_alive) {
    state->keep_alive = std::make_unique<TopChromeWebUIProcessKeepAlive>();
  }
  state->keep_alive->SetHost(process);
}

void ReleaseTopChromeWebUIProcessKeepAliveForTesting(
    content::RenderProcessHost* process) {
  std::unique_ptr<TopChromeWebUIProfileState>& state =
      GetTopChromeWebUIProfileState();
  if (state && state->keep_alive) {
    state->keep_alive->ReleaseIfMatches(process);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

ScopedTopChromeWebUIProfileForTesting::ScopedTopChromeWebUIProfileForTesting() {
  CreateTopChromeWebUIProfile();
}

ScopedTopChromeWebUIProfileForTesting::
    ~ScopedTopChromeWebUIProfileForTesting() {
  DestroyTopChromeWebUIProfile();
}

}  // namespace webui
