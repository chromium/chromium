// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_private_util.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/common/extensions/extension_constants.h"
#include "components/contextual_tasks/public/account_utils.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/android/tab_favicon.h"
#else
#include "components/favicon/content/content_favicon_driver.h"
#endif

namespace extensions {

base::expected<content::RenderFrameHost*, std::string>
ValidateGeminiWebRenderFrameHost(Profile* profile,
                                 const std::string& document_id) {
  using api::glic_private::ErrorCode;
  if (!profile || profile->IsOffTheRecord() || profile->ShutdownStarted()) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalGlicNotEnabled));
  }

  ExtensionApiFrameIdMap::DocumentId parsed_doc_id =
      ExtensionApiFrameIdMap::DocumentIdFromString(document_id);
  if (!parsed_doc_id) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalInvalidDocumentId));
  }

  content::RenderFrameHost* rfh =
      ExtensionApiFrameIdMap::Get()->GetRenderFrameHostByDocumentId(
          parsed_doc_id);
  if (!rfh || !rfh->IsInPrimaryMainFrame() || !rfh->IsActive() ||
      !rfh->IsRenderFrameLive() || rfh->GetParentOrOuterDocument() != nullptr) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalInvalidDocumentId));
  }

  if (Profile::FromBrowserContext(rfh->GetBrowserContext()) != profile) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalInvalidDocumentId));
  }

  if (!glic::IsGeminiOrigin(rfh->GetLastCommittedOrigin())) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalInvalidDocumentId));
  }

  if (!glic::GetGlicProviderSpec(profile).SupportsFeature(
          glic::GlicFeature::kGooglePageInvocation)) {
    return base::unexpected(api::glic_private::ToString(
        ErrorCode::kLocalGlicAccessFromPageDisabled));
  }

  // TODO(b/594410449): Check tab-sharing-specific consent once the consent
  // showing and acceptance flow is defined.
  if (!glic::GlicEnabling::IsEnabledAndConsentForProfile(profile)) {
    return base::unexpected(api::glic_private::ToString(
        ErrorCode::kLocalGlicNotEnabledAndConsented));
  }

  if (!glic::GlicEnabling::IsReadyForProfile(profile)) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalGlicNotReady));
  }

  content::WebContents* contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!contents || !tabs::TabInterface::MaybeGetFromContents(contents)) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalNoActiveTab));
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin) ||
      !contextual_tasks::IsUrlForPrimaryAccount(identity_manager,
                                                rfh->GetLastCommittedURL())) {
    return base::unexpected(
        api::glic_private::ToString(ErrorCode::kLocalAccountMismatch));
  }

  return rfh;
}

base::expected<glic::GlicWebDocumentSession*, std::string>
EnsureValidatedGeminiWebSession(Profile* profile,
                                const std::string& document_id) {
  return EnsureValidatedGeminiWebSession(profile, document_id, std::nullopt);
}

base::expected<glic::GlicWebDocumentSession*, std::string>
EnsureValidatedGeminiWebSession(
    Profile* profile,
    const std::string& document_id,
    const std::optional<std::string>& initial_conversation_id) {
  auto validated_rfh = ValidateGeminiWebRenderFrameHost(profile, document_id);
  if (!validated_rfh.has_value()) {
    return base::unexpected(validated_rfh.error());
  }

  glic::GlicWebDocumentSession* session =
      glic::GlicWebDocumentSession::EnsureForCurrentDocument(
          *validated_rfh, initial_conversation_id);
  if (!session || !session->IsAttached()) {
    return base::unexpected(api::glic_private::ToString(
        api::glic_private::ErrorCode::kLocalNoActiveTab));
  }

  if (GlicPrivateTabSharingEventRouter* event_router =
          GlicPrivateTabSharingEventRouter::Get(profile)) {
    event_router->ObserveDocumentSession(document_id, *session);
  }

  return session;
}

base::expected<glic::GlicWebDocumentSession*, std::string>
GetExistingValidatedGeminiWebSession(Profile* profile,
                                     const std::string& document_id) {
  auto validated_rfh = ValidateGeminiWebRenderFrameHost(profile, document_id);
  if (!validated_rfh.has_value()) {
    return base::unexpected(validated_rfh.error());
  }

  glic::GlicWebDocumentSession* session =
      glic::GlicWebDocumentSession::GetForCurrentDocument(*validated_rfh);
  if (!session || !session->IsAttached()) {
    return nullptr;
  }

  if (GlicPrivateTabSharingEventRouter* event_router =
          GlicPrivateTabSharingEventRouter::Get(profile)) {
    event_router->ObserveDocumentSession(document_id, *session);
  }

  return session;
}

