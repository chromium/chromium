// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_api.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/case_conversion.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_util.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_sharing_manager_tab_picker_model.h"
#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_tab_picker_modal.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/extensions/api/glic_private.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/extensions/glic_tab_picker_features.h"
#include "chrome/common/url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/common/url_constants.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/manifest.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace extensions {

using api::glic_private::ErrorCode;

namespace {

constexpr size_t kMaxWebQueryLength = 256;
constexpr size_t kMaxIframeQueryLength = 1024;

void PopulateCandidateFavicon(tabs::TabInterface* tab,
                              api::glic_private::PinCandidateTab& item) {
  if (std::optional<std::vector<uint8_t>> png_bytes =
          EncodeTabFaviconAsPng(tab);
      png_bytes.has_value() && !png_bytes->empty()) {
    item.favicon_data_url = base::StrCat(
        {"data:image/png;base64,", base::Base64Encode(*png_bytes)});
  }
}

GURL GetCandidateDisplayUrl(tabs::TabInterface* tab) {
  if (!tab) {
    return GURL();
  }
  if (content::WebContents* contents = tab->GetContents()) {
    const GURL& committed_url = contents->GetLastCommittedURL();
    if (committed_url.is_valid() && !committed_url.is_empty()) {
      return committed_url;
    }
  }
  return GURL(url::kAboutBlankURL);
}

bool ShouldExcludeCandidateUrl(const GURL& url) {
  if (!url.is_valid() || url.is_empty() || url.IsAboutBlank()) {
    return true;
  }
  if (url.SchemeIs(content::kChromeUIScheme)) {
    return !glic::IsContextHubTopicUrl(url);
  }
  if (url.SchemeIs(chrome::kChromeNativeScheme)) {
    return true;
  }
  return false;
}

std::string FormatCandidateDomain(const GURL& url) {
  if (url.SchemeIsFile()) {
    return "file://";
  }
  std::string domain =
      base::UTF16ToUTF8(url_formatter::FormatUrlForSecurityDisplay(
          url, url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS));
  if (domain.empty() && url.has_host()) {
    domain = std::string(url.host());
  }
  return domain;
}

std::string GetExplicitCandidateTitle(tabs::TabInterface* tab,
                                      const GURL& url,
                                      const std::string& fallback_domain) {
  std::string utf8_title = GetExplicitTabTitle(tab);
  if (!utf8_title.empty()) {
    return utf8_title;
  }
  if (url.SchemeIsFile()) {
    std::string filename = url.ExtractFileName();
    if (!filename.empty()) {
      return filename;
    }
  }
  return fallback_domain;
}

bool IsEligibleTabPickerCandidate(
    Profile* profile,
    const base::flat_set<tabs::TabHandle>& excluded_tabs,
    tabs::TabInterface* tab) {
  if (!profile || !tab || tab->GetProfile() != profile) {
    return false;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (!browser ||
      browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
      browser->IsDeleteScheduled()) {
    return false;
  }
  content::WebContents* contents = tab->GetContents();
  if (!contents || contents->IsBeingDestroyed()) {
    return false;
  }
  if (excluded_tabs.contains(tab->GetHandle())) {
    return false;
  }
  if (!glic::IsTabEligibleForGlicContextSharing(tab)) {
    return false;
  }
  if (ShouldExcludeCandidateUrl(GetCandidateDisplayUrl(tab))) {
    return false;
  }
  return true;
}

base::expected<std::pair<std::string, glic::GlicWebDocumentSession*>,
               std::string>
EnsureValidatedTabPickerSubframeSession(
    Profile* profile,
    content::RenderFrameHost* sender_rfh,
    std::optional<std::string_view> expected_document_id) {
  if (!profile || profile->IsOffTheRecord() || profile->ShutdownStarted()) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalGlicNotEnabled));
  }
  if (!base::FeatureList::IsEnabled(blink::features::kUnboundedElement) ||
      !IsGlicTabPickerIframeModeEnabled()) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalTabPickerIframeDisabled));
  }
  if (!IsValidGlicTabPickerSubframe(profile, sender_rfh)) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalInvalidTabPickerSubframe));
  }

  content::RenderFrameHost* parent_rfh = sender_rfh->GetParent();
  ExtensionApiFrameIdMap::DocumentId parent_doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(parent_rfh);
  if (!parent_doc_id) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalInvalidDocumentId));
  }
  std::string parent_doc_id_str = parent_doc_id.ToString();
  if (expected_document_id.has_value() &&
      *expected_document_id != parent_doc_id_str) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalInvalidDocumentId));
  }

  auto session = EnsureValidatedGeminiWebSession(profile, parent_doc_id_str);
  if (!session.has_value()) {
    return base::unexpected(session.error());
  }

  return std::make_pair(std::move(parent_doc_id_str), *session);
}

base::expected<std::pair<std::string, glic::GlicWebDocumentSession*>,
               std::string>
EnsureValidatedTabPickerCallerSession(Profile* profile,
                                      const Extension* extension,
                                      content::RenderFrameHost* sender_rfh,
                                      const std::string& document_id) {
  if (IsGlicTabPickerWebModeEnabled()) {
    if (sender_rfh != nullptr) {
      return base::unexpected(
          api::glic_private::ToString(ErrorCode::kLocalServiceWorkerRequired));
    }
    if (!extension || extension->id() != extension_misc::kGlicExtensionId ||
        !Manifest::IsComponentLocation(extension->location())) {
      return base::unexpected(
          api::glic_private::ToString(ErrorCode::kLocalInvalidTabPickerCaller));
    }
    auto session = EnsureValidatedGeminiWebSession(profile, document_id);
    if (!session.has_value()) {
      return base::unexpected(session.error());
    }
    return std::make_pair(document_id, *session);
  }
  return EnsureValidatedTabPickerSubframeSession(profile, sender_rfh,
                                                 document_id);
}

