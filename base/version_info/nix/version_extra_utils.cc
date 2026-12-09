// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/version_info/nix/version_extra_utils.h"

#include <string>
#include <string_view>

#include "base/containers/fixed_flat_map.h"
#include "base/environment.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "build/branding_buildflags.h"

namespace version_info::nix {

version_info::Channel GetChannel(base::Environment& env) {
  std::string env_str = env.GetVar(kChromeVersionExtra).value_or(std::string());

  static constexpr auto kEnvToChannel =
      base::MakeFixedFlatMap<std::string_view, version_info::Channel>(
          {{"beta", version_info::Channel::BETA},
           {"canary", version_info::Channel::CANARY},
           {"extended", version_info::Channel::STABLE},
           {"stable", version_info::Channel::STABLE},
           {"unstable", version_info::Channel::DEV}});
  if (auto it = kEnvToChannel.find(env_str); it != kEnvToChannel.end()) {
    return it->second;
  }

  return version_info::Channel::UNKNOWN;
}

bool IsExtendedStable(base::Environment& env) {
  return env.GetVar(kChromeVersionExtra) == "extended";
}

// The returned app ID is registered with xdg-desktop-portal (via both
// org.freedesktop.host.portal.Registry and the transient systemd scope unit),
// and org.freedesktop.portal.Secret keys Chrome's OSCrypt v12 secret by this
// app ID. Do not change these values without a migration plan, or existing v12
// encrypted data will become undecryptable.
std::string GetAppName(base::Environment& env) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  static constexpr std::string_view kAppName = "com.google.Chrome";
#else
  static constexpr std::string_view kAppName = "org.chromium.Chromium";
#endif

  std::string_view suffix;
  switch (GetChannel(env)) {
    case version_info::Channel::BETA:
      suffix = ".beta";
      break;
    case version_info::Channel::DEV:
      suffix = ".unstable";
      break;
    case version_info::Channel::CANARY:
      suffix = ".canary";
      break;
    case version_info::Channel::UNKNOWN:
    case version_info::Channel::STABLE:
      break;
  }
  return base::StrCat({kAppName, suffix});
}

std::string GetSessionNamePrefix(base::Environment& env) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  static constexpr std::string_view kSessionNamePrefix = "chrome";
#else
  static constexpr std::string_view kSessionNamePrefix = "chromium";
#endif

  std::string_view suffix;
  switch (GetChannel(env)) {
    case version_info::Channel::BETA:
      suffix = "_beta";
      break;
    case version_info::Channel::DEV:
      suffix = "_unstable";
      break;
    case version_info::Channel::CANARY:
      suffix = "_canary";
      break;
    case version_info::Channel::UNKNOWN:
    case version_info::Channel::STABLE:
      break;
  }
  return base::StrCat({kSessionNamePrefix, suffix});
}

std::string GetDesktopName(base::Environment& env) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Google Chrome packaged as a snap is a special case: the application name
  // is always "google-chrome", regardless of the channel (channels are built
  // in to snapd, switching between them or doing parallel installs does not
  // require distinct application names).
  if (env.GetVar("SNAP_NAME") == "google-chrome") {
    return "google-chrome.desktop";
  }
  switch (GetChannel(env)) {
    case version_info::Channel::CANARY:
      return "google-chrome-canary.desktop";
    case version_info::Channel::DEV:
      return "google-chrome-unstable.desktop";
    case version_info::Channel::BETA:
      return "google-chrome-beta.desktop";
    case version_info::Channel::UNKNOWN:
    case version_info::Channel::STABLE:
      // Extended stable is not differentiated from regular stable.
      return "google-chrome.desktop";
  }
  NOTREACHED();
#else  // BUILDFLAG(CHROMIUM_BRANDING)
  // Allow $CHROME_DESKTOP to override the built-in value, so that development
  // versions can set themselves as the default without interfering with
  // non-official, packaged versions using the built-in value.
  std::string name = env.GetVar("CHROME_DESKTOP").value_or(std::string());
  if (!name.empty()) {
    return name;
  }
  return "chromium-browser.desktop";
#endif
}

}  // namespace version_info::nix