bool IsValidGlicTabPickerSubframe(Profile* profile,
                                  content::RenderFrameHost* rfh) {
  if (!profile || profile->IsOffTheRecord() || profile->ShutdownStarted() ||
      !rfh || !rfh->IsActive() || !rfh->IsRenderFrameLive() ||
      Profile::FromBrowserContext(rfh->GetBrowserContext()) != profile) {
    return false;
  }

  const ExtensionRegistry* registry = ExtensionRegistry::Get(profile);
  const Extension* extension = registry
                                   ? registry->enabled_extensions().GetByID(
                                         extension_misc::kGlicExtensionId)
                                   : nullptr;
  if (!extension || !Manifest::IsComponentLocation(extension->location())) {
    return false;
  }

  const GURL& url = rfh->GetLastCommittedURL();
  const url::Origin& origin = rfh->GetLastCommittedOrigin();
  if (!url.SchemeIs(kExtensionScheme) ||
      url.host() != extension_misc::kGlicExtensionId ||
      url.path() != "/tab_picker.html" || origin.scheme() != kExtensionScheme ||
      origin.host() != extension_misc::kGlicExtensionId) {
    return false;
  }

  content::RenderFrameHost* parent_rfh = rfh->GetParent();
  return parent_rfh && parent_rfh == rfh->GetParentOrOuterDocument() &&
         parent_rfh == rfh->GetOutermostMainFrame() &&
         parent_rfh->IsInPrimaryMainFrame() &&
         glic::IsGeminiOrigin(parent_rfh->GetLastCommittedOrigin());
}
std::string GetExplicitTabTitle(tabs::TabInterface* tab) {
  // Read strictly an explicit page/WebUI title—never `WebContents::GetTitle()`
  // or `TabInterface::GetTitle()`, which delegate to
  // `NavigationEntryImpl::GetTitleForDisplay()` and format the full URL + query
  // string whenever `<title>` is absent or has not yet been parsed.
  std::u16string title_u16;
  if (content::WebContents* contents = tab ? tab->GetContents() : nullptr) {
    if (content::RenderFrameHost* rfh = contents->GetPrimaryMainFrame();
        rfh && rfh->GetWebUI() &&
        !rfh->GetWebUI()->GetOverriddenTitle().empty()) {
      title_u16 = rfh->GetWebUI()->GetOverriddenTitle();
    } else if (content::NavigationEntry* entry =
                   contents->GetController().GetLastCommittedEntry()) {
      title_u16 = entry->GetTitle();
    }
  }
  base::TrimWhitespace(title_u16, base::TRIM_ALL, &title_u16);
  return base::UTF16ToUTF8(title_u16);
}

api::glic_private::TabData BuildTabSharingTabData(tabs::TabInterface* tab,
                                                  std::string opaque_tab_id) {
  api::glic_private::TabData data;
  if (!tab) {
    return data;
  }
  data.tab_id = std::move(opaque_tab_id);
  std::string utf8_title = GetExplicitTabTitle(tab);
  if (!utf8_title.empty()) {
    data.title = std::move(utf8_title);
  }
  return data;
}

OpaqueTabIdMap::OpaqueTabIdMap() : OpaqueTabIdMap(kDefaultMaxEntries) {}

OpaqueTabIdMap::OpaqueTabIdMap(size_t max_entries) : max_entries_(max_entries) {
  CHECK_GT(max_entries_, 0u);
}

OpaqueTabIdMap::~OpaqueTabIdMap() = default;

base::UnguessableToken OpaqueTabIdMap::GetOrCreate(
    tabs::TabHandle handle,
    base::FunctionRef<base::flat_set<tabs::TabHandle>()> get_protected_handles,
    base::FunctionRef<bool(tabs::TabHandle)> is_tab_live) {
  CHECK(handle != tabs::TabHandle::Null());
  if (auto it = handle_to_entry_.find(handle); it != handle_to_entry_.end()) {
    it->second.last_used_seq = ++next_seq_;
    return it->second.token;
  }

  if (handle_to_entry_.size() >= max_entries_) {
    Prune(get_protected_handles(), is_tab_live);
  }

  base::UnguessableToken token;
  do {
    token = base::UnguessableToken::Create();
  } while (token_to_handle_.contains(token));

  handle_to_entry_.emplace(handle,
                           Entry{.token = token, .last_used_seq = ++next_seq_});
  token_to_handle_.emplace(token, handle);
  DCHECK_EQ(handle_to_entry_.size(), token_to_handle_.size());
  return token;
}