int32_t ComputeMaxSelectableTabs(glic::GlicSharingManager* sharing_manager) {
  const std::vector<raw_ptr<tabs::TabInterface>> pinned_tabs =
      sharing_manager->GetPinnedTabs();
  size_t eligible_pinned = 0;
  for (tabs::TabInterface* pinned_tab : pinned_tabs) {
    if (pinned_tab && glic::IsTabEligibleForGlicContextSharing(pinned_tab)) {
      ++eligible_pinned;
    }
  }
  const int32_t non_surface_pinned_count =
      static_cast<int32_t>(pinned_tabs.size() > eligible_pinned
                               ? pinned_tabs.size() - eligible_pinned
                               : 0);
  return std::max<int32_t>(
      0, static_cast<int32_t>(sharing_manager->GetMaxPinnedTabs()) -
             non_surface_pinned_count);
}

std::optional<std::string> ValidateWebPickerQueryAccess(
    tabs::TabInterface* host_tab,
    GlicPrivateTabSharingEventRouter* event_router,
    const std::string& document_id,
    const std::u16string& trimmed_query) {
  if (!host_tab->IsActivated() || !host_tab->GetContents() ||
      host_tab->GetContents()->GetVisibility() == content::Visibility::HIDDEN) {
    return api::glic_private::ToString(ErrorCode::kLocalNoActiveTab);
  }
  const bool needs_gesture =
      !event_router || event_router->DoesWebPickerQueryRequireUserActivation(
                           document_id, trimmed_query);
  if (needs_gesture) {
    content::RenderFrameHost* host_rfh =
        host_tab->GetContents()->GetPrimaryMainFrame();
    if (!host_rfh || !host_rfh->HasTransientUserActivation()) {
      return api::glic_private::ToString(ErrorCode::kLocalMissingUserGesture);
    }
  }
  if (event_router &&
      !event_router->ConsumeWebPickerRateLimitToken(document_id)) {
    return api::glic_private::ToString(ErrorCode::kLocalRateLimited);
  }
  return std::nullopt;
}

void PopulateWebPinCandidatesSnapshot(
    Profile* profile,
    glic::GlicWebDocumentSession* session,
    glic::GlicSharingManager* sharing_manager,
    GlicPrivateTabSharingEventRouter* event_router,
    const std::string& document_id,
    BrowserWindowInterface* current_browser,
    const base::flat_set<tabs::TabHandle>& excluded_tabs,
    const std::u16string& trimmed_query,
    std::optional<int> requested_max,
    api::glic_private::PinCandidatesSnapshot& snapshot) {
  const size_t max_candidates =
      ClampPinCandidateLimit(requested_max, /*is_web_mode=*/true);

  // Delegate candidate retrieval and ranked search directly to
  // `GlicWebDocumentSession::GetPinCandidates()` (which delegates to
  // `GlicPinCandidateProvider::GetPinCandidates()`), then enforce tab-picker
  // eligibility and the unified `kWeb` hard cap (`5`).
  glic::mojom::GetPinCandidatesOptions pin_options;
  pin_options.max_candidates = std::numeric_limits<uint32_t>::max();
  pin_options.exclude_non_matches = true;
  if (!trimmed_query.empty()) {
    pin_options.query = base::UTF16ToUTF8(trimmed_query);
  }
  std::vector<raw_ptr<tabs::TabInterface>> raw_candidates =
      session->GetPinCandidates(pin_options);

  std::vector<tabs::TabInterface*> candidates;
  candidates.reserve(std::min(raw_candidates.size(), max_candidates));
  for (tabs::TabInterface* tab : raw_candidates) {
    if (!IsEligibleTabPickerCandidate(profile, excluded_tabs, tab)) {
      continue;
    }
    candidates.push_back(tab);
    if (candidates.size() >= max_candidates) {
      break;
    }
  }

  std::vector<tabs::TabHandle> surfaced_handles;
  surfaced_handles.reserve(candidates.size());
  for (tabs::TabInterface* tab : candidates) {
    surfaced_handles.push_back(tab->GetHandle());
  }
  if (event_router) {
    event_router->RecordSurfacedWebCandidates(document_id, surfaced_handles);
  }

  if (candidates.empty()) {
    return;
  }

  api::glic_private::PinCandidateWindow flat_group;
  flat_group.window_id =
      current_browser
          ? base::NumberToString(current_browser->GetSessionID().id())
          : "0";
  flat_group.window_label = "Tabs";
  flat_group.is_current_window = true;
  flat_group.tabs.reserve(candidates.size());

  for (tabs::TabInterface* tab : candidates) {
    const tabs::TabHandle handle = tab->GetHandle();
    std::optional<std::string> opaque_tab_id =
        event_router->GetOrCreateOpaqueTabId(document_id, handle);
    if (!opaque_tab_id.has_value()) {
      continue;
    }
    api::glic_private::PinCandidateTab item;
    item.tab_id = std::move(*opaque_tab_id);
    item.title = GetExplicitTabTitle(tab);
    // Strip domain in `kWeb` mode so only `tabId`, `title`,
    // `faviconDataUrl`, and `isPinned` leave Chrome.
    item.domain.clear();
    item.is_pinned = sharing_manager->IsTabPinned(handle);
    PopulateCandidateFavicon(tab, item);
    flat_group.tabs.push_back(std::move(item));
  }
  if (!flat_group.tabs.empty()) {
    snapshot.windows.push_back(std::move(flat_group));
  }
}

