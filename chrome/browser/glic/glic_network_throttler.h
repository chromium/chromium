// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GLIC_NETWORK_THROTTLER_H_
#define CHROME_BROWSER_GLIC_GLIC_NETWORK_THROTTLER_H_

#include <memory>
#include <optional>
#include <string_view>

#include "base/values.h"

namespace content {
class BrowserContext;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace glic {

// Applies DevTools Network.emulateNetworkConditions to Glic WebUI, overlay,
// guest, warming-pool, and worker targets when --glic-throttle-network is set,
// yielding while external DevTools is attached.
class GlicNetworkThrottler {
 public:
  static std::unique_ptr<GlicNetworkThrottler> MaybeCreateFromCommandLine();

  // Parses a comma-separated network throttling specification into a CDP
  // `Network.emulateNetworkConditions` parameter dictionary.
  //
  // Tokens are evaluated left-to-right (an empty spec defaults to "3g"):
  //   - Presets matching DevTools' NetworkManager.ts conditions (with legacy
  //     aliases in parentheses):
  //       "3g" ("slow-3g")      : 400 ms latency, 400 kbps down/up
  //       "slow-4g" ("fast-3g") : 150 ms latency, 1.44 Mbps down, 675 kbps up
  //       "fast-4g" ("4g")      : 60 ms latency, 8.1 Mbps down, 1.35 Mbps up
  //       "offline"             : offline mode (0 B/s down/up)
  //   - Key=value overrides (applied on top of any preceding preset):
  //       "offline=0|1|false|true"
  //       "latency=<ms>"        (>= 0)
  //       "download=<kbps>"     (>= 1, 0 to block transfer, or -1 unlimited)
  //       "upload=<kbps>"       (>= 1, 0 to block transfer, or -1 unlimited)
  // Returns std::nullopt if the spec is malformed or leaves all throttling
  // conditions inactive.
  static std::optional<base::DictValue> ParseSpec(std::string_view raw_spec);

  static void MaybeAttach(content::WebContents* web_contents);
  static void MaybeDetach(content::BrowserContext* browser_context);
  static bool IsDebuggerAttached(content::RenderFrameHost* rfh);
  static bool IsDebuggerAttached(content::WebContents* web_contents);
  virtual ~GlicNetworkThrottler() = default;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_GLIC_NETWORK_THROTTLER_H_