std::optional<base::UnguessableToken> OpaqueTabIdMap::FindToken(
    tabs::TabHandle handle) const {
  auto it = handle_to_entry_.find(handle);
  if (it == handle_to_entry_.end()) {
    return std::nullopt;
  }
  return it->second.token;
}

std::optional<tabs::TabHandle> OpaqueTabIdMap::Resolve(
    const base::UnguessableToken& token) const {
  if (token.is_empty()) {
    return std::nullopt;
  }
  auto it = token_to_handle_.find(token);
  if (it == token_to_handle_.end()) {
    return std::nullopt;
  }
  return it->second;
}

std::optional<tabs::TabHandle> OpaqueTabIdMap::Resolve(
    std::string_view serialized_token) const {
  std::optional<base::UnguessableToken> token =
      base::UnguessableToken::DeserializeFromString(serialized_token);
  if (!token.has_value()) {
    return std::nullopt;
  }
  return Resolve(*token);
}

void OpaqueTabIdMap::Clear() {
  handle_to_entry_.clear();
  token_to_handle_.clear();
  next_seq_ = 0;
}

void OpaqueTabIdMap::Prune(
    const base::flat_set<tabs::TabHandle>& protected_handles,
    base::FunctionRef<bool(tabs::TabHandle)> is_tab_live) {
  // Pass 1: drop closed unprotected tabs in a single compaction pass.
  const size_t erased_closed =
      base::EraseIf(handle_to_entry_, [&](const auto& kv) {
        return !protected_handles.contains(kv.first) && !is_tab_live(kv.first);
      });
  if (erased_closed > 0) {
    base::EraseIf(token_to_handle_, [&](const auto& kv) {
      return !handle_to_entry_.contains(kv.second);
    });
  }

  // Pass 2: if still at/over `max_entries_`, evict oldest unprotected entries
  // by `last_used_seq` until below cap (preserving all protected handles).
  if (handle_to_entry_.size() == max_entries_) {
    // Steady-state fast path: evict the single oldest unprotected entry with
    // zero heap allocations.
    auto oldest_it = handle_to_entry_.end();
    for (auto it = handle_to_entry_.begin(); it != handle_to_entry_.end();
         ++it) {
      if (protected_handles.contains(it->first)) {
        continue;
      }
      if (oldest_it == handle_to_entry_.end() ||
          it->second.last_used_seq < oldest_it->second.last_used_seq) {
        oldest_it = it;
      }
    }
    if (oldest_it != handle_to_entry_.end()) {
      token_to_handle_.erase(oldest_it->second.token);
      handle_to_entry_.erase(oldest_it);
    }
  } else if (handle_to_entry_.size() > max_entries_) {
    // Overflow drain path (after a prior insert while all entries were
    // protected): evict enough oldest unprotected entries to drop below cap.
    std::vector<std::pair<uint64_t, tabs::TabHandle>> candidates;
    candidates.reserve(handle_to_entry_.size());
    for (const auto& [handle, entry] : handle_to_entry_) {
      if (!protected_handles.contains(handle)) {
        candidates.emplace_back(entry.last_used_seq, handle);
      }
    }
    const size_t target_size = max_entries_ - 1;
    const size_t num_to_evict =
        std::min(candidates.size(), handle_to_entry_.size() - target_size);
    if (num_to_evict > 0) {
      if (num_to_evict < candidates.size()) {
        std::ranges::nth_element(candidates, candidates.begin() + num_to_evict,
                                 {},
                                 &std::pair<uint64_t, tabs::TabHandle>::first);
      }
      std::vector<tabs::TabHandle> evict_handles;
      evict_handles.reserve(num_to_evict);
      for (size_t i = 0; i < num_to_evict; ++i) {
        evict_handles.push_back(candidates[i].second);
      }
      base::flat_set<tabs::TabHandle> evict_set(std::move(evict_handles));
      base::EraseIf(handle_to_entry_, [&](const auto& kv) {
        return evict_set.contains(kv.first);
      });
      base::EraseIf(token_to_handle_, [&](const auto& kv) {
        return evict_set.contains(kv.second);
      });
    }
  }
  DCHECK_EQ(handle_to_entry_.size(), token_to_handle_.size());
}

