// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_extension_service_worker_handler.h"

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/profiles/profile.h"
#include "components/contextual_tasks/public/features.h"
#include "components/omnibox/common/logger.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/service_worker_external_request_timeout_type.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/activity.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/service_worker/service_worker_keepalive.h"
#include "extensions/common/constants.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace contextual_tasks {

namespace {

constexpr size_t kMaxSearchMessageBytes = 1024 * 1024;
constexpr char kPostServiceWorkerMessageTag[] = "PostServiceWorkerMessage";

const char* GetSearchToClientMessageName(
    const lens::SearchToClientMessage& message) {
  switch (message.event_message_case()) {
    case lens::SearchToClientMessage::kHandshakeResponse:
      return "HandshakeResponse";
    case lens::SearchToClientMessage::kOnSubmitQueryRequest:
      return "OnSubmitQueryRequest";
    case lens::SearchToClientMessage::kUpdateThreadContextLibrary:
      return "UpdateThreadContextLibrary";
    case lens::SearchToClientMessage::kOpenLinkInSidePanelMode:
      return "OpenLinkInSidePanelMode";
    case lens::SearchToClientMessage::kOnPageChanged:
      return "OnPageChanged";
    case lens::SearchToClientMessage::kOnInputPlateStateChanged:
      return "OnInputPlateStateChanged";
    case lens::SearchToClientMessage::kUpdateThreadTitle:
      return "UpdateThreadTitle";
    case lens::SearchToClientMessage::EVENT_MESSAGE_NOT_SET:
      return "UnknownSearchToClientMessage";
  }
  return "UnknownSearchToClientMessage";
}

const char* GetClientToSearchMessageName(
    const lens::ClientToSearchMessage& message) {
  switch (message.event_message_case()) {
    case lens::ClientToSearchMessage::kHandshakePing:
      return "HandshakePing";
    case lens::ClientToSearchMessage::kInjectChromeInput:
      return "InjectChromeInput";
    case lens::ClientToSearchMessage::kOnSubmitQueryResponse:
      return "OnSubmitQueryResponse";
    case lens::ClientToSearchMessage::kOnSuggestInputsChanged:
      return "OnSuggestInputsChanged";
    case lens::ClientToSearchMessage::kOnContextStateChanged:
      return "OnContextStateChanged";
    case lens::ClientToSearchMessage::kOpenThreadsView:
      return "OpenThreadsView";
    case lens::ClientToSearchMessage::kOnReopenedViaToolbarButton:
      return "OnReopenedViaToolbarButton";
    case lens::ClientToSearchMessage::kOnContextLibraryStateChanged:
      return "OnContextLibraryStateChanged";
    case lens::ClientToSearchMessage::EVENT_MESSAGE_NOT_SET:
      return "UnknownClientToSearchMessage";
  }
  return "UnknownClientToSearchMessage";
}

}  // namespace

ContextualTasksExtensionServiceWorkerHandler::
    ContextualTasksExtensionServiceWorkerHandler(Profile& profile)
    : profile_(profile) {}

ContextualTasksExtensionServiceWorkerHandler::
    ~ContextualTasksExtensionServiceWorkerHandler() = default;

void ContextualTasksExtensionServiceWorkerHandler::BindFactory(
    mojo::PendingReceiver<mojom::ExtensionPageHandlerFactory> receiver) {
  factory_receiver_.reset();
  factory_receiver_.Bind(std::move(receiver));
}

