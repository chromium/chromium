// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GUEST_UTIL_H_
#define CHROME_BROWSER_GLIC_HOST_GUEST_UTIL_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/storage_partition_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom-forward.h"
#include "ui/base/device_form_factor.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace base {
class TickClock;
}

namespace content {
class BrowserContext;
class RenderFrameHost;
class RenderProcessHost;
class WebContents;
class ClipboardEndpoint;
}  // namespace content

namespace ui {
struct ClipboardMetadata;
}  // namespace ui

class PrefService;
class Profile;

namespace tabs {
class TabInterface;
}

namespace glic {
class Host;
class GlicWebContentsManager;
class GlicGuestContentsManager;

// Prepares a WebContents to host the Glic guest client by configuring
// preferences, draggable regions, process markers, and attaching
// GlicGuestObserver.
void PrepareGlicGuestWebContents(content::WebContents& guest_contents,
                                 GlicWebContentsManager& contents_manager);

void SetHostForGuest(content::WebContents& guest_contents, Host* host);
GlicWebContentsManager* GetContentsManagerForWebContents(
    content::WebContents* web_contents);
GlicGuestContentsManager* GetGuestContentsManagerForWebContents(
    content::WebContents* web_contents);

// Returns the URL/origin from where the guest web client will be loaded from.
GURL GetGuestURL(content::BrowserContext* browser_context);
url::Origin GetGuestOrigin(content::BrowserContext* browser_context);

// Appends or replaces the stored guest URL query parameters for
// `browser_context` on `url`.
GURL ApplyGuestUrlQueryParams(content::BrowserContext* browser_context,
                              GURL url);

// Sets or removes (when `value` is nullopt) a query parameter to append to
// future Glic/GEiC guest URL loads for `browser_context`.
void SetGuestUrlQueryParam(content::BrowserContext* browser_context,
                           std::string_view key,
                           std::optional<std::string_view> value);

// Parses `query_params` as a URL query string and replaces the stored guest URL
// query parameters for `browser_context`.
void SetGuestUrlQueryParamsFromString(content::BrowserContext* browser_context,
                                      std::string_view query_params);
std::string GetGlicAllowedOrigins();
bool IsOriginAllowedGlicApi(const url::Origin& origin,
                            content::BrowserContext* browser_context);
// Returns true if `origin` is the HTTPS Workforce Identity (BYOID) Auth Portal
// origin paired with `browser_context`'s guest URL.
bool IsPairedWorkforceAuthOrigin(const url::Origin& origin,
                                 content::BrowserContext* browser_context);
bool IsGuestOriginAllowed(const url::Origin& origin,
                          content::BrowserContext* browser_context);
bool IsAdminBlockedUrl(const GURL& url);
bool IsFrameAllowedGlicApi(content::RenderFrameHost& frame_host);

// Returns true if `origin` is a Gemini Web origin (including corp and staging).
bool IsGeminiOrigin(const url::Origin& origin);

// Returns the maximum time to wait for the guest web client to load before
// timing out.
base::TimeDelta GetMaxLoadingTime();

// Returns the StoragePartitionConfig for the legacy Glic webview storage
// partition (used for localStorage migration).
content::StoragePartitionConfig GetGlicStoragePartitionConfig(
    content::BrowserContext* browser_context);

// Resolves the active guest URL preset for `profile` (reading the selected
// preset from `profile`'s prefs and the saved URL string from local state).
// Returns the preset URL when a non-default preset is selected and configured
// with a valid HTTP(S) URL; otherwise returns `std::nullopt`.
std::optional<GURL> ResolveGuestUrlPreset(Profile* profile,
                                          bool log_warning = false);

// Returns an updated guest URL that includes a language parameter (`hl`).
// Preserves an existing `hl` parameter on `guest_url` (e.g. from a guest URL
// override); otherwise appends `prefs::kGlicUiLocaleOverride` from local state
// when non-empty, or Chrome's application locale.
GURL GetLocalizedGuestURL(const GURL& guest_url);

// Returns true if `web_contents` is the Glic guest WebContents.
bool IsGlicGuest(const content::WebContents* web_contents);

// Handles off-PWC window creation requested by a Glic guest (e.g. from
// window.open or target=_blank links). Opens the URL in a new tab or popup as
// a renderer-initiated navigation attributed to `initiator_origin` (and
// `opener` when matching `opener->GetLastCommittedOrigin()`), requiring
// `user_gesture`. Callers are responsible for verifying and consuming
// browser-side user activation (as `PrivilegedWebContents` does on both the
// `CanCreateWindow` and `OpenURLFromTab` paths). Returns true if handled.
bool MaybeHandleGlicWindowCreation(
    content::RenderFrameHost* opener,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    const url::Origin& initiator_origin);

// Returns true if `web_contents` contains the Glic overlay WebUI.
bool IsGlicOverlay(const content::WebContents* web_contents);

// Returns true if `web_contents` is any Glic WebContents (guest or overlay).
bool IsAnyGlicWebContents(const content::WebContents* web_contents);

// Binds WebClientHandler for guest frame.
void BindGlicWebClientHandler(
    content::RenderFrameHost* rfh,
    mojo::PendingReceiver<glic::mojom::WebClientHandler> receiver);
// Returns true if `process_host` is marked as a Glic process.
bool IsProcessHostForGlic(content::RenderProcessHost* process_host);

// Returns true if the media request ID belongs to any Glic instance.
bool IsMediaRequestFromGlic(content::BrowserContext* browser_context,
                            const std::string& request_id);

// Identifies Glic processes.
void MarkProcessAsGlic(content::RenderProcessHost* rph);

// Instantiates Glic overlay metadata on a WebContents.
void CreateGlicOverlayData(content::WebContents* overlay_contents);

// Returns Glic form factor mapping for the given device form factor.
mojom::FormFactor GetGlicFormFactor(ui::DeviceFormFactor form_factor);

// Returns the Glic Platform.
mojom::Platform GetGlicPlatform();

// Returns the active onboarding arm for the profile, or std::nullopt if the
// user has already completed onboarding or if `profile` is null.
std::optional<std::string> GetOnboardingArm(Profile* profile);

// Server-side rendering (SSR) loading behavior for a profile's current consent
// state and provider.
enum class SsrMode {
  // SSR is disabled for this profile's current state; keep showing Chrome's
  // loading overlay / placeholder until the web client connects, and omit SSR
  // onboarding headers.
  kDisabled,
  // SSR is enabled, and Chrome keeps its loading overlay / placeholder visible
  // until the guest main page finishes its `window.onload` event.
  kShowLoaderUntilMainPageOnload,
  // SSR is enabled, and Chrome skips its loading overlay / placeholder
  // immediately rather than waiting for `window.onload`.
  kDisableLoaderImmediately,
};

// Returns the active SSR mode for `profile`, selecting between consented
// input-area SSR (`GlicProviderSpec::SupportsSsr()`) and unconsented FRE SSR
// (`GlicProviderSpec::SupportsFreSsr()`) based on
// `GlicEnabling::HasConsentedForProfile()`.
SsrMode GetSsrMode(Profile* profile);

// Returns true if Chrome's loading overlay / native loading placeholder should
// be suppressed for `profile` given whether the guest main page has completed
// its `window.onload` event.
bool ShouldDisableLoadingOverlayForSsr(Profile* profile,
                                       bool guest_main_page_loaded);

// Populates the WebClientInitialState fields that do not depend on the
// page handler.
void PopulateGlobalClientInitialState(mojom::WebClientInitialState* state,
                                      Profile* profile);

// Returns the Glic zoom factor calculated from the zoom level pref.
double GetZoomFactor(PrefService* pref_service);

// Stages `is_eligible` to be bound to the next clipboard sequence number
// produced by an upcoming copy, or clears any pending staged eligibility when
// `is_eligible` is `std::nullopt`. When `clear_at_end_of_task` is true, any
// unconsumed pending state is automatically cleared at the end of the current
// task turn if no clipboard write occurred; otherwise unconsumed pending state
// expires after a bounded timeout so abandoned writes never stay armed
// indefinitely.
void StageClipboardCopyEligibility(std::optional<bool> is_eligible,
                                   bool clear_at_end_of_task = false);

// Returns true if copy eligibility is currently staged awaiting a clipboard
// write.
bool HasPendingClipboardCopyEligibilityForTesting();

// Called before the OS clipboard writes the sequence number. Checks and stashes
// the eligibility for the upcoming copy event.
void OnBeforeClipboardCopy(const content::ClipboardEndpoint& source);

// Captures copy-time Glic page-context eligibility for `source` before
// asynchronous copy policy checks run and wraps `callback` so the captured
// eligibility is staged only when the copy is allowed (or replaced with an
// enterprise warning string).
content::ContentBrowserClient::IsClipboardCopyAllowedCallback
WrapClipboardCopyAllowedCallback(
    const content::ClipboardEndpoint& source,
    const content::ClipboardPasteData& data,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback);

// Applies the pending copy eligibility to the given sequence number.
// This is used in browser tests where we don't actually trigger an OS clipboard
// write, so the ClipboardObserver never fires naturally.
void SetClipboardEligibilitySeqnoForTesting(
    ui::ClipboardSequenceNumberToken seqno);

// Resets cached and pending clipboard eligibility state for tests.
void ResetClipboardEligibilityMonitorForTesting();

// Sets a custom tick clock for blocked-paste notice burst deduplication for
// testing. Passing nullptr restores the default base::TimeTicks::Now().
void SetBlockedPasteNoticeClockForTesting(const base::TickClock* clock);

// Returns true if pasting data into Glic is allowed by policy (based on the
// source tab's page context eligibility).
bool IsClipboardPasteAllowed(const content::ClipboardEndpoint& source,
                             const content::ClipboardEndpoint& destination,
                             const ui::ClipboardMetadata& metadata);

// Returns true if pasting into Glic must be blocked because `metadata.seqno`
// came from a blocked or still-scanning enterprise copy, from a Chrome-only
// copy whose source `BrowserContext` is gone, or from a copy kept in a profile
// other than Glic's. Surfaces a paste-block dialog over Glic unless a copy scan
// is still in flight.
bool MaybeBlockPasteForRestrictedCopy(
    const content::ClipboardEndpoint& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata);

// Wraps `callback` so asynchronous paste policy completions (e.g., after a
// warning bypass) still block restricted copies if the source
// `BrowserContext` disappeared or a copy restriction completed in the
// meantime.
content::ContentBrowserClient::IsClipboardPasteAllowedCallback
WrapClipboardPasteAllowedCallback(
    const content::ClipboardEndpoint& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback);

// Logs the format of the clipboard data being pasted into Glic.
void LogPasteAttempt(const content::ClipboardEndpoint& source,
                     const ui::ClipboardMetadata& metadata);

#if BUILDFLAG(IS_ANDROID)
// Configures the WebContents's EventForwarder to deliver intra-app web image
// drags into Glic as `DropData::file_contents`.
void ConfigureGlicDragAndDropForWebContents(content::WebContents* web_contents);
#endif
}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GUEST_UTIL_H_
