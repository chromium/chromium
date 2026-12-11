// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_TOP_CHROME_TOP_CHROME_WEBUI_PROFILE_H_
#define CHROME_BROWSER_UI_WEBUI_TOP_CHROME_TOP_CHROME_WEBUI_PROFILE_H_

#include "build/build_config.h"

class GURL;
class Profile;

#if !BUILDFLAG(IS_ANDROID)
namespace content {
class RenderProcessHost;
}  // namespace content
#endif  // !BUILDFLAG(IS_ANDROID)

// The process-wide profile that hosts the Top Chrome WebUIs of the windows of
// all profiles if ShouldUseTopChromeWebUIProfile(). It is not managed by
// ProfileManager. See TopChromeWebUIProfileImpl.
namespace webui {

// Returns whether the Top Chrome WebUIs in the list of
// GetProfileForTopChromeWebUIContents() are created in the profile:
// features::kTopChromeWebUISharedRenderer is enabled, and renderers don't run
// in the browser process (--single-process), where the only renderer process
// can't host the WebUIs of another BrowserContext.
bool ShouldUseTopChromeWebUIProfile();

// Creates the profile. Called once at startup, before any Top Chrome WebUI is
// created and before the initial user profile is created.
void CreateTopChromeWebUIProfile();

// Destroys the profile. Called after the user profiles are destroyed, since
// their services may own WebContents created in this profile. Does nothing if
// the profile was not created.
void DestroyTopChromeWebUIProfile();

// Returns the profile, or null if it has not been created or has been
// destroyed.
Profile* GetTopChromeWebUIProfile();

// Returns the profile to create the WebContents of the Top Chrome WebUI at
// `url` in for a window of `user_profile`: this profile if
// ShouldUseTopChromeWebUIProfile() and the WebUI has moved to this profile, or
// `user_profile` otherwise.
Profile& GetProfileForTopChromeWebUIContents(Profile* user_profile,
                                             const GURL& url);

#if !BUILDFLAG(IS_ANDROID)
// Keeps at most one active shared Top Chrome WebUI `RenderProcessHost` alive
// across zero-window states (such as the macOS Dock, Windows/Linux background
// mode and system-tray/Glic keep-alive, and ChromeOS zero-window states) when
// `features::kTopChromeWebUIKeepProcessAlive` is enabled. If a different
// process was previously pinned, `process` is pinned before releasing the old
// pending-reuse reference. The pinned non-owning pointer is observed and
// released when `process` exits, when application termination starts, when
// `DestroyTopChromeWebUIProfile()` runs, or when a subsequent
// `MaybeKeepTopChromeWebUIProcessAlive()` call observes that
// `RenderProcessHost::IsProcessLimitReached()` is true (the process limit is
// checked on `MaybeKeepTopChromeWebUIProcessAlive()` calls rather than observed
// asynchronously as other renderers spawn). Does nothing if `process` is null,
// does not belong to `TopChromeWebUIProfile`, is not a shared Top Chrome WebUI
// process (`IsForTopChromeWebUI()`), browser or profile shutdown has started,
// or `process` is dead, shutting down, or has refcounts disabled.
void MaybeKeepTopChromeWebUIProcessAlive(content::RenderProcessHost* process);

// Releases the zero-window keep-alive pending-reuse reference in tests if
// `process` is the currently pinned `RenderProcessHost`. Does nothing if
// `process` is null or does not match the pinned host.
void ReleaseTopChromeWebUIProcessKeepAliveForTesting(
    content::RenderProcessHost* process);
#endif  // !BUILDFLAG(IS_ANDROID)

// Creates the profile for the lifetime of this object.
class ScopedTopChromeWebUIProfileForTesting {
 public:
  ScopedTopChromeWebUIProfileForTesting();
  ScopedTopChromeWebUIProfileForTesting(
      const ScopedTopChromeWebUIProfileForTesting&) = delete;
  ScopedTopChromeWebUIProfileForTesting& operator=(
      const ScopedTopChromeWebUIProfileForTesting&) = delete;
  ~ScopedTopChromeWebUIProfileForTesting();
};

}  // namespace webui

#endif  // CHROME_BROWSER_UI_WEBUI_TOP_CHROME_TOP_CHROME_WEBUI_PROFILE_H_