void PopulateIframePinCandidatesSnapshot(
    Profile* profile,
    glic::GlicSharingManager* sharing_manager,
    GlicPrivateTabSharingEventRouter* event_router,
    const std::string& document_id,
    BrowserWindowInterface* current_browser,
    const base::flat_set<tabs::TabHandle>& excluded_tabs,
    const std::u16string& trimmed_query,
    std::optional<int> requested_max,
    api::glic_private::PinCandidatesSnapshot& snapshot) {
  std::vector<BrowserWindowInterface*> ordered_browsers;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (!browser || browser->GetProfile() != profile ||
            browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
            browser->IsDeleteScheduled()) {
          return true;
        }
        ordered_browsers.push_back(browser);
        return true;
      });
  if (!current_browser && !ordered_browsers.empty()) {
    current_browser = ordered_browsers.front();
  }
  if (current_browser) {
    auto it = std::ranges::find(ordered_browsers, current_browser);
    if (it != ordered_browsers.end() && it != ordered_browsers.begin()) {
      std::rotate(ordered_browsers.begin(), it, it + 1);
    }
  }

  const size_t max_candidates =
      ClampPinCandidateLimit(requested_max, /*is_web_mode=*/false);
  const std::u16string lowered_query = base::i18n::ToLower(trimmed_query);

  size_t emitted_count = 0;
  for (BrowserWindowInterface* browser : ordered_browsers) {
    if (emitted_count >= max_candidates) {
      break;
    }
    TabListInterface* tab_list = TabListInterface::From(browser);
    if (!tab_list) {
      continue;
    }

    api::glic_private::PinCandidateWindow window_group;
    window_group.window_id = base::NumberToString(browser->GetSessionID().id());
    window_group.is_current_window = (browser == current_browser);

    for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
      if (emitted_count >= max_candidates) {
        break;
      }
      if (!IsEligibleTabPickerCandidate(profile, excluded_tabs, tab)) {
        continue;
      }

      const tabs::TabHandle handle = tab->GetHandle();
      const GURL display_url = GetCandidateDisplayUrl(tab);
      std::string domain = FormatCandidateDomain(display_url);
      std::string title = GetExplicitCandidateTitle(tab, display_url, domain);

      if (!lowered_query.empty() &&
          !base::i18n::ToLower(base::UTF8ToUTF16(title))
               .contains(lowered_query) &&
          !base::i18n::ToLower(base::UTF8ToUTF16(domain))
               .contains(lowered_query)) {
        continue;
      }

      std::optional<std::string> opaque_tab_id =
          event_router->GetOrCreateOpaqueTabId(document_id, handle);
      if (!opaque_tab_id.has_value()) {
        continue;
      }
      api::glic_private::PinCandidateTab item;
      item.tab_id = std::move(*opaque_tab_id);
      item.title = std::move(title);
      item.domain = std::move(domain);
      item.is_pinned = sharing_manager->IsTabPinned(handle);
      PopulateCandidateFavicon(tab, item);
      window_group.tabs.push_back(std::move(item));
      ++emitted_count;
    }

    if (!window_group.tabs.empty()) {
      window_group.window_label = l10n_util::GetStringUTF8(
          window_group.is_current_window
              ? IDS_GLIC_TAB_PICKER_CURRENT_WINDOW_HEADING
              : IDS_GLIC_TAB_PICKER_OTHER_WINDOWS_HEADING);
      snapshot.windows.push_back(std::move(window_group));
    }
  }
}
}  // namespace

GlicPrivateOpenPinnedTabPickerFunction::
    GlicPrivateOpenPinnedTabPickerFunction() = default;
GlicPrivateOpenPinnedTabPickerFunction::
    ~GlicPrivateOpenPinnedTabPickerFunction() = default;

ExtensionFunction::ResponseAction
GlicPrivateOpenPinnedTabPickerFunction::Run() {
  std::optional<api::glic_private::OpenPinnedTabPicker::Params> params =
      api::glic_private::OpenPinnedTabPicker::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  if (kGlicTabSharingPickerModeParam.Get() != GlicTabPickerMode::kModal) {
    return RespondNow(Error(
        api::glic_private::ToString(ErrorCode::kLocalTabPickerModalDisabled)));
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated_rfh =
      ValidateGeminiWebRenderFrameHost(profile, params->document_id);
  if (!validated_rfh.has_value()) {
    return RespondNow(Error(validated_rfh.error()));
  }
  if (!(*validated_rfh)->HasTransientUserActivation()) {
    return RespondNow(Error(
        api::glic_private::ToString(ErrorCode::kLocalMissingUserGesture)));
  }

  auto session = EnsureValidatedGeminiWebSession(profile, params->document_id);
  if (!session.has_value()) {
    return RespondNow(Error(session.error()));
  }

  tabs::TabInterface* host_tab = (*session)->tab();
  glic::GlicSharingManager* sharing_manager = (*session)->sharing_manager();
  if (!host_tab || !sharing_manager || !(*session)->IsAttached()) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kLocalNoActiveTab)));
  }
  if (!host_tab->IsActivated() || !host_tab->GetContents() ||
      host_tab->GetContents()->GetVisibility() == content::Visibility::HIDDEN) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kLocalNoActiveTab)));
  }

  if (glic::GlicModal* existing_modal = (*session)->active_modal()) {
    existing_modal->Activate();
    return RespondNow(NoArguments());
  }

  base::flat_set<tabs::TabHandle> excluded_tabs(
      (*session)->GetInstanceWebTabHandles());
  excluded_tabs.insert(host_tab->GetHandle());

  base::WeakPtr<glic::GlicWebDocumentSession> weak_session =
      (*session)->GetWeakPtr();
  std::unique_ptr<glic::GlicModal> modal = glic::ShowGlicTabPickerModal(
      *host_tab,
      std::make_unique<glic::GlicSharingManagerTabPickerModel>(
          *sharing_manager),
      std::move(excluded_tabs),
      base::BindOnce(&glic::GlicWebDocumentSession::ClearActiveModal,
                     weak_session));
  if (!modal) {
    return RespondNow(Error("Failed to open tab picker modal."));
  }
  if (!weak_session || !weak_session->IsAttached()) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kLocalNoActiveTab)));
  }

  weak_session->SetActiveModal(std::move(modal));
  return RespondNow(NoArguments());
}

GlicPrivateGetEmbedderDocumentIdFunction::
    GlicPrivateGetEmbedderDocumentIdFunction() = default;
GlicPrivateGetEmbedderDocumentIdFunction::
    ~GlicPrivateGetEmbedderDocumentIdFunction() = default;

bool GlicPrivateGetEmbedderDocumentIdFunction::AllowsTabPickerSubframe() const {
  return true;
}

ExtensionFunction::ResponseAction
GlicPrivateGetEmbedderDocumentIdFunction::Run() {
  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated = EnsureValidatedTabPickerSubframeSession(
      profile, render_frame_host(), /*expected_document_id=*/std::nullopt);
  if (!validated.has_value()) {
    return RespondNow(Error(validated.error()));
  }
  return RespondNow(
      ArgumentList(api::glic_private::GetEmbedderDocumentId::Results::Create(
          validated->first)));
}