void ContextualTasksExtensionServiceWorkerHandler::Clear() {
  factory_receiver_.reset();
  handler_receiver_.reset();
  page_.reset();
  service_worker_keepalives_.clear();
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void ContextualTasksExtensionServiceWorkerHandler::CreateExtensionPageHandler(
    mojo::PendingRemote<mojom::ExtensionPage> page,
    mojo::PendingReceiver<mojom::ExtensionPageHandler> receiver) {
  page_.reset();
  page_.Bind(std::move(page));
  page_.set_disconnect_handler(base::BindOnce(
      &ContextualTasksExtensionServiceWorkerHandler::OnMojoPipeDisconnected,
      weak_ptr_factory_.GetWeakPtr()));
  handler_receiver_.reset();
  handler_receiver_.Bind(std::move(receiver));
  handler_receiver_.set_disconnect_handler(base::BindOnce(
      &ContextualTasksExtensionServiceWorkerHandler::OnMojoPipeDisconnected,
      weak_ptr_factory_.GetWeakPtr()));
  AcquireServiceWorkerKeepalive();
}

void ContextualTasksExtensionServiceWorkerHandler::
    AcquireServiceWorkerKeepalive() {
  service_worker_keepalives_.clear();
  auto* registry = extensions::ExtensionRegistry::Get(&profile_.get());
  auto* process_manager = extensions::ProcessManager::Get(&profile_.get());
  if (!registry || !process_manager ||
      !registry->enabled_extensions().Contains(
          extension_misc::kContextualTasksExtensionId)) {
    return;
  }
  for (const extensions::WorkerId& worker_id :
       process_manager->GetServiceWorkersForExtension(
           extension_misc::kContextualTasksExtensionId)) {
    service_worker_keepalives_.push_back(
        std::make_unique<extensions::ServiceWorkerKeepalive>(
            &profile_.get(), worker_id,
            content::ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout,
            extensions::Activity::MOJO, mojom::ExtensionPageHandler::Name_));
  }
}

void ContextualTasksExtensionServiceWorkerHandler::OnMojoPipeDisconnected() {
  handler_receiver_.reset();
  page_.reset();
  service_worker_keepalives_.clear();
}

void ContextualTasksExtensionServiceWorkerHandler::GetHandshakeMessage(
    const std::optional<std::string>& document_id,
    GetHandshakeMessageCallback callback) {
  if (service_worker_keepalives_.empty() && page_.is_bound()) {
    AcquireServiceWorkerKeepalive();
  }
  if (!base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksRearchitecture)) {
    OMNIBOX_LOG(kPostServiceWorkerMessageTag)
        << "HandshakePing rejected: feature disabled (document_id="
        << document_id.value_or("") << ")";
    std::move(callback).Run(
        mojo_base::ProtoWrapper(lens::ClientToSearchMessage()));
    return;
  }

  if (!document_id.has_value() || document_id->empty()) {
    OMNIBOX_LOG(kPostServiceWorkerMessageTag)
        << "HandshakePing rejected: missing document_id";
    RecordExtensionHandshakeStatus(
        ExtensionHandshakeStatus::kInvalidDocumentId);
    std::move(callback).Run(
        mojo_base::ProtoWrapper(lens::ClientToSearchMessage()));
    return;
  }

  content::RenderFrameHost* rfh =
      GetValidatedMainFrameForDocumentId(*document_id);
  if (!rfh) {
    OMNIBOX_LOG(kPostServiceWorkerMessageTag)
        << "HandshakePing rejected: invalid frame (document_id=" << *document_id
        << ")";
    RecordExtensionHandshakeStatus(
        ExtensionHandshakeStatus::kInvalidDocumentId);
    std::move(callback).Run(
        mojo_base::ProtoWrapper(lens::ClientToSearchMessage()));
    return;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    OMNIBOX_LOG(kPostServiceWorkerMessageTag)
        << "HandshakePing rejected: missing WebContents (document_id="
        << *document_id << ")";
    RecordExtensionHandshakeStatus(
        ExtensionHandshakeStatus::kInvalidDocumentId);
    std::move(callback).Run(
        mojo_base::ProtoWrapper(lens::ClientToSearchMessage()));
    return;
  }

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents);
  user_data->OnDocumentConnected(
      rfh,
      base::BindRepeating(
          &ContextualTasksExtensionServiceWorkerHandler::DispatchSearchMessage,
          weak_ptr_factory_.GetWeakPtr(), *document_id));

  lens::ClientToSearchMessage handshake_message =
      GetSearchHandshakeMessageProto(&profile_.get());
  OMNIBOX_LOG_WITH_PROTO(kPostServiceWorkerMessageTag, handshake_message,
                         std::string("lens.chrome.ClientToSearchMessage"))
      << "HandshakePing (document_id=" << *document_id << ")";
  std::move(callback).Run(
      mojo_base::ProtoWrapper(std::move(handshake_message)));
}

