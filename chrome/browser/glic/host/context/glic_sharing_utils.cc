// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_sharing_utils.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "base/strings/escape.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "chrome/browser/glic/common/future_browser_features.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "extensions/buildflags/buildflags.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/extension_features.h"
#endif

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "chrome/browser/enterprise/data_controls/chrome_rules_service.h"
#endif

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
#include "chrome/browser/enterprise/data_protection/data_protection_navigation_controller.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#endif

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS) && BUILDFLAG(IS_ANDROID)
#include "base/files/file_path.h"
#include "net/base/filename_util.h"
#endif

namespace glic {

namespace {

std::string_view TrimTrailingDots(std::string_view raw_host) {
  return base::TrimString(raw_host, ".", base::TRIM_TRAILING);
}

// Returns the URL used to evaluate URL-level eligibility for `rfh`. For
// HTTP/HTTPS documents (including CSP-sandboxed frames whose committed origin
// is opaque), preserves `committed_url` so path-based rules still match. Only
// substitutes the opaque-origin precursor when the committed URL lacks a
// standard HTTP/HTTPS origin (e.g. `about:blank`, `about:srcdoc`, `data:`,
// `blob:null`).
GURL GetEffectiveUrlForLiveFrame(content::RenderFrameHost* rfh) {
  const GURL& committed_url = rfh->GetLastCommittedURL();
  if (committed_url.is_valid() && committed_url.SchemeIsHTTPOrHTTPS()) {
    return committed_url;
  }
  const url::Origin& committed_origin = rfh->GetLastCommittedOrigin();
  if (committed_origin.opaque()) {
    const url::SchemeHostPort& precursor =
        committed_origin.GetTupleOrPrecursorTupleIfOpaque();
    if (precursor.IsValid()) {
      return precursor.GetURL();
    }
  }
  return committed_url;
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
const std::vector<std::string>& GetCachedDisableContextSharingPatterns(
    const std::string& raw_list) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  struct CachedPatterns {
    std::string raw;
    std::vector<std::string> lowered_patterns;
  };
  static base::NoDestructor<CachedPatterns> cache;
  if (cache->raw != raw_list) {
    cache->raw = raw_list;
    cache->lowered_patterns.clear();
    for (std::string_view entry :
         base::SplitStringPiece(raw_list, ",\n", base::TRIM_WHITESPACE,
                                base::SPLIT_WANT_NONEMPTY)) {
      if (base::StartsWith(entry, "*.")) {
        entry.remove_prefix(2);
      }
      if (!entry.empty()) {
        cache->lowered_patterns.push_back(base::ToLowerASCII(entry));
        // If `entry` contains non-ASCII characters (e.g. an IDN domain), also
        // store its punycode-canonicalized host form so it matches
        // `GURL::spec`.
        if (!base::IsStringASCII(entry) && !entry.contains('/') &&
            !entry.contains(':')) {
          url::CanonHostInfo host_info;
          std::string canonical = net::CanonicalizeHost(entry, &host_info);
          if (!canonical.empty() &&
              canonical != cache->lowered_patterns.back()) {
            cache->lowered_patterns.push_back(base::ToLowerASCII(canonical));
          }
        }
      }
    }
  }
  return cache->lowered_patterns;
}

bool SpecMatchesAnyPattern(std::string_view spec,
                           const std::vector<std::string>& lowered_patterns) {
  if (spec.empty()) {
    return false;
  }
  const std::string lowered_raw = base::ToLowerASCII(spec);
  const std::string lowered_unescaped =
      base::ToLowerASCII(base::UnescapeBinaryURLComponent(spec));
  for (const std::string& pattern : lowered_patterns) {
    if (lowered_raw.contains(pattern) || lowered_unescaped.contains(pattern)) {
      return true;
    }
  }
  return false;
}

GURL NormalizeUrlForBlocklistMatching(const GURL& url) {
  if (!url.is_valid() || !url.has_host()) {
    return url;
  }
  std::string_view host = url.host();
  std::string_view trimmed = TrimTrailingDots(host);
  const bool strip_dots = !trimmed.empty() && trimmed.size() != host.size();
  const bool strip_port = url.has_port();
  const bool strip_userinfo = url.has_username() || url.has_password();
  if (!strip_dots && !strip_port && !strip_userinfo) {
    return url;
  }
  GURL::Replacements replacements;
  if (strip_dots) {
    replacements.SetHostStr(trimmed);
  }
  if (strip_port) {
    replacements.ClearPort();
  }
  if (strip_userinfo) {
    replacements.ClearUsername();
    replacements.ClearPassword();
  }
  return url.ReplaceComponents(replacements);
}
#endif

// Returns true if `web_contents` belongs to an Android tab displaying a PDF.
// On Android, PDFs are displayed by a native `PdfPage` whose URL is a
// `chrome-native://pdf` URL, which is not an allowed URL.
bool IsAndroidPdfTab(content::WebContents* web_contents) {
#if BUILDFLAG(IS_ANDROID)
  // Note: Look up `TabAndroid` from the `WebContents` rather than from the
  // `TabInterface`, since `TabAndroid::FromTabInterface()` is an unchecked
  // cast which is invalid for e.g. `tabs::MockTabInterface`.
  if (web_contents) {
    if (TabAndroid* tab_android = TabAndroid::FromWebContents(web_contents)) {
      return tab_android->IsPdf();
    }
  }
#endif
  return false;
}

const std::vector<GURL>& GetUrlAllowList() {
  static const base::NoDestructor<std::vector<GURL>> kUrlAllowList{
      {GURL(), GURL(url::kAboutBlankURL),
       GURL(chrome::kChromeUINewTabPageThirdPartyURL),
       chrome::ChromeUINewTabPageURLAsGURL(), chrome::ChromeUINewTabURLAsGURL(),
#if BUILDFLAG(IS_ANDROID)
       GURL(chrome::kChromeUINativeNewTabURL),
#endif
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
       // NEEDS_ANDROID_IMPL: what's new page
       // "What's New" does not exist in the form of a tab on ChromeOS.
       GURL(chrome::kChromeUIWhatsNewURL)
#endif
      }};
  return *kUrlAllowList;
}

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
// Returns the URL that enterprise Data Controls rules are matched against for
// `web_contents`. On Android, a tab showing a local PDF commits an opaque
// `chrome-native://pdf` URL, so match the backing file's `file://` URL
// instead; inline web PDFs keep their `https://` download URL as the committed
// (virtual) URL and are matched as-is.
GURL GetUrlForDataControls(content::WebContents* web_contents) {
  GURL url = web_contents->GetLastCommittedURL();
#if BUILDFLAG(IS_ANDROID)
  if (!url.SchemeIsHTTPOrHTTPS() && !url.SchemeIsFile()) {
    if (TabAndroid* tab_android = TabAndroid::FromWebContents(web_contents);
        tab_android && tab_android->IsPdf()) {
      std::string filepath = tab_android->GetCanonicalFilepath();
      if (!filepath.empty()) {
        return net::FilePathToFileURL(base::FilePath(filepath));
      }
    }
  }
#endif  // BUILDFLAG(IS_ANDROID)
  return url;
}
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

}  // namespace

// Note: Keep in sync with Context Hub topic URLs. Tested in
// context_hub_tab_provider_desktop_unittest.cc.
// Keep in sync with `isContextHubTopicUrl` in the web client
// (//depot/google3/java/com/google/assistant/boq/bard/web/chatui/embedded/glic/api/internal/context_availability_checker_impl.ts).
bool IsContextHubTopicUrl(const GURL& url) {
  if (!url.SchemeIs(content::kChromeUIScheme) ||
      url.host() != chrome::kChromeUIContextHubHost) {
    return false;
  }
  const std::string_view path = url.path();
  return path == "/topic_details" || path == "/topics" ||
         path == "/topic_details.html";
}

bool IsBrowserValidForSharingInProfile(
    BrowserWindowInterface* browser_interface,
    Profile* profile) {
  return browser_interface && profile &&
         browser_interface->GetProfile() == profile &&
         !profile->IsOffTheRecord();
}

bool IsTabValidForPinningInProfile(tabs::TabInterface* tab, Profile* profile) {
  return tab && profile && tab->GetProfile() == profile &&
         !profile->IsOffTheRecord();
}

bool ShouldPinOnBind(Profile* profile) {
  PrefService* user_prefs = profile ? profile->GetPrefs() : nullptr;
  // Check both the setting exists, the pin-on-bind kill switch (*PinOnBind
  // feature flag) is enabled, and then that actual value of the settings prefs
  // to determine whether to pin on bind.
  if (base::FeatureList::IsEnabled(features::kGlicDefaultTabContextSetting)) {
    return base::FeatureList::IsEnabled(
               features::kGlicDefaultContextPinOnBind) &&
           user_prefs &&
           user_prefs->GetBoolean(prefs::kGlicDefaultTabContextEnabled);
  }
  // If kGlicDefaultTabContextSetting is not enabled (old settings page) keep
  // the old behavior.
  return true;
}

bool IsTabValidForSharing(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  if (IsAndroidPdfTab(web_contents)) {
    return true;
  }
  const GURL& url = web_contents->GetLastCommittedURL();
  return url.SchemeIsHTTPOrHTTPS() || url.SchemeIsFile() ||
         IsContextHubTopicUrl(url) ||
         std::ranges::contains(GetUrlAllowList(), url);
}

bool IsTabValidForSharing(tabs::TabInterface* tab) {
  if (!tab) {
    return false;
  }
  if (IsAndroidPdfTab(tab->GetContents())) {
    return true;
  }
  const GURL url = tab->GetURL();
  return url.SchemeIsHTTPOrHTTPS() || url.SchemeIsFile() ||
         IsContextHubTopicUrl(url) ||
         std::ranges::contains(GetUrlAllowList(), url);
}

GURL UnwrapEmbeddedOriginUrl(const GURL& url) {
  if (!url.is_valid()) {
    return url;
  }
  if (url.SchemeIsFileSystem() && url.inner_url()) {
    return *url.inner_url();
  }
  if (url.SchemeIsBlob()) {
    GURL inner(url.GetContentPiece());
    if (inner.is_valid()) {
      return inner;
    }
  }
  return url;
}

std::vector<optimization_guide::FrameUrl> CollectFrameUrlsForPageEligibility(
    content::WebContents* web_contents,
    const blink::mojom::PageMetadata* apc_metadata) {
  std::vector<optimization_guide::FrameUrl> frame_urls;
  auto add_frame_url = [&](const GURL& raw_url) {
    const GURL unwrapped = UnwrapEmbeddedOriginUrl(raw_url);
    if (!unwrapped.is_valid()) {
      return;
    }
    const std::string_view effective_path =
        raw_url.SchemeIsFileSystem() ? raw_url.path() : unwrapped.path();
    frame_urls.emplace_back(std::string(TrimTrailingDots(unwrapped.host())),
                            std::string(effective_path));
  };

  if (web_contents && web_contents->GetPrimaryMainFrame()) {
    web_contents->GetPrimaryMainFrame()->ForEachRenderFrameHost(
        [&](content::RenderFrameHost* rfh) {
          if (!rfh->IsRenderFrameLive() ||
              rfh->GetOutermostMainFrame() !=
                  web_contents->GetPrimaryMainFrame()) {
            return;
          }
          const GURL& committed_url = rfh->GetLastCommittedURL();
          if (committed_url.is_valid()) {
            add_frame_url(committed_url);
          }
          if (rfh->GetLastCommittedOrigin().opaque()) {
            const url::SchemeHostPort& precursor =
                rfh->GetLastCommittedOrigin()
                    .GetTupleOrPrecursorTupleIfOpaque();
            if (precursor.IsValid()) {
              const GURL precursor_url = precursor.GetURL();
              if (precursor_url != committed_url) {
                add_frame_url(precursor_url);
              }
            }
          }
        });
  }
  if (apc_metadata) {
    for (const auto& frame : apc_metadata->frame_metadata) {
      if (frame) {
        add_frame_url(frame->url);
      }
    }
  }
  return frame_urls;
}

bool IsUrlBlockedByDisableContextSharingList(const GURL& url) {
  if (!url.is_valid() || url.is_empty()) {
    return false;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  const std::string raw_list =
      extensions_features::kGlicTabSharingDisableContextSharingListParam.Get();
  if (raw_list.empty()) {
    return false;
  }
  const std::vector<std::string>& lowered_patterns =
      GetCachedDisableContextSharingPatterns(raw_list);
  if (lowered_patterns.empty()) {
    return false;
  }
  auto matches_url = [&](const GURL& candidate) {
    if (SpecMatchesAnyPattern(candidate.spec(), lowered_patterns)) {
      return true;
    }
    const GURL normalized = NormalizeUrlForBlocklistMatching(candidate);
    return normalized != candidate &&
           SpecMatchesAnyPattern(normalized.spec(), lowered_patterns);
  };
  if (matches_url(url)) {
    return true;
  }
  const GURL unwrapped = UnwrapEmbeddedOriginUrl(url);
  if (unwrapped != url && unwrapped.is_valid() && matches_url(unwrapped)) {
    return true;
  }
#endif
  return false;
}

bool IsUrlEligibleForGlicContextSharing(const GURL& url) {
  return !IsUrlBlockedByDisableContextSharingList(url);
}

bool IsTabEligibleForGlicContextSharing(tabs::TabInterface* tab) {
  if (!IsTabValidForSharing(tab)) {
    return false;
  }
  content::WebContents* contents = tab->GetContents();
  GURL url = contents ? contents->GetLastCommittedURL() : GURL();
  if (url.is_empty()) {
    url = tab->GetURL();
  }
  if (!IsUrlEligibleForGlicContextSharing(url)) {
    return false;
  }

  if (contents && contents->GetPrimaryMainFrame()) {
    bool any_subframe_blocked = false;
    contents->GetPrimaryMainFrame()->ForEachRenderFrameHostWithAction(
        [&](content::RenderFrameHost* rfh) {
          if (!rfh->IsRenderFrameLive() ||
              rfh->GetOutermostMainFrame() != contents->GetPrimaryMainFrame()) {
            return content::RenderFrameHost::FrameIterationAction::kContinue;
          }
          const GURL& committed_url = rfh->GetLastCommittedURL();
          const GURL effective_url = GetEffectiveUrlForLiveFrame(rfh);
          if (!IsUrlEligibleForGlicContextSharing(committed_url) ||
              (effective_url != committed_url &&
               !IsUrlEligibleForGlicContextSharing(effective_url))) {
            any_subframe_blocked = true;
            return content::RenderFrameHost::FrameIterationAction::kStop;
          }
          return content::RenderFrameHost::FrameIterationAction::kContinue;
        });
    if (any_subframe_blocked) {
      return false;
    }
  }

  if (const auto* helper = tabs::PageContextEligibilityHelper::From(tab);
      helper &&
      (helper->IsPageContextEligible() ==
           optimization_guide::PageContextEligibilityStatus::kNotEligible ||
       helper->GetLastKnownPageContextEligibility() ==
           optimization_guide::PageContextEligibilityStatus::kNotEligible)) {
    return false;
  }
  return true;
}

bool IsExtractedPageContextEligibleForGlicSharing(
    const GURL& main_frame_url,
    std::string_view primary_account_email,
    const blink::mojom::PageMetadata* page_metadata,
    const optimization_guide::PageContextEligibility* eligibility_api) {
  if (!IsUrlEligibleForGlicContextSharing(main_frame_url)) {
    return false;
  }
  const GURL unwrapped_main = UnwrapEmbeddedOriginUrl(main_frame_url);
  const std::string_view effective_main_path =
      main_frame_url.SchemeIsFileSystem() ? main_frame_url.path()
                                          : unwrapped_main.path();

  if (!page_metadata) {
    if (unwrapped_main.SchemeIsHTTPOrHTTPS() ||
        unwrapped_main.SchemeIs(url::kDataScheme) ||
        unwrapped_main.SchemeIsBlob()) {
      return false;
    }
    if (eligibility_api) {
      return optimization_guide::IsPageContextEligibleWithAccount(
          std::string(TrimTrailingDots(unwrapped_main.host())),
          std::string(effective_main_path), std::string(primary_account_email),
          {}, eligibility_api);
    }
    return true;
  }

  std::vector<optimization_guide::FrameMetadata> og_frames;
  og_frames.reserve(page_metadata->frame_metadata.size());

  for (const blink::mojom::FrameMetadataPtr& frame :
       page_metadata->frame_metadata) {
    if (!frame) {
      continue;
    }
    const GURL& frame_url = frame->url;
    if (!IsUrlEligibleForGlicContextSharing(frame_url)) {
      return false;
    }
    const GURL unwrapped_frame = UnwrapEmbeddedOriginUrl(frame_url);
    const std::string_view effective_frame_path = frame_url.SchemeIsFileSystem()
                                                      ? frame_url.path()
                                                      : unwrapped_frame.path();

    std::vector<optimization_guide::MetaTag> og_tags;
    og_tags.reserve(frame->meta_tags.size());
    for (const blink::mojom::MetaTagPtr& tag : frame->meta_tags) {
      if (!tag) {
        continue;
      }
      og_tags.emplace_back(tag->name, tag->content);
    }

    og_frames.emplace_back(
        std::string(TrimTrailingDots(unwrapped_frame.host())),
        std::string(effective_frame_path), std::move(og_tags));
  }

  if (eligibility_api &&
      !optimization_guide::IsPageContextEligibleWithAccount(
          std::string(TrimTrailingDots(unwrapped_main.host())),
          std::string(effective_main_path), std::string(primary_account_email),
          og_frames, eligibility_api)) {
    return false;
  }

  return true;
}

bool IsScreenshotBlockedByEnterprisePolicy(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  // Check both `DataProtectionNavigationController` (which caches navigation-
  // time RTLookupResponse + DataControls state on the page) and live
  // `ChromeRulesService::BlockScreenshots()` (which immediately reflects
  // dynamic `DataControlsRules` pref updates without requiring a new
  // navigation). The controller only exists on Windows, Mac and Android
  // (`ENTERPRISE_SCREENSHOT_PROTECTION`), and on Android only for managed
  // profiles with `kEnableAndroidEnterpriseScreenshotProtection` enabled, so
  // Linux and ChromeOS rely on the live check alone.
#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  if (enterprise_data_protection::IsScreenShareBlocked(web_contents)) {
    return true;
  }
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  if (auto* rules_service =
          data_controls::ChromeRulesServiceFactory::GetInstance()
              ->GetForBrowserContext(web_contents->GetBrowserContext())) {
    return rules_service->BlockScreenshots(GetUrlForDataControls(web_contents));
  }
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  return false;
}

tabs::TabInterface* GetMostRecentlyActiveTab(
    const std::vector<raw_ptr<tabs::TabInterface>>& tabs) {
  CHECK(!tabs.empty());
  auto it = std::max_element(
      tabs.begin(), tabs.end(),
      [](const tabs::TabInterface* a, const tabs::TabInterface* b) {
        return a->GetLastActiveTime() < b->GetLastActiveTime();
      });
  return *it;
}

GlicPinEvent GetEmptyPinEvent() {
  return GlicPinEvent(GlicPinTrigger::kUnknown, base::TimeTicks::Now());
}

GlicPinnedTabUsage GetEmptyPinnedTabUsage() {
  return GlicPinnedTabUsage(GetEmptyPinEvent());
}

GlicUnpinEvent GetEmptyUnpinEvent() {
  return GlicUnpinEvent(GlicUnpinTrigger::kUnknown, GetEmptyPinnedTabUsage(),
                        base::TimeTicks::Now());
}

GlicActiveTabForProfileTracker::GlicActiveTabForProfileTracker(Profile* profile)
    : active_tab_changed_callback_list_(), profile_(profile) {
  browser_collection_observation_.Observe(
      GlobalBrowserCollection::GetInstance());
  // If we already have an active browser, set up active tab subscription.
  UpdateActiveTabSubscription(
      GetLastActiveBrowserWindowInterfaceWithAnyProfile());

  // Trigger an update now, even though we have no subscribers, so that
  // GetActiveTab works correctly.
  UpdateActiveTab();
}

GlicActiveTabForProfileTracker::~GlicActiveTabForProfileTracker() = default;

bool GlicActiveTabForProfileTracker::IsBrowserActiveForProfile(
    BrowserWindowInterface* browser) {
  return browser && browser->GetProfile() == profile_ && IsActive(browser);
}

void GlicActiveTabForProfileTracker::UpdateActiveTabSubscription(
    BrowserWindowInterface* browser) {
  tab_list_observation_.Reset();
  if (IsBrowserActiveForProfile(browser)) {
    tab_list_observation_.Observe(TabListInterface::From(browser));
  }
}

void GlicActiveTabForProfileTracker::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  UpdateActiveTabSubscription(browser);
  UpdateActiveTab();
}