GlicPrivateGetPinCandidatesFunction::GlicPrivateGetPinCandidatesFunction() =
    default;
GlicPrivateGetPinCandidatesFunction::~GlicPrivateGetPinCandidatesFunction() =
    default;

bool GlicPrivateGetPinCandidatesFunction::AllowsTabPickerSubframe() const {
  return true;
}

ExtensionFunction::ResponseAction GlicPrivateGetPinCandidatesFunction::Run() {
  std::optional<api::glic_private::GetPinCandidates::Params> params =
      api::glic_private::GetPinCandidates::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  const bool is_web_mode = IsGlicTabPickerWebModeEnabled();
  std::u16string trimmed_query;
  if (params->options && params->options->query.has_value()) {
    trimmed_query = NormalizePinCandidatesQuery(
        *params->options->query,
        is_web_mode ? kMaxWebQueryLength : kMaxIframeQueryLength);
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated = EnsureValidatedTabPickerCallerSession(
      profile, extension(), render_frame_host(), params->document_id);
  if (!validated.has_value()) {
    return RespondNow(Error(validated.error()));
  }

  glic::GlicWebDocumentSession* session = validated->second;
  tabs::TabInterface* host_tab = session->tab();
  glic::GlicSharingManager* sharing_manager = session->sharing_manager();
  if (!host_tab || !sharing_manager || !session->IsAttached()) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kLocalNoActiveTab)));
  }
  GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile);
  if (!event_router) {
    return RespondNow(Error("Sharing manager unavailable."));
  }
  if (is_web_mode) {
    if (std::optional<std::string> error = ValidateWebPickerQueryAccess(
            host_tab, event_router, validated->first, trimmed_query)) {
      return RespondNow(Error(std::move(*error)));
    }
  }

  if (is_web_mode) {
    event_router->MarkSessionWebPickerActive(validated->first, trimmed_query);
  } else {
    event_router->MarkSessionIframePickerActive(validated->first);
  }

  base::flat_set<tabs::TabHandle> excluded_tabs(
      session->GetInstanceWebTabHandles());
  excluded_tabs.insert(host_tab->GetHandle());

  BrowserWindowInterface* current_browser =
      host_tab->GetBrowserWindowInterface();
  const std::optional<int> requested_max =
      params->options ? params->options->max_candidates : std::nullopt;

  api::glic_private::PinCandidatesSnapshot snapshot;
  snapshot.max_selectable_tabs = ComputeMaxSelectableTabs(sharing_manager);

  if (is_web_mode) {
    PopulateWebPinCandidatesSnapshot(
        profile, session, sharing_manager, event_router, validated->first,
        current_browser, excluded_tabs, trimmed_query, requested_max, snapshot);
  } else {
    PopulateIframePinCandidatesSnapshot(
        profile, sharing_manager, event_router, validated->first,
        current_browser, excluded_tabs, trimmed_query, requested_max, snapshot);
  }

  return RespondNow(ArgumentList(
      api::glic_private::GetPinCandidates::Results::Create(snapshot)));
}

GlicPrivatePinTabsFunction::GlicPrivatePinTabsFunction() = default;
GlicPrivatePinTabsFunction::~GlicPrivatePinTabsFunction() = default;

bool GlicPrivatePinTabsFunction::AllowsTabPickerSubframe() const {
  return true;
}

ExtensionFunction::ResponseAction GlicPrivatePinTabsFunction::Run() {
  std::optional<api::glic_private::PinTabs::Params> params =
      api::glic_private::PinTabs::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated = EnsureValidatedTabPickerCallerSession(
      profile, extension(), render_frame_host(), params->document_id);
  if (!validated.has_value()) {
    return RespondNow(Error(validated.error()));
  }

  glic::GlicWebDocumentSession* session = validated->second;
  tabs::TabInterface* host_tab = session->tab();
  glic::GlicSharingManager* sharing_manager = session->sharing_manager();
  if (!host_tab || !sharing_manager || !session->IsAttached()) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kLocalNoActiveTab)));
  }
  // Match `openPinnedTabPicker`: reject hidden/inactive tabs while allowing
  // `Visibility::OCCLUDED` (IOv2 in `tab_picker.html` guards against occlusion,
  // and headless/Xvfb windows may report `OCCLUDED`).
  if (!host_tab->IsActivated() || !host_tab->GetContents() ||
      host_tab->GetContents()->GetVisibility() == content::Visibility::HIDDEN) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kLocalNoActiveTab)));
  }
  const bool is_web_mode = IsGlicTabPickerWebModeEnabled();
  if (is_web_mode) {
    content::RenderFrameHost* host_rfh =
        host_tab->GetContents()->GetPrimaryMainFrame();
    if (!host_rfh || !host_rfh->ConsumeTransientUserActivation()) {
      return RespondNow(Error(
          api::glic_private::ToString(ErrorCode::kLocalMissingUserGesture)));
    }
  } else {
    if (!user_gesture() || !render_frame_host()->HasTransientUserActivation()) {
      return RespondNow(Error(
          api::glic_private::ToString(ErrorCode::kLocalMissingUserGesture)));
    }
  }

  base::flat_set<tabs::TabHandle> excluded_tabs(
      session->GetInstanceWebTabHandles());
  excluded_tabs.insert(host_tab->GetHandle());

  const size_t max_pinned =
      static_cast<size_t>(std::max(0, sharing_manager->GetMaxPinnedTabs()));
  const size_t current_pinned = sharing_manager->GetPinnedTabs().size();

  const GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile);

  bool all_valid = true;
  base::flat_set<tabs::TabHandle> seen_handles;
  std::vector<tabs::TabHandle> handles_to_pin;
  handles_to_pin.reserve(std::min(params->tab_ids.size(), max_pinned));

  for (const std::string& tab_id_str : params->tab_ids) {
    std::optional<tabs::TabHandle> parsed =
        event_router
            ? event_router->ResolveOpaqueTabId(validated->first, tab_id_str)
            : std::nullopt;
    if (!parsed.has_value()) {
      all_valid = false;
      continue;
    }
    if (is_web_mode &&
        !event_router->IsWebCandidateSurfaced(validated->first, *parsed)) {
      all_valid = false;
      continue;
    }
    tabs::TabInterface* tab = parsed->Get();
    if (!IsEligibleTabPickerCandidate(profile, excluded_tabs, tab)) {
      all_valid = false;
      continue;
    }
    if (sharing_manager->IsTabPinned(*parsed) ||
        !seen_handles.insert(*parsed).second) {
      continue;
    }
    if (current_pinned + handles_to_pin.size() >= max_pinned) {
      all_valid = false;
      continue;
    }
    handles_to_pin.push_back(*parsed);
  }

  const bool pinned_all =
      handles_to_pin.empty()
          ? all_valid
          : (sharing_manager->PinTabs(
                 handles_to_pin, glic::GlicPinTrigger::kCandidatesToggle) &&
             all_valid);
  return RespondNow(
      ArgumentList(api::glic_private::PinTabs::Results::Create(pinned_all)));
}