void ContextualTasksExtensionServiceWorkerHandler::OnWebviewMessage(
    const std::vector<uint8_t>& message,
    const std::optional<std::string>& document_id) {
  static constexpr char kOnServiceWorkerMessageTag[] = "OnServiceWorkerMessage";
  if (service_worker_keepalives_.empty() && page_.is_bound()) {
    AcquireServiceWorkerKeepalive();
  }
  if (!base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksRearchitecture)) {
    OMNIBOX_LOG(kOnServiceWorkerMessageTag)
        << "SearchToClientMessage dropped: feature disabled (document_id="
        << document_id.value_or("") << ")";
    return;
  }

  if (!document_id.has_value() || document_id->empty()) {
    OMNIBOX_LOG(kOnServiceWorkerMessageTag)
        << "SearchToClientMessage dropped: missing document_id";
    RecordExtensionPostMessageError(
        ExtensionPostMessageError::kInvalidDocumentId);
    return;
  }

  if (message.empty() || message.size() > kMaxSearchMessageBytes) {
    OMNIBOX_LOG(kOnServiceWorkerMessageTag)
        << "SearchToClientMessage dropped: invalid size=" << message.size()
        << " (document_id=" << *document_id << ")";
    RecordExtensionPostMessageError(
        message.empty() ? ExtensionPostMessageError::kUnexpectedDataType
                        : ExtensionPostMessageError::kMessageTooLarge);
    return;
  }

  content::RenderFrameHost* rfh =
      GetValidatedMainFrameForDocumentId(*document_id);
  if (!rfh) {
    OMNIBOX_LOG(kOnServiceWorkerMessageTag)
        << "SearchToClientMessage dropped: invalid frame (document_id="
        << *document_id << ")";
    RecordExtensionPostMessageError(
        ExtensionPostMessageError::kInvalidDocumentId);
    return;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    OMNIBOX_LOG(kOnServiceWorkerMessageTag)
        << "SearchToClientMessage dropped: missing WebContents (document_id="
        << *document_id << ")";
    RecordExtensionPostMessageError(
        ExtensionPostMessageError::kInvalidDocumentId);
    return;
  }

  lens::SearchToClientMessage proto;
  if (!proto.ParseFromArray(message.data(), message.size())) {
    OMNIBOX_LOG(kOnServiceWorkerMessageTag)
        << "SearchToClientMessage dropped: failed to parse proto (document_id="
        << *document_id << ")";
    RecordExtensionPostMessageError(
        ExtensionPostMessageError::kProtoParseFailed);
    return;
  }

  OMNIBOX_LOG_WITH_PROTO(kOnServiceWorkerMessageTag, proto,
                         std::string("lens.chrome.SearchToClientMessage"))
      << GetSearchToClientMessageName(proto) << " (document_id=" << *document_id
      << ")";

  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          web_contents);
  if (!user_data->IsServiceWorkerPortConnected()) {
    user_data->OnDocumentConnected(
        rfh, base::BindRepeating(&ContextualTasksExtensionServiceWorkerHandler::
                                     DispatchSearchMessage,
                                 weak_ptr_factory_.GetWeakPtr(), *document_id));
  }
  user_data->OnSearchMessageReceived(message);
}

void ContextualTasksExtensionServiceWorkerHandler::SetTaskId(
    const base::Uuid& uuid) {}

void ContextualTasksExtensionServiceWorkerHandler::GetLensCropPreview(
    GetLensCropPreviewCallback callback) {
  std::move(callback).Run(std::nullopt);
}

void ContextualTasksExtensionServiceWorkerHandler::RemoveLensCrop() {}

// The Service Worker has no browser window to open the form in.
void ContextualTasksExtensionServiceWorkerHandler::OpenDogfoodFeedback() {}

content::RenderFrameHost* ContextualTasksExtensionServiceWorkerHandler::
    GetValidatedMainFrameForDocumentId(
        const std::string& document_id_str) const {
  extensions::ExtensionApiFrameIdMap::DocumentId document_id =
      extensions::ExtensionApiFrameIdMap::DocumentIdFromString(document_id_str);
  if (!document_id) {
    return nullptr;
  }
  content::RenderFrameHost* rfh =
      extensions::ExtensionApiFrameIdMap::Get()->GetRenderFrameHostByDocumentId(
          document_id);
  if (!rfh || !rfh->IsInPrimaryMainFrame()) {
    return nullptr;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents || web_contents->GetBrowserContext() != &profile_.get()) {
    return nullptr;
  }
  auto* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(&profile_.get());
  const GURL& url = extensions::util::GetURLForExtensionPermissionCheck(rfh);
  if (!ui_service || !url.SchemeIs(url::kHttpsScheme) ||
      !rfh->GetLastCommittedOrigin().IsSameOriginWith(url) ||
      (!ui_service->IsValidSearchResultsPage(url) &&
       !ui_service->IsAiUrl(url))) {
    return nullptr;
  }
  return rfh;
}

void ContextualTasksExtensionServiceWorkerHandler::DispatchSearchMessage(
    const std::string& document_id,
    const std::vector<uint8_t>& message) {
  lens::ClientToSearchMessage proto;
  if (!proto.ParseFromArray(message.data(), message.size())) {
    OMNIBOX_LOG(kPostServiceWorkerMessageTag)
        << "ClientToSearchMessage dropped: failed to parse proto (document_id="
        << document_id << ")";
    RecordExtensionPostMessageError(
        ExtensionPostMessageError::kProtoParseFailed);
    return;
  }
  if (!page_) {
    OMNIBOX_LOG_WITH_PROTO(kPostServiceWorkerMessageTag, proto,
                           std::string("lens.chrome.ClientToSearchMessage"))
        << GetClientToSearchMessageName(proto)
        << " dropped: page remote unbound (document_id=" << document_id << ")";
    RecordExtensionPostMessageError(ExtensionPostMessageError::kMojoPipeClosed);
    return;
  }
  OMNIBOX_LOG_WITH_PROTO(kPostServiceWorkerMessageTag, proto,
                         std::string("lens.chrome.ClientToSearchMessage"))
      << GetClientToSearchMessageName(proto) << " (document_id=" << document_id
      << ")";
  page_->PostSearchMessage(mojo_base::ProtoWrapper(proto), document_id);
}

}  // namespace contextual_tasks
