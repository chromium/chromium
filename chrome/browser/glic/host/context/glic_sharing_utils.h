// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_SHARING_UTILS_H_
#define CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_SHARING_UTILS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom-forward.h"
#include "url/gurl.h"
#include "url/origin.h"

class BrowserCollection;
class BrowserWindowInterface;
class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace glic {

// Minimum number of `<meta>` tags per frame required when extracting page
// context so eligibility-relevant `<meta>` tags are not truncated by earlier
// `<head>` tags before post-extraction `PageContextEligibility` evaluation.
inline constexpr uint32_t kMinGlicSharingEligibilityMetaTags = 256u;

// Returns true if `url` is a Context Hub topic page eligible for Glic.
bool IsContextHubTopicUrl(const GURL& url);

// True if the immutable attributes of `browser` are valid for Glic focus.
// or pinning. Invalid browsers are never observed.
bool IsBrowserValidForSharingInProfile(
    BrowserWindowInterface* browser_interface,
    Profile* profile);
bool IsTabValidForPinningInProfile(tabs::TabInterface* tab, Profile* profile);

// Returns whether binding a tab to a Glic instance should automatically pin
// that tab based on default tab context feature flags and user preferences.
bool ShouldPinOnBind(Profile* profile);

// Returns true if `web_contents` can be shared, given its current state.
// This becomes invalid when the committed URL changes.
// Sharing may still fail for other reasons.
bool IsTabValidForSharing(content::WebContents* web_contents);
bool IsTabValidForSharing(tabs::TabInterface* tab);

// Returns true if `url` matches any trimmed non-empty substring in
// `extensions_features::kGlicTabSharingDisableContextSharingListParam`.
// Must be called on the UI thread.
bool IsUrlBlockedByDisableContextSharingList(const GURL& url);

// Unwraps `filesystem:` and `blob:` URLs to their embedded origin/inner URL
// when valid, returning `url` unchanged otherwise.
GURL UnwrapEmbeddedOriginUrl(const GURL& url);

// Collects `optimization_guide::FrameUrl` entries across all live frames in
// `web_contents`'s primary page (recording both committed URL and opaque-origin
// precursor when distinct) and any frames reported in `apc_metadata`, with
// trailing host dots stripped.
std::vector<optimization_guide::FrameUrl> CollectFrameUrlsForPageEligibility(
    content::WebContents* web_contents,
    const blink::mojom::PageMetadata* apc_metadata);

// Returns true if `url` is not blocked by `disable_context_sharing_list`.
// Must be called on the UI thread.
bool IsUrlEligibleForGlicContextSharing(const GURL& url);

// Returns true if `tab` is eligible to be surfaced in
// `chrome://glic-tab-picker/` and `glicPrivate.tabSharing`
// (`IsTabValidForSharing`, main-frame and live-subframe URL eligibility, and
// `PageContextEligibilityHelper` not reporting `kNotEligible`; transiently
// `kUnknown` tabs such as discarded or mid-navigation tabs remain visible on
// surfacing paths while extraction requires `kEligible`).
bool IsTabEligibleForGlicContextSharing(tabs::TabInterface* tab);

// Evaluates post-extraction eligibility across `main_frame_url`, all frames in
// `page_metadata` (`disable_context_sharing_list` and fail-closed null metadata
// checks), and `optimization_guide::IsPageContextEligibleWithAccount` when
// `eligibility_api` is non-null.
bool IsExtractedPageContextEligibleForGlicSharing(
    const GURL& main_frame_url,
    std::string_view primary_account_email,
    const blink::mojom::PageMetadata* page_metadata,
    const optimization_guide::PageContextEligibility* eligibility_api);

// Returns true if screenshot capture for `web_contents` is blocked by
// enterprise screenshot protection or Data Controls policies.
bool IsScreenshotBlockedByEnterprisePolicy(content::WebContents* web_contents);

// Constructs an `AdditionalContext` containing a single image `ContextData`
// part. Shared by context-menu image sharing and web drag-and-drop so both
// populate `AdditionalContext` consistently.
mojom::AdditionalContextPtr CreateImageAdditionalContext(
    mojom::AdditionalContextSource source,
    base::span<const uint8_t> image_data,
    std::string_view mime_type,
    tabs::TabHandle tab_handle,
    const GURL& src_url,
    std::optional<GURL> frame_url = std::nullopt,
    std::optional<url::Origin> frame_origin = std::nullopt,
    std::optional<std::string> filename = std::nullopt);

// Returns the most recently active tab from the given list of tabs.
// The list of tabs must not be empty.
tabs::TabInterface* GetMostRecentlyActiveTab(
    const std::vector<raw_ptr<tabs::TabInterface>>& tabs);

// Returns an empty pin event.
GlicPinEvent GetEmptyPinEvent();

// Returns an empty pinned tab usage.
GlicPinnedTabUsage GetEmptyPinnedTabUsage();

// Returns an empty unpin event.
GlicUnpinEvent GetEmptyUnpinEvent();

// Shared util for monitoring changes to "active tab" for a given profile.
class GlicActiveTabForProfileTracker : public BrowserCollectionObserver,
                                       public TabListInterfaceObserver {
 public:
  explicit GlicActiveTabForProfileTracker(Profile* profile);
  ~GlicActiveTabForProfileTracker() override;
  GlicActiveTabForProfileTracker(const GlicActiveTabForProfileTracker&) =
      delete;
  GlicActiveTabForProfileTracker& operator=(
      const GlicActiveTabForProfileTracker&) = delete;

  // Subscribe to changes to active tab. Returns null when there is no active
  // browser or when the active browser is not for the same profile.
  base::CallbackListSubscription AddActiveTabChangedCallback(
      base::RepeatingCallback<void(tabs::TabInterface* tab)> callback);

  // Get the last notified active tab.
  tabs::TabInterface* GetActiveTab() const;

 private:
  // BrowserCollectionObserver.
  void OnBrowserActivated(BrowserWindowInterface* browser) override;
  void OnBrowserDeactivated(BrowserWindowInterface* browser) override;

  // TabListInterfaceObserver.
  void OnActiveTabChanged(TabListInterface& tab_list,
                          tabs::TabInterface* tab) override;
  void OnTabListDestroyed(TabListInterface& tab_list) override;

  // Pulls the active tab and notifies if changed.
  void UpdateActiveTab();

  // Notifies subscribers when active tab has changed.
  void NotifyActiveTabChanged(tabs::TabInterface* active_tab);

  // Updates the active tab observation for the given browser.
  void UpdateActiveTabSubscription(BrowserWindowInterface* browser);

  // True if the browser is active and for the same profile.
  bool IsBrowserActiveForProfile(BrowserWindowInterface* browser);

  // The last tab we notified (used for de-duping).
  base::WeakPtr<tabs::TabInterface> last_notified_tab_;

  // Subscription list to notify of active tab changes.
  base::RepeatingCallbackList<void(tabs::TabInterface* tab)>
      active_tab_changed_callback_list_;

  // Observation for listening to browser-specific active tab changes.
  base::ScopedObservation<TabListInterface, TabListInterfaceObserver>
      tab_list_observation_{this};

  base::ScopedObservation<BrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};

  raw_ptr<Profile> profile_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_SHARING_UTILS_H_