GlicPrivateGetPinnedTabsFunction::GlicPrivateGetPinnedTabsFunction() = default;
GlicPrivateGetPinnedTabsFunction::~GlicPrivateGetPinnedTabsFunction() = default;

bool GlicPrivateGetPinnedTabsFunction::AllowsTabPickerSubframe() const {
  return true;
}

ExtensionFunction::ResponseAction GlicPrivateGetPinnedTabsFunction::Run() {
  std::optional<api::glic_private::GetPinnedTabs::Params> params =
      api::glic_private::GetPinnedTabs::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  glic::GlicWebDocumentSession* resolved_session = nullptr;
  if (render_frame_host() != nullptr) {
    auto validated = EnsureValidatedTabPickerSubframeSession(
        profile, render_frame_host(), params->document_id);
    if (!validated.has_value()) {
      return RespondNow(Error(validated.error()));
    }
    resolved_session = validated->second;
  } else {
    auto session =
        GetExistingValidatedGeminiWebSession(profile, params->document_id);
    if (!session.has_value()) {
      return RespondNow(Error(session.error()));
    }
    resolved_session = *session;
  }

  std::vector<api::glic_private::TabData> tabs;
  if (!resolved_session) {
    return RespondNow(
        ArgumentList(api::glic_private::GetPinnedTabs::Results::Create(tabs)));
  }

  glic::GlicSharingManager* sharing_manager =
      resolved_session->sharing_manager();
  if (!sharing_manager) {
    return RespondNow(Error("Sharing manager unavailable."));
  }

  GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile);
  if (!event_router) {
    return RespondNow(Error("Sharing manager unavailable."));
  }

  for (tabs::TabInterface* tab : sharing_manager->GetPinnedTabs()) {
    if (!tab || !glic::IsTabEligibleForGlicContextSharing(tab)) {
      continue;
    }
    std::optional<std::string> opaque_tab_id =
        event_router->GetOrCreateOpaqueTabId(params->document_id,
                                             tab->GetHandle());
    if (!opaque_tab_id.has_value()) {
      continue;
    }
    tabs.push_back(BuildTabSharingTabData(tab, std::move(*opaque_tab_id)));
  }

  return RespondNow(
      ArgumentList(api::glic_private::GetPinnedTabs::Results::Create(tabs)));
}

GlicPrivateGetTabFaviconByIdFunction::GlicPrivateGetTabFaviconByIdFunction() =
    default;
GlicPrivateGetTabFaviconByIdFunction::~GlicPrivateGetTabFaviconByIdFunction() =
    default;

ExtensionFunction::ResponseAction GlicPrivateGetTabFaviconByIdFunction::Run() {
  std::optional<api::glic_private::GetTabFaviconById::Params> params =
      api::glic_private::GetTabFaviconById::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto session =
      GetExistingValidatedGeminiWebSession(profile, params->document_id);
  if (!session.has_value()) {
    return RespondNow(Error(session.error()));
  }

  std::optional<base::UnguessableToken> tab_token =
      base::UnguessableToken::DeserializeFromString(params->tab_id);
  if (!tab_token.has_value()) {
    return RespondNow(Error("Invalid tabId."));
  }

  if (!*session) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kTabNotPinned)));
  }

  glic::GlicSharingManager* sharing_manager = (*session)->sharing_manager();
  if (!sharing_manager) {
    return RespondNow(Error("Sharing manager unavailable."));
  }

  const GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile);
  std::optional<tabs::TabHandle> tab_handle =
      event_router
          ? event_router->ResolveOpaqueTabId(params->document_id, *tab_token)
          : std::nullopt;
  if (!tab_handle.has_value()) {
    return RespondNow(Error("tab-not-pinned"));
  }

  tabs::TabInterface* tab = tab_handle->Get();
  if (!tab || tab->GetProfile() != profile ||
      !sharing_manager->IsTabPinned(*tab_handle)) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kTabNotPinned)));
  }
  if (!glic::IsTabEligibleForGlicContextSharing(tab)) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
  }

  std::optional<std::vector<uint8_t>> png_bytes = EncodeTabFaviconAsPng(tab);
  if (!png_bytes.has_value() || png_bytes->empty()) {
    return RespondNow(WithArguments(base::Value()));
  }

  return RespondNow(ArgumentList(
      api::glic_private::GetTabFaviconById::Results::Create(*png_bytes)));
}

GlicPrivateUnpinTabsFunction::GlicPrivateUnpinTabsFunction() = default;
GlicPrivateUnpinTabsFunction::~GlicPrivateUnpinTabsFunction() = default;

bool GlicPrivateUnpinTabsFunction::AllowsTabPickerSubframe() const {
  return true;
}

