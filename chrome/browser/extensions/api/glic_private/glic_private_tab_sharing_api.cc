// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_api.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/values.h"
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
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/extensions/api/glic_private.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "url/origin.h"

namespace extensions {

using api::glic_private::ErrorCode;

GlicPrivateOpenPinnedTabPickerFunction::
    GlicPrivateOpenPinnedTabPickerFunction() = default;
GlicPrivateOpenPinnedTabPickerFunction::
    ~GlicPrivateOpenPinnedTabPickerFunction() = default;

ExtensionFunction::ResponseAction
GlicPrivateOpenPinnedTabPickerFunction::Run() {
  std::optional<api::glic_private::OpenPinnedTabPicker::Params> params =
      api::glic_private::OpenPinnedTabPicker::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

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

GlicPrivateGetPinnedTabsFunction::GlicPrivateGetPinnedTabsFunction() = default;
GlicPrivateGetPinnedTabsFunction::~GlicPrivateGetPinnedTabsFunction() = default;

ExtensionFunction::ResponseAction GlicPrivateGetPinnedTabsFunction::Run() {
  std::optional<api::glic_private::GetPinnedTabs::Params> params =
      api::glic_private::GetPinnedTabs::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto session =
      GetExistingValidatedGeminiWebSession(profile, params->document_id);
  if (!session.has_value()) {
    return RespondNow(Error(session.error()));
  }

  std::vector<api::glic_private::TabData> tabs;
  if (!*session) {
    return RespondNow(
        ArgumentList(api::glic_private::GetPinnedTabs::Results::Create(tabs)));
  }

  glic::GlicSharingManager* sharing_manager = (*session)->sharing_manager();
  if (!sharing_manager) {
    return RespondNow(Error("Sharing manager unavailable."));
  }

  for (tabs::TabInterface* tab : sharing_manager->GetPinnedTabs()) {
    if (tab && glic::IsTabEligibleForGlicContextSharing(tab)) {
      tabs.push_back(BuildTabSharingTabData(tab));
    }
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

  std::optional<tabs::TabHandle> tab_handle =
      ParseTabHandleFromString(params->tab_id);
  if (!tab_handle.has_value()) {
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

ExtensionFunction::ResponseAction GlicPrivateUnpinTabsFunction::Run() {
  std::optional<api::glic_private::UnpinTabs::Params> params =
      api::glic_private::UnpinTabs::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto session = EnsureValidatedGeminiWebSession(profile, params->document_id);
  if (!session.has_value()) {
    return RespondNow(Error(session.error()));
  }

  glic::GlicSharingManager* sharing_manager = (*session)->sharing_manager();
  if (!sharing_manager) {
    return RespondNow(Error("Sharing manager unavailable."));
  }

  glic::GlicUnpinTrigger trigger = glic::GlicUnpinTrigger::kWebClientUnknown;
  if (params->options) {
    trigger = ConvertUnpinTrigger(params->options->unpin_trigger);
  }

  bool all_valid = true;
  std::vector<tabs::TabHandle> handles;
  handles.reserve(params->tab_ids.size());
  for (const std::string& tab_id_str : params->tab_ids) {
    std::optional<tabs::TabHandle> parsed =
        ParseTabHandleFromString(tab_id_str);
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
  tabs::TabInterface* tab = snapshot_.tab_handle.Get();
  if (!sharing_manager || !tab || tab->GetProfile() != profile ||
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

  std::optional<tabs::TabHandle> tab_handle =
      ParseTabHandleFromString(params->tab_id);
  if (!tab_handle.has_value()) {
    return RespondNow(Error("Invalid tabId."));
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
  out.tab_data = BuildTabSharingTabData(tab);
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
