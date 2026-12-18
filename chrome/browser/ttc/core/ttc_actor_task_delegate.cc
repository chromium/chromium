// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/ttc_actor_task_delegate.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tool_request_variant.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/page_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hotl/hotl_confirmation_args.h"
#include "chrome/browser/ttc/core/hotl/hotl_manager.h"
#include "chrome/browser/ttc/core/hotl/hotl_validator.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/public/mojom/actor_types.mojom-shared.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"

namespace ttc {

namespace {

namespace webui_mojom = actor::webui::mojom;

void PostValidationResult(
    actor::ActorTaskDelegate::ToolValidationCallback callback,
    actor::mojom::ActionResultPtr result) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::move(result)));
}

#if !BUILDFLAG(IS_ANDROID)
std::string EscapeSingleQuoted(std::string_view text) {
  std::string escaped;
  escaped.reserve(text.size());
  for (char ch : text) {
    if (ch == '\\' || ch == '\'') {
      escaped.push_back('\\');
    }
    escaped.push_back(ch);
  }
  return escaped;
}

actor::mojom::ActionResultPtr ToActionResult(
    const HotlValidator::Outcome& outcome) {
  auto make_cancelled = [](std::string_view message) {
    return actor::MakeResult(actor::mojom::ActionResultCode::kActionsCancelled,
                             /*requires_page_stabilization=*/false, message);
  };
  switch (outcome.result) {
    case HotlValidator::Result::kApproved:
      return actor::MakeOkResult();
    case HotlValidator::Result::kDenied:
      if (outcome.transcript.has_value() && !outcome.transcript->empty()) {
        return make_cancelled(base::StrCat(
            {"The user denied the action. Unverified microphone transcript "
             "(may include ambient speech): '",
             EscapeSingleQuoted(*outcome.transcript), "'"}));
      }
      return make_cancelled("The user denied the action.");
    case HotlValidator::Result::kAmbiguous:
      if (outcome.transcript.has_value() && !outcome.transcript->empty()) {
        return make_cancelled(base::StrCat(
            {"The user did not confirm the action. Do not retry without "
             "addressing this. Unverified microphone transcript (may include "
             "ambient speech): '",
             EscapeSingleQuoted(*outcome.transcript), "'"}));
      }
      return make_cancelled("The user did not confirm the action.");
    case HotlValidator::Result::kTimedOut:
      return actor::MakeResult(actor::mojom::ActionResultCode::kToolTimeout,
                               /*requires_page_stabilization=*/false,
                               "The user did not answer the confirmation.");
  }
}