ExtensionFunction::ResponseAction GlicPrivateUnpinTabsFunction::Run() {
  std::optional<api::glic_private::UnpinTabs::Params> params =
      api::glic_private::UnpinTabs::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  glic::GlicWebDocumentSession* resolved_session = nullptr;
  if (render_frame_host() != nullptr) {
    auto validated = EnsureValidatedTabPickerSubframeSession(
        profile, render_frame_host(), params->document_id);
    if (!validated.has_value()) {
      return RespondNow(Error(validated.error()));
    }
    resolved_session = validated->second;
  } else {
    auto session =
        EnsureValidatedGeminiWebSession(profile, params->document_id);
    if (!session.has_value()) {
      return RespondNow(Error(session.error()));
    }
    resolved_session = *session;
  }

  glic::GlicSharingManager* sharing_manager =
      resolved_session->sharing_manager();
  if (!sharing_manager) {
    return RespondNow(Error("Sharing manager unavailable."));
  }

  glic::GlicUnpinTrigger trigger = glic::GlicUnpinTrigger::kWebClientUnknown;
  if (params->options) {
    trigger = ConvertUnpinTrigger(params->options->unpin_trigger);
  }

  const GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile);
  bool all_valid = true;
  std::vector<tabs::TabHandle> handles;
  handles.reserve(params->tab_ids.size());
  for (const std::string& tab_id_str : params->tab_ids) {
    std::optional<tabs::TabHandle> parsed =
        event_router
            ? event_router->ResolveOpaqueTabId(params->document_id, tab_id_str)
            : std::nullopt;
    if (!parsed.has_value()) {
      all_valid = false;
      continue;
    }
    handles.push_back(*parsed);
  }

  const bool unpinned_all =
      handles.empty()
          ? all_valid
          : (sharing_manager->UnpinTabs(handles, trigger) && all_valid);
  return RespondNow(ArgumentList(
      api::glic_private::UnpinTabs::Results::Create(unpinned_all)));
}

GlicPrivateUnpinAllTabsFunction::GlicPrivateUnpinAllTabsFunction() = default;
GlicPrivateUnpinAllTabsFunction::~GlicPrivateUnpinAllTabsFunction() = default;

ExtensionFunction::ResponseAction GlicPrivateUnpinAllTabsFunction::Run() {
  std::optional<api::glic_private::UnpinAllTabs::Params> params =
      api::glic_private::UnpinAllTabs::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto session = EnsureValidatedGeminiWebSession(profile, params->document_id);
  if (!session.has_value()) {
    return RespondNow(Error(session.error()));
  }

  if (!(*session)->IsAttached()) {
    return RespondNow(Error("Sharing manager unavailable."));
  }

  glic::GlicUnpinTrigger trigger = glic::GlicUnpinTrigger::kWebClientUnknown;
  if (params->options) {
    trigger = ConvertUnpinTrigger(params->options->unpin_trigger);
  }

  (*session)->UnpinAllTabs(trigger);
  return RespondNow(NoArguments());
}

GlicPrivateGetContextFromTabFunction::RequestSnapshot::RequestSnapshot() =
    default;
GlicPrivateGetContextFromTabFunction::RequestSnapshot::~RequestSnapshot() =
    default;
GlicPrivateGetContextFromTabFunction::RequestSnapshot::RequestSnapshot(
    RequestSnapshot&&) = default;
GlicPrivateGetContextFromTabFunction::RequestSnapshot&
GlicPrivateGetContextFromTabFunction::RequestSnapshot::operator=(
    RequestSnapshot&&) = default;

GlicPrivateGetContextFromTabFunction::GlicPrivateGetContextFromTabFunction() =
    default;
GlicPrivateGetContextFromTabFunction::~GlicPrivateGetContextFromTabFunction() =
    default;

void GlicPrivateGetContextFromTabFunction::OnBrowserContextShutdown() {
  ClearPendingAsyncState();
}

void GlicPrivateGetContextFromTabFunction::ClearPendingAsyncState() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  pending_result_.reset();
  context_fetched_ = false;
  eligibility_loaded_ = false;
  eligibility_api_ = nullptr;
  async_keep_alive_.reset();
}

base::expected<tabs::TabInterface*, std::string>
GlicPrivateGetContextFromTabFunction::ValidatePostAsyncState() const {
  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated_rfh =
      ValidateGeminiWebRenderFrameHost(profile, snapshot_.document_id);
  if (!validated_rfh.has_value()) {
    return base::unexpected(validated_rfh.error());
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager ||
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin) !=
          snapshot_.expected_account_id) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalAccountMismatch));
  }

  glic::GlicWebDocumentSession* session =
      glic::GlicWebDocumentSession::GetForCurrentDocument(*validated_rfh);
  if (!session || !session->IsAttached() ||
      session->instance_id() != snapshot_.expected_instance_id) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalNoActiveTab));
  }

  glic::GlicSharingManager* sharing_manager = session->sharing_manager();
  const GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile);
  tabs::TabInterface* tab = snapshot_.tab_handle.Get();
  if (!sharing_manager || !event_router ||
      event_router->ResolveOpaqueTabId(
          snapshot_.document_id, snapshot_.tab_token) != snapshot_.tab_handle ||
      !tab || tab->GetProfile() != profile ||
      !sharing_manager->IsTabPinned(snapshot_.tab_handle)) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kTabNotPinned));
  }
  if (!glic::IsTabEligibleForGlicContextSharing(tab)) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kTabNotEligible));
  }

  content::WebContents* contents = tab->GetContents();
  if (!contents || contents->WasDiscarded()) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kTabEligibilityUnknown));
  }
  if (const auto* helper = tabs::PageContextEligibilityHelper::From(tab);
      helper &&
      helper->IsPageContextEligible() !=
          optimization_guide::PageContextEligibilityStatus::kEligible) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kTabEligibilityUnknown));
  }

  content::RenderFrameHost* current_rfh = contents->GetPrimaryMainFrame();
  if (!current_rfh ||
      snapshot_.expected_document.AsRenderFrameHostIfValid() != current_rfh) {
    return base::unexpected("web contents changed");
  }
  const GURL current_url = contents->GetLastCommittedURL();
  const url::Origin initial_origin =
      url::Origin::Create(glic::UnwrapEmbeddedOriginUrl(snapshot_.initial_url));
  const url::Origin current_origin =
      url::Origin::Create(glic::UnwrapEmbeddedOriginUrl(current_url));
  const bool same_origin_or_url =
      current_url == snapshot_.initial_url ||
      (!initial_origin.opaque() &&
       initial_origin.IsSameOriginWith(current_origin));
  if (!same_origin_or_url) {
    return base::unexpected("web contents changed");
  }
  if (!glic::IsUrlEligibleForGlicContextSharing(current_url)) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kTabNotEligible));
  }

  return tab;
}

