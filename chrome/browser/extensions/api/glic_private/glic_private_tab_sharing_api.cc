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
#include "base/values.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_util.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_sharing_manager_tab_picker_model.h"
#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_tab_picker_modal.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/glic_private.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/base/proto_wrapper.h"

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
    if (tab) {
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

GlicPrivateGetContextFromTabFunction::GlicPrivateGetContextFromTabFunction() =
    default;
GlicPrivateGetContextFromTabFunction::~GlicPrivateGetContextFromTabFunction() =
    default;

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
  if (!tab->GetContents() || !glic::IsTabValidForSharing(tab->GetContents())) {
    return RespondNow(
        Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
  }

  glic::mojom::TabContextOptions options;
  options.annotated_page_content =
      params->options ? params->options->annotated_page_content.value_or(true)
                      : true;
  options.max_meta_tags = static_cast<uint32_t>(std::max(
      0, params->options ? params->options->max_meta_tags.value_or(0) : 0));

  (*session)->GetContextFromTab(
      *tab_handle, options,
      base::BindOnce(&GlicPrivateGetContextFromTabFunction::OnContextFetched,
                     base::RetainedRef(this), params->document_id, *instance_id,
                     *tab_handle));
  return did_respond() ? AlreadyResponded() : RespondLater();
}

void GlicPrivateGetContextFromTabFunction::OnContextFetched(
    std::string document_id,
    glic::InstanceId expected_instance_id,
    tabs::TabHandle tab_handle,
    glic::GlicGetContextResult result) {
  if (!browser_context() || browser_context()->ShutdownStarted()) {
    return;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated_rfh = ValidateGeminiWebRenderFrameHost(profile, document_id);
  if (!validated_rfh.has_value()) {
    Respond(Error(validated_rfh.error()));
    return;
  }

  glic::GlicWebDocumentSession* session =
      glic::GlicWebDocumentSession::GetForCurrentDocument(*validated_rfh);
  if (!session || !session->IsAttached() ||
      session->instance_id() != expected_instance_id) {
    Respond(Error(api::glic_private::ToString(ErrorCode::kLocalNoActiveTab)));
    return;
  }

  glic::GlicSharingManager* sharing_manager = session->sharing_manager();
  tabs::TabInterface* tab = tab_handle.Get();
  if (!sharing_manager || !tab || tab->GetProfile() != profile ||
      !sharing_manager->IsTabPinned(tab_handle)) {
    Respond(Error(api::glic_private::ToString(ErrorCode::kTabNotPinned)));
    return;
  }
  if (!tab->GetContents() || !glic::IsTabValidForSharing(tab->GetContents())) {
    Respond(Error(api::glic_private::ToString(ErrorCode::kTabNotEligible)));
    return;
  }

  if (!result.has_value()) {
    Respond(Error(result.error().message));
    return;
  }
  if (!result.value() || result.value()->is_error_reason()) {
    Respond(Error(result.value() ? result.value()->get_error_reason()
                                 : "Empty context result."));
    return;
  }

  const glic::mojom::TabContextResultPtr& tab_context =
      result.value()->get_tab_context();
  if (!tab_context) {
    Respond(Error("Empty tab context."));
    return;
  }

  api::glic_private::TabContextResult out;
  out.tab_data = BuildTabSharingTabData(tab);
  if (tab_context->annotated_page_data &&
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