void GlicActiveTabForProfileTracker::OnBrowserDeactivated(
    BrowserWindowInterface* browser) {
  // Prevent a race condition during window drag-and-drop where a delayed
  // OnBrowserDeactivated event from the old window could inadvertently reset
  // the observation that was already set up for the newly activated window.
  if (tab_list_observation_.IsObservingSource(
          TabListInterface::From(browser))) {
    tab_list_observation_.Reset();
  }

  UpdateActiveTab();
}

void GlicActiveTabForProfileTracker::OnActiveTabChanged(
    TabListInterface& tab_list,
    tabs::TabInterface* tab) {
  UpdateActiveTab();
}

void GlicActiveTabForProfileTracker::OnTabListDestroyed(
    TabListInterface& tab_list) {
  tab_list_observation_.Reset();
  UpdateActiveTab();
}

void GlicActiveTabForProfileTracker::UpdateActiveTab() {
  tabs::TabInterface* active_tab = nullptr;

  BrowserWindowInterface* const browser =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  if (IsBrowserActiveForProfile(browser)) {
    active_tab = TabListInterface::From(browser)->GetActiveTab();
  }

  if (last_notified_tab_.WasInvalidated() ||
      last_notified_tab_.get() != active_tab) {
    last_notified_tab_ = active_tab ? active_tab->GetWeakPtr()
                                    : base::WeakPtr<tabs::TabInterface>();
    NotifyActiveTabChanged(last_notified_tab_.get());
  }
}