ExtensionFunction::ResponseAction GlicPrivateGetContextFromTabFunction::Run() {
  std::optional<api::glic_private::GetContextFromTab::Params> params =
      api::glic_private::GetContextFromTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto session = EnsureValidatedGeminiWebSession(profile, params->document_id);
  if (!session.has_value()) {
    return RespondNow(Error(session.error()));
  }

  glic::GlicSharingManager* sharing_manager = (*session)->sharing_manager();
  std::optional<glic::InstanceId> instance_id = (*session)->instance_id();
  if (!sharing_manager || !instance_id.has_value()) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kLocalNoActiveTab)));
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  const CoreAccountId primary_account_id =
      identity_manager
          ? identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin)
          : CoreAccountId();
  if (primary_account_id.empty()) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kLocalAccountMismatch)));
  }

  std::optional<base::UnguessableToken> tab_token =
      base::UnguessableToken::DeserializeFromString(params->tab_id);
  if (!tab_token.has_value()) {
    return RespondNow(Error("Invalid tabId."));
  }

  const GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile);
  std::optional<tabs::TabHandle> tab_handle =
      event_router
          ? event_router->ResolveOpaqueTabId(params->document_id, *tab_token)
          : std::nullopt;
  if (!tab_handle.has_value()) {
    return RespondNow(Error("tab-not-pinned"));
  }

  tabs::TabInterface* tab = tab_handle->Get();
  if (!tab || tab->GetProfile() != profile ||
      !sharing_manager->IsTabPinned(*tab_handle)) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kTabNotPinned)));
  }
  content::WebContents* contents = tab->GetContents();
  if (!contents || !glic::IsTabValidForSharing(contents) ||
      !glic::IsTabEligibleForGlicContextSharing(tab)) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
  }
  if (contents->WasDiscarded()) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kTabEligibilityUnknown)));
  }
  if (const auto* helper = tabs::PageContextEligibilityHelper::From(tab);
      helper &&
      helper->IsPageContextEligible() !=
          optimization_guide::PageContextEligibilityStatus::kEligible) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kTabEligibilityUnknown)));
  }

  content::RenderFrameHost* main_rfh = contents->GetPrimaryMainFrame();
  if (!main_rfh || !main_rfh->IsRenderFrameLive()) {
    return RespondNow(Error("web contents changed"));
  }

  snapshot_.document_id = params->document_id;
  snapshot_.expected_instance_id = *instance_id;
  snapshot_.expected_account_id = primary_account_id;
  snapshot_.tab_handle = *tab_handle;
  snapshot_.tab_token = *tab_token;
  snapshot_.expected_document = main_rfh->GetWeakDocumentPtr();
  snapshot_.initial_url = contents->GetLastCommittedURL();
  snapshot_.include_annotated_page_content =
      params->options ? params->options->annotated_page_content.value_or(true)
                      : true;

  const uint32_t requested_max_meta_tags = static_cast<uint32_t>(std::max(
      0, params->options ? params->options->max_meta_tags.value_or(0) : 0));

  glic::mojom::TabContextOptions options;
  options.annotated_page_content = true;
  options.max_meta_tags = std::max<uint32_t>(
      requested_max_meta_tags, glic::kMinGlicSharingEligibilityMetaTags);

  async_keep_alive_ = this;
  // Load `PageContextEligibility` in parallel with APC extraction to avoid
  // serializing thread-pool init behind renderer IPC. Guard `GetAsync` with a
  // `ScopedClosureRunner` so a silently dropped callback fails closed instead
  // of being conflated with a null (unavailable) library pointer, and guard
  // `GetContextFromTab` with default-invoke so `async_keep_alive_` never leaks.
  base::ScopedClosureRunner drop_guard(
      base::BindOnce(&GlicPrivateGetContextFromTabFunction::
                         OnPageContextEligibilityCallbackDropped,
                     weak_ptr_factory_.GetWeakPtr()));
  optimization_guide::PageContextEligibility::GetAsync(base::BindOnce(
      [](base::WeakPtr<GlicPrivateGetContextFromTabFunction> self,
         base::ScopedClosureRunner guard,
         optimization_guide::PageContextEligibility* eligibility_api) {
        guard.ReplaceClosure(base::DoNothing());
        if (self) {
          self->OnPageContextEligibilityLoaded(eligibility_api);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), std::move(drop_guard)));
  (*session)->GetContextFromTab(
      *tab_handle, options,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(
              &GlicPrivateGetContextFromTabFunction::OnContextFetched,
              weak_ptr_factory_.GetWeakPtr()),
          base::unexpected(glic::GlicGetContextError{
              glic::GlicGetContextFromTabError::kUnknown,
              "Context fetch aborted."})));
  return did_respond() ? AlreadyResponded() : RespondLater();
}

namespace {

GlicPrivateGetContextFromTabFunction::ContextFetchedPauseCallback&
GetContextFetchedPauseCallback() {
  static base::NoDestructor<
      GlicPrivateGetContextFromTabFunction::ContextFetchedPauseCallback>
      callback;
  return *callback;
}

}  // namespace

// static
base::AutoReset<
    GlicPrivateGetContextFromTabFunction::ContextFetchedPauseCallback>
GlicPrivateGetContextFromTabFunction::
    SetOnBeforeContextFetchedValidationForTesting(
        ContextFetchedPauseCallback callback) {
  return base::AutoReset<ContextFetchedPauseCallback>(
      &GetContextFetchedPauseCallback(), std::move(callback));
}