std::optional<std::vector<uint8_t>> EncodeTabFaviconAsPng(
    tabs::TabInterface* tab) {
  if (!tab) {
    return std::nullopt;
  }
#if BUILDFLAG(IS_ANDROID)
  TabAndroid* tab_android = TabAndroid::FromTabHandle(tab->GetHandle());
  if (!tab_android) {
    return std::nullopt;
  }
  SkBitmap favicon = TabFavicon::GetBitmapForTab(tab_android);
  if (favicon.empty() || favicon.drawsNothing()) {
    return std::nullopt;
  }
  return gfx::PNGCodec::EncodeBGRASkBitmap(favicon,
                                           /*discard_transparency=*/false);
#else
  if (!tab->GetContents()) {
    return std::nullopt;
  }
  auto* favicon_driver =
      favicon::ContentFaviconDriver::FromWebContents(tab->GetContents());
  if (!favicon_driver || !favicon_driver->FaviconIsValid()) {
    return std::nullopt;
  }
  gfx::Image image = favicon_driver->GetFavicon();
  if (image.IsEmpty()) {
    return std::nullopt;
  }
  SkBitmap favicon = image.ToImageSkia()->GetRepresentation(2.0f).GetBitmap();
  if (favicon.empty() || favicon.drawsNothing()) {
    return std::nullopt;
  }
  return gfx::PNGCodec::EncodeBGRASkBitmap(favicon,
                                           /*discard_transparency=*/false);
#endif
}

std::u16string NormalizePinCandidatesQuery(std::string_view raw_utf8_query,
                                           size_t max_utf16_length) {
  if (raw_utf8_query.empty() || max_utf16_length == 0) {
    return {};
  }
  // Strip leading ASCII whitespace and cap raw UTF-8 bytes before UTF-16
  // conversion so an oversized page payload is never fully converted on the UI
  // thread. Each UTF-16 code unit takes at most 3 UTF-8 bytes (4 bytes for a
  // surrogate pair of 2 code units), plus a small margin for leading/trailing
  // Unicode whitespace.
  std::string_view trimmed_ascii =
      base::TrimWhitespaceASCII(raw_utf8_query, base::TRIM_LEADING);
  const size_t max_raw_utf8_bytes = max_utf16_length * 4 + 64;
  if (trimmed_ascii.size() > max_raw_utf8_bytes) {
    trimmed_ascii =
        base::TruncateUTF8ToByteSize(trimmed_ascii, max_raw_utf8_bytes);
  }
  std::u16string query;
  base::TrimWhitespace(base::UTF8ToUTF16(trimmed_ascii), base::TRIM_ALL,
                       &query);
  if (query.size() > max_utf16_length) {
    size_t len = max_utf16_length;
    // Avoid splitting a UTF-16 surrogate pair.
    if (len > 0 && query[len - 1] >= 0xD800 && query[len - 1] <= 0xDBFF) {
      --len;
    }
    query.resize(len);
    base::TrimWhitespace(query, base::TRIM_TRAILING, &query);
  }
  return query;
}

size_t ClampPinCandidateLimit(std::optional<int> requested, bool is_web_mode) {
  constexpr int kIframeMaxPinCandidates = 50;
  constexpr int kWebMaxPinCandidates = 5;

  const int hard_cap =
      is_web_mode ? kWebMaxPinCandidates : kIframeMaxPinCandidates;
  if (!requested.has_value()) {
    return static_cast<size_t>(hard_cap);
  }
  return static_cast<size_t>(std::clamp(*requested, 1, hard_cap));
}

glic::GlicUnpinTrigger ConvertUnpinTrigger(
    api::glic_private::UnpinTrigger trigger) {
  switch (trigger) {
    case api::glic_private::UnpinTrigger::kCandidatesToggle:
      return glic::GlicUnpinTrigger::kCandidatesToggle;
    case api::glic_private::UnpinTrigger::kChip:
      return glic::GlicUnpinTrigger::kChip;
    case api::glic_private::UnpinTrigger::kActuation:
      return glic::GlicUnpinTrigger::kActuation;
    case api::glic_private::UnpinTrigger::kWebClientUnknown:
    case api::glic_private::UnpinTrigger::kNone:
      return glic::GlicUnpinTrigger::kWebClientUnknown;
  }
}

}  // namespace extensions