base::CallbackListSubscription
GlicActiveTabForProfileTracker::AddActiveTabChangedCallback(
    base::RepeatingCallback<void(tabs::TabInterface*)> callback) {
  return active_tab_changed_callback_list_.Add(std::move(callback));
}

tabs::TabInterface* GlicActiveTabForProfileTracker::GetActiveTab() const {
  return last_notified_tab_.get();
}

void GlicActiveTabForProfileTracker::NotifyActiveTabChanged(
    tabs::TabInterface* active_tab) {
  active_tab_changed_callback_list_.Notify(active_tab);
}

mojom::AdditionalContextPtr CreateImageAdditionalContext(
    mojom::AdditionalContextSource source,
    base::span<const uint8_t> image_data,
    std::string_view mime_type,
    tabs::TabHandle tab_handle,
    const GURL& src_url,
    std::optional<GURL> frame_url,
    std::optional<url::Origin> frame_origin,
    std::optional<std::string> filename) {
  // TODO(b/448726704): update to use an Image part.
  auto context = mojom::AdditionalContext::New();
  context->source = source;

  auto context_data = mojom::ContextData::New();
  context_data->mime_type = std::string(mime_type);
  context_data->data = mojo_base::BigBuffer(image_data);
  if (filename.has_value()) {
    context_data->filename = std::move(*filename);
  }

  std::vector<mojom::AdditionalContextPartPtr> parts;
  parts.push_back(
      mojom::AdditionalContextPart::NewData(std::move(context_data)));

  if (src_url.is_valid()) {
    context->name = src_url.spec();
  }
  context->tab_id = tab_handle.raw_value();
  if (frame_origin.has_value()) {
    context->origin = std::move(*frame_origin);
  }
  if (frame_url.has_value() && frame_url->is_valid()) {
    context->frameUrl = std::move(*frame_url);
  }
  context->parts = std::move(parts);
  return context;
}

}  // namespace glic