void GlicPrivateGetContextFromTabFunction::OnContextFetched(
    glic::GlicGetContextResult result) {
  scoped_refptr<GlicPrivateGetContextFromTabFunction> keep_alive(this);
  if (!browser_context() || browser_context()->ShutdownStarted()) {
    ClearPendingAsyncState();
    return;
  }

  // Check transport/fetch errors before `ValidatePostAsyncState()` so a
  // synchronous default-invoke during `GlicWebDocumentSession` teardown never
  // re-enters `GetForCurrentDocument()`.
  if (!result.has_value()) {
    ClearPendingAsyncState();
    Respond(Error(result.error().message));
    return;
  }
  if (!result.value() || result.value()->is_error_reason()) {
    ClearPendingAsyncState();
    Respond(Error(result.value() ? result.value()->get_error_reason()
                                 : "Empty context result."));
    return;
  }

  if (auto& pause_callback = GetContextFetchedPauseCallback(); pause_callback) {
    pause_callback.Run(base::BindOnce(
        &GlicPrivateGetContextFromTabFunction::ContinueOnContextFetched,
        weak_ptr_factory_.GetWeakPtr(), std::move(result)));
    return;
  }
  ContinueOnContextFetched(std::move(result));
}

void GlicPrivateGetContextFromTabFunction::ContinueOnContextFetched(
    glic::GlicGetContextResult result) {
  scoped_refptr<GlicPrivateGetContextFromTabFunction> keep_alive(this);
  if (!browser_context() || browser_context()->ShutdownStarted()) {
    ClearPendingAsyncState();
    return;
  }

  auto validated_tab = ValidatePostAsyncState();
  if (!validated_tab.has_value()) {
    ClearPendingAsyncState();
    Respond(Error(validated_tab.error()));
    return;
  }

  pending_result_ = std::move(result);
  context_fetched_ = true;
  MaybeCompleteRequest();
}

void GlicPrivateGetContextFromTabFunction::OnPageContextEligibilityLoaded(
    optimization_guide::PageContextEligibility* eligibility_api) {
  scoped_refptr<GlicPrivateGetContextFromTabFunction> keep_alive(this);
  if (!browser_context() || browser_context()->ShutdownStarted()) {
    ClearPendingAsyncState();
    return;
  }
  eligibility_api_ = eligibility_api;
  eligibility_loaded_ = true;
  MaybeCompleteRequest();
}

void GlicPrivateGetContextFromTabFunction::
    OnPageContextEligibilityCallbackDropped() {
  scoped_refptr<GlicPrivateGetContextFromTabFunction> keep_alive(this);
  if (!browser_context() || browser_context()->ShutdownStarted()) {
    ClearPendingAsyncState();
    return;
  }
  ClearPendingAsyncState();
  Respond(Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
}

void GlicPrivateGetContextFromTabFunction::MaybeCompleteRequest() {
  if (!context_fetched_ || !eligibility_loaded_) {
    return;
  }

  scoped_refptr<GlicPrivateGetContextFromTabFunction> keep_alive =
      std::move(async_keep_alive_);
  std::optional<glic::GlicGetContextResult> result = std::move(pending_result_);
  optimization_guide::PageContextEligibility* eligibility_api =
      eligibility_api_;
  ClearPendingAsyncState();

  auto validated_tab = ValidatePostAsyncState();
  if (!validated_tab.has_value()) {
    Respond(Error(validated_tab.error()));
    return;
  }
  tabs::TabInterface* tab = *validated_tab;

  if (!result.has_value() || !result->value() ||
      !result->value()->is_tab_context()) {
    Respond(Error("Empty tab context."));
    return;
  }
  const glic::mojom::TabContextResultPtr& tab_context =
      result->value()->get_tab_context();
  if (!tab_context) {
    Respond(Error("Empty tab context."));
    return;
  }

  if (tab_context->tab_data &&
      !glic::IsUrlEligibleForGlicContextSharing(tab_context->tab_data->url)) {
    Respond(Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
    return;
  }

  const GURL current_url = tab->GetContents()->GetLastCommittedURL();
  const blink::mojom::PageMetadata* apc_metadata =
      (tab_context->annotated_page_data &&
       tab_context->annotated_page_data->metadata)
          ? tab_context->annotated_page_data->metadata.get()
          : nullptr;
  const GURL unwrapped_current = glic::UnwrapEmbeddedOriginUrl(current_url);
  if (!apc_metadata && unwrapped_current.SchemeIsHTTPOrHTTPS()) {
    Respond(Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
    return;
  }

  if (eligibility_api && tab->GetContents() &&
      tab->GetContents()->GetPrimaryMainFrame()) {
    const std::vector<optimization_guide::FrameUrl> frame_urls =
        glic::CollectFrameUrlsForPageEligibility(tab->GetContents(),
                                                 apc_metadata);
    if (optimization_guide::CheckPageEligibility(frame_urls, eligibility_api)
            .status == optimization_guide::PageEligibility::kIneligible) {
      Respond(Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
      return;
    }
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  const std::string primary_email =
      identity_manager
          ? identity_manager
                ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
                .email
          : std::string();

  if (!glic::IsExtractedPageContextEligibleForGlicSharing(
          current_url, primary_email, apc_metadata, eligibility_api)) {
    Respond(Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
    return;
  }

  api::glic_private::TabContextResult out;
  out.tab_data = BuildTabSharingTabData(tab, snapshot_.tab_token.ToString());
  if (snapshot_.include_annotated_page_content &&
      tab_context->annotated_page_data &&
      tab_context->annotated_page_data->annotated_page_content.has_value()) {
    std::optional<optimization_guide::proto::AnnotatedPageContent> apc_proto =
        tab_context->annotated_page_data->annotated_page_content
            ->As<optimization_guide::proto::AnnotatedPageContent>();
    if (apc_proto.has_value()) {
      std::string serialized;
      if (apc_proto->SerializeToString(&serialized) && !serialized.empty()) {
        api::glic_private::AnnotatedPageData apc_data;
        apc_data.annotated_page_content =
            std::vector<uint8_t>(serialized.begin(), serialized.end());
        out.annotated_page_data = std::move(apc_data);
      }
    }
  }

  Respond(
      ArgumentList(api::glic_private::GetContextFromTab::Results::Create(out)));
}

}  // namespace extensions