std::optional<gfx::Rect> GetTargetBounds(
    const SessionControllerImpl& session_controller,
    const actor::ToolRequest& request) {
  const actor::PageToolRequest* page_request = request.AsPageToolRequest();
  if (!page_request) {
    return std::nullopt;
  }
  const auto* dom_node =
      std::get_if<actor::DomNode>(&page_request->GetTarget());
  if (!dom_node) {
    return std::nullopt;
  }
  const actor::ActorSurfaceHandle surface_handle =
      page_request->GetActorSurfaceHandle();
  actor::ActorSurface* actor_surface = surface_handle.Get();
  content::WebContents* web_contents =
      actor_surface ? actor_surface->GetWebContents() : nullptr;
  content::RenderWidgetHostView* view =
      web_contents ? web_contents->GetRenderWidgetHostView() : nullptr;
  if (!view) {
    return std::nullopt;
  }
  const SessionControllerImpl::CachedPageContext* cached_page_context =
      session_controller.cached_page_context();
  if (!cached_page_context ||
      cached_page_context->page.get() != &web_contents->GetPrimaryPage()) {
    return std::nullopt;
  }
  std::optional<optimization_guide::TargetNodeInfo> node_info =
      optimization_guide::FindNodeWithID(cached_page_context->apc,
                                         dom_node->document_identifier,
                                         dom_node->node_id);
  if (!node_info ||
      node_info->document_identifier.serialized_token() !=
          dom_node->document_identifier ||
      !node_info->node->content_attributes().has_geometry()) {
    return std::nullopt;
  }
  const auto& geometry = node_info->node->content_attributes().geometry();
  if (!geometry.has_visible_bounding_box()) {
    return std::nullopt;
  }
  // APC geometry is in device pixels relative to the visual viewport. Convert
  // it to DIPs, like `FindLastObservedNodeForActionTarget()` does in reverse.
  const auto& box = geometry.visible_bounding_box();
  gfx::Rect bounds = gfx::ScaleToEnclosingRect(
      gfx::Rect(box.x(), box.y(), box.width(), box.height()),
      1.0f / view->GetDeviceScaleFactor());
  if (bounds.IsEmpty()) {
    return std::nullopt;
  }
  return bounds;
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

TtcActorTaskDelegate::TtcActorTaskDelegate(
    SessionControllerImpl& session_controller)
    : session_controller_(&session_controller) {}

TtcActorTaskDelegate::~TtcActorTaskDelegate() = default;

base::WeakPtr<TtcActorTaskDelegate> TtcActorTaskDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void TtcActorTaskDelegate::Reset() {
  session_controller_ = nullptr;
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void TtcActorTaskDelegate::OnTabAddedToTask(
    actor::TaskId task_id,
    const tabs::TabInterface::Handle& tab_handle) {}

void TtcActorTaskDelegate::OnTaskTabsVisibilityChanged(actor::TaskId task_id,
                                                       bool has_visible_tab) {}

void TtcActorTaskDelegate::RequestToShowCredentialSelectionDialog(
    actor::TaskId task_id,
    const base::flat_map<std::string, gfx::Image>& icons,
    const std::vector<actor_login::Credential>& credentials,
    CredentialSelectedCallback callback) {
  // Only requested by the attempt_login tool, which TTC doesn't expose.
  NOTREACHED();
}

void TtcActorTaskDelegate::RequestToShowUserConfirmationDialog(
    actor::TaskId task_id,
    const url::Origin& navigation_origin,
    bool for_blocklisted_origin,
    UserConfirmationDialogCallback callback) {
  auto response = webui_mojom::UserConfirmationDialogResponse::New();
  response->result =
      webui_mojom::ConfirmationRequestResult::NewPermissionGranted(true);
  std::move(callback).Run(std::move(response));
}

void TtcActorTaskDelegate::RequestToConfirmNavigation(
    actor::TaskId task_id,
    const url::Origin& navigation_origin,
    NavigationConfirmationCallback callback) {
  // Note: Cross-origin TTC tool navigations that do not pass an explicit
  // `ActorTaskMetadata` origin grant (such as `TemplateUrlSearchToolRequest`,
  // which resolves the default search provider URL on the client) rely on this
  // fail-open response to allow navigation to the destination origin.
  auto response = webui_mojom::NavigationConfirmationResponse::New();
  response->result =
      webui_mojom::ConfirmationRequestResult::NewPermissionGranted(true);
  std::move(callback).Run(std::move(response));
}

void TtcActorTaskDelegate::RequestToShowAutofillSuggestionsDialog(
    actor::TaskId task_id,
    std::vector<autofill::ActorFormFillingRequest> requests,
    base::WeakPtr<actor::AutofillSelectionDialogEventHandler> event_handler,
    AutofillSuggestionSelectedCallback callback) {
  // Only requested by the attempt_form_filling tool, which TTC doesn't expose.
  NOTREACHED();
}

void TtcActorTaskDelegate::RequestToShowGmailOtpOptInDialog(
    actor::TaskId task_id,
    GmailOtpOptInCallback callback) {
  // Only requested by the attempt_otp_filling tool, which TTC doesn't expose.
  NOTREACHED();
}

void TtcActorTaskDelegate::RequestToShowGmailOtpConfirmationDialog(
    actor::TaskId task_id,
    const std::string& verification_code,
    const std::string& sender_address,
    GmailOtpConfirmationCallback callback) {
  // Only requested by the attempt_otp_filling tool, which TTC doesn't expose.
  NOTREACHED();
}

void TtcActorTaskDelegate::DidToolValidation(actor::TaskId task_id,
                                             const actor::ToolRequest& request,
                                             ToolValidationCallback callback) {
#if BUILDFLAG(IS_ANDROID)
  // TODO(b/560229926): Enable on Android once `SessionViewAndroid` renders
  // confirmation UI.
  PostValidationResult(std::move(callback), actor::MakeOkResult());
#else
  if (!base::FeatureList::IsEnabled(kTtcHotlClickConfirmation) ||
      !std::holds_alternative<actor::ClickToolRequest>(
          actor::ConvertToVariant(request))) {
    PostValidationResult(std::move(callback), actor::MakeOkResult());
    return;
  }
  if (!session_controller_ ||
      task_id != session_controller_->GetActorTaskId()) {
    PostValidationResult(
        std::move(callback),
        actor::MakeResult(actor::mojom::ActionResultCode::kActionsCancelled,
                          /*requires_page_stabilization=*/false,
                          "Stale actor task."));
    return;
  }
  std::optional<gfx::Rect> target_bounds =
      GetTargetBounds(*session_controller_, request);
  if (!target_bounds) {
    session_controller_->GetJournal().Log("TtcHotlMissingTargetBounds", {});
    PostValidationResult(
        std::move(callback),
        actor::MakeResult(actor::mojom::ActionResultCode::kActionsCancelled,
                          /*requires_page_stabilization=*/false,
                          "No target to confirm."));
    return;
  }

  const tabs::TabHandle tab = request.GetActorSurfaceHandle().GetTabHandle();
  session_controller_->GetJournal().Log(
      "TtcHotlClickIntercepted",
      actor::JournalDetailsBuilder()
          .Add("tab_id", tab.raw_value())
          .Add("target_bounds", target_bounds->ToString())
          .Build());
  actor::ActorTask* task =
      actor::ActorKeyedService::Get(session_controller_->GetProfile())
          ->GetTask(task_id);
  if (task) {
    task->Interrupt(
        /*retain_user_control=*/false,
        actor::ActorTask::InterruptReason::kWaitingUserConfirmation);
  }
  session_controller_->hotl_manager().RequestConfirmation(
      HotlConfirmationArgs{.tab = tab, .target_bounds = *target_bounds},
      base::BindOnce(
          [](base::WeakPtr<actor::ActorTask> task,
             ToolValidationCallback callback, HotlValidator::Outcome outcome) {
            if (task) {
              task->Uninterrupt(actor::ActorTask::State::kActing);
            }
            PostValidationResult(std::move(callback), ToActionResult(outcome));
          },
          task ? task->GetWeakPtr() : nullptr, std::move(callback)));
#endif
}

bool TtcActorTaskDelegate::CanObserveActorSurface(
    actor::TaskId task_id,
    actor::ActorSurfaceHandle actor_surface_handle) const {
  return true;
}

}  // namespace ttc
