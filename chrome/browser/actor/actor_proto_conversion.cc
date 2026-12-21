// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_proto_conversion.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/barrier_closure.h"
#include "base/base64.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/to_string.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/unguessable_token.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tool_request_variant.h"
#include "chrome/browser/actor/tools/autofill/attempt_form_filling/attempt_form_filling_tool_request.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/drag_and_release_tool_request.h"
#include "chrome/browser/actor/tools/execute_js_tool_request.h"
#include "chrome/browser/actor/tools/file_upload_tool_request.h"
#include "chrome/browser/actor/tools/gemini_panel_tool_request.h"
#include "chrome/browser/actor/tools/history_tool_request.h"
#include "chrome/browser/actor/tools/load_and_extract_content_tool_request.h"
#include "chrome/browser/actor/tools/media_control_tool_request.h"
#include "chrome/browser/actor/tools/move_mouse_tool_request.h"
#include "chrome/browser/actor/tools/navigate_tool_request.h"
#include "chrome/browser/actor/tools/one_time_token/attempt_otp_filling_tool_request.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/password_manager/attempt_login/attempt_login_tool_request.h"
#include "chrome/browser/actor/tools/password_manager/change_password/change_password_tool_request.h"
#include "chrome/browser/actor/tools/script_tool_request.h"
#include "chrome/browser/actor/tools/scroll_to_tool_request.h"
#include "chrome/browser/actor/tools/scroll_tool_request.h"
#include "chrome/browser/actor/tools/select_tool_request.h"
#include "chrome/browser/actor/tools/site_based_search_tool_request.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/translate_page_tool_request.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/browser/actor/tools/undo_close_tab_tool_request.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/actor/tools/window_management_tool_request.h"
#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/actor.mojom-shared.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_logging.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/origin_gating/core/task_policy_config.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "net/base/schemeful_site.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#else
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#endif

namespace actor {

// Alias the namespace to make the long enums a bit more readable in
// implementations.
namespace apc = ::optimization_guide::proto;

using apc::Action;
using apc::ActionTarget;
using apc::ActivateTabAction;
using apc::ActivateWindowAction;
using apc::AttemptFormFillingAction;
using apc::AttemptLoginAction;
using apc::AttemptOtpFillingAction;
using apc::ChangePasswordAction;
using apc::ClickAction;
using apc::ClickToUploadAction;
using apc::CloseTabAction;
using apc::CloseWindowAction;
using apc::CreateTabAction;
using apc::CreateWindowAction;
using apc::DragAndReleaseAction;
using apc::ExecuteJsAction;
using apc::HistoryBackAction;
using apc::HistoryForwardAction;
using apc::LoadAndExtractContentAction;
using apc::MediaControlAction;
using apc::MoveMouseAction;
using apc::NavigateAction;
using apc::ScriptToolAction;
using apc::ScrollAction;
using apc::ScrollToAction;
using apc::SelectAction;
using apc::TranslatePageAction;
using apc::TypeAction;
using apc::WaitAction;
using ::optimization_guide::AIPageContentExtractionStatus;
using ::optimization_guide::DocumentIdentifierUserData;
using ::page_content_annotations::FetchPageContextError;
using ::page_content_annotations::FetchPageContextOptions;
using ::page_content_annotations::FetchPageContextResult;
using ::page_content_annotations::FetchPageContextResultCallbackArg;
using ::page_content_annotations::ScreenshotCaptureStatus;
using ::tabs::TabHandle;
using ::tabs::TabInterface;

namespace {

struct PageScopedParams {
  std::string document_identifier;
  TabHandle tab_handle;
};

// Returns the actor surface targeted by `action`. The proto's `tab_id` holds an
// actor surface ID; the field name predates actor surfaces.
template <class T>
ActorSurfaceHandle GetActorSurfaceHandle(const T& action) {
  if (!action.has_tab_id()) {
    return ActorSurfaceHandle::Null();
  }

  return ActorSurfaceHandle::FromRawValue(action.tab_id());
}

std::optional<PageTarget> ToPageTarget(
    const optimization_guide::proto::ActionTarget& target) {
  // A valid target must have either a coordinate or a
  // document_identifier-dom_node_id pair.
  if (target.has_coordinate()) {
    return PageTarget(
        gfx::Point(target.coordinate().x(), target.coordinate().y()));
  } else {
    if (!target.has_content_node_id() || !target.has_document_identifier()) {
      return std::nullopt;
    }
    return PageTarget(
        DomNode{.node_id = target.content_node_id(),
                .document_identifier =
                    target.document_identifier().serialized_token()});
  }
}

AttemptOtpFillingToolRequest::OtpType ToActorOtpType(
    optimization_guide::proto::AttemptOtpFillingAction::OtpType proto_enum) {
  using OtpType = AttemptOtpFillingToolRequest::OtpType;
  switch (proto_enum) {
    case optimization_guide::proto::AttemptOtpFillingAction::OTP_TYPE_SMS:
      return OtpType::kSms;
    case optimization_guide::proto::AttemptOtpFillingAction::OTP_TYPE_EMAIL:
      return OtpType::kEmail;
    case optimization_guide::proto::AttemptOtpFillingAction::
        OTP_TYPE_AUTHENTICATOR_APP:
      return OtpType::kAuthenticatorApp;
    default:
      return OtpType::kUnknown;
  }
}

base::expected<std::unique_ptr<ToolRequest>, mojom::ActionResultCode>
CreateClickRequest(const ClickAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);

  if (actor_surface_handle.is_null()) {
    return base::unexpected(mojom::ActionResultCode::kTabWentAway);
  }
  if (!action.has_target()) {
    return base::unexpected(mojom::ActionResultCode::kClickMissingTarget);
  }
  if (!action.has_click_type()) {
    return base::unexpected(mojom::ActionResultCode::kClickMissingType);
  }
  if (!action.has_click_count()) {
    return base::unexpected(mojom::ActionResultCode::kClickInvalidCount);
  }

  mojom::ClickCount count;
  switch (action.click_count()) {
    case apc::ClickAction_ClickCount_SINGLE:
      count = mojom::ClickCount::kSingle;
      break;
    case apc::ClickAction_ClickCount_DOUBLE:
      count = mojom::ClickCount::kDouble;
      break;
    case apc::ClickAction_ClickCount_UNKNOWN_CLICK_COUNT:
    case apc::
        ClickAction_ClickCount_ClickAction_ClickCount_INT_MIN_SENTINEL_DO_NOT_USE_:
    case apc::
        ClickAction_ClickCount_ClickAction_ClickCount_INT_MAX_SENTINEL_DO_NOT_USE_:
      // TODO(crbug.com/412700289): Revert once this is set.
      count = mojom::ClickCount::kSingle;
      break;
  }

  mojom::ClickType type;
  switch (action.click_type()) {
    case apc::ClickAction_ClickType_LEFT:
      type = mojom::ClickType::kLeft;
      break;
    case apc::ClickAction_ClickType_RIGHT:
      type = mojom::ClickType::kRight;
      break;
    case apc::ClickAction_ClickType_LEFT_ON_OCCLUDED_TARGET:
      // The model-side action explicitly asked for click-behind activation.
      // The renderer still performs the stricter live occluder validation.
      type = mojom::ClickType::kLeftOnOccludedTarget;
      break;
    case apc::
        ClickAction_ClickType_ClickAction_ClickType_INT_MIN_SENTINEL_DO_NOT_USE_:
    case apc::
        ClickAction_ClickType_ClickAction_ClickType_INT_MAX_SENTINEL_DO_NOT_USE_:
    case apc::ClickAction_ClickType_UNKNOWN_CLICK_TYPE:
      // TODO(crbug.com/412700289): Revert once this is set.
      type = mojom::ClickType::kLeft;
      break;
  }

  auto target = ToPageTarget(action.target());
  if (!target.has_value()) {
    return base::unexpected(mojom::ActionResultCode::kArgumentsInvalid);
  }

  return std::make_unique<ClickToolRequest>(actor_surface_handle,
                                            target.value(), type, count);
}

std::unique_ptr<ToolRequest> CreateTypeRequest(const TypeAction& action) {
  using TypeMode = TypeToolRequest::Mode;

  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);

  if (!action.has_target() || !action.has_text() || !action.has_mode() ||
      !action.has_follow_by_enter() || actor_surface_handle.is_null()) {
    return nullptr;
  }

  TypeMode mode;
  switch (action.mode()) {
    case apc::TypeAction_TypeMode_DELETE_EXISTING:
      mode = TypeMode::kReplace;
      break;
    case apc::TypeAction_TypeMode_PREPEND:
      mode = TypeMode::kPrepend;
      break;
    case apc::TypeAction_TypeMode_APPEND:
      mode = TypeMode::kAppend;
      break;
    case apc::TypeAction_TypeMode_UNKNOWN_TYPE_MODE:
    case apc::
        TypeAction_TypeMode_TypeAction_TypeMode_INT_MIN_SENTINEL_DO_NOT_USE_:
    case apc::
        TypeAction_TypeMode_TypeAction_TypeMode_INT_MAX_SENTINEL_DO_NOT_USE_:
      // TODO(crbug.com/412700289): Revert once this is set.
      mode = TypeMode::kReplace;
      break;
  }

  auto target = ToPageTarget(action.target());
  if (!target.has_value()) {
    return nullptr;
  }
  return std::make_unique<TypeToolRequest>(actor_surface_handle, target.value(),
                                           action.text(),
                                           action.follow_by_enter(), mode);
}

base::expected<std::unique_ptr<ToolRequest>, mojom::ActionResultCode>
CreateScrollRequest(const ScrollAction& action) {
  using Direction = ScrollToolRequest::Direction;

  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);

  if (actor_surface_handle.is_null()) {
    return base::unexpected(mojom::ActionResultCode::kTabWentAway);
  }
  if (!action.has_direction()) {
    return base::unexpected(mojom::ActionResultCode::kScrollMissingDirection);
  }
  if (!action.has_distance()) {
    return base::unexpected(mojom::ActionResultCode::kScrollMissingDistance);
  }

  std::optional<PageTarget> target;
  if (action.has_target()) {
    target = ToPageTarget(action.target());
  } else {
    // Scroll action may omit a target which means "target the viewport".
    ActorSurface* actor_surface = actor_surface_handle.Get();
    if (!actor_surface) {
      return nullptr;
    }
    std::string document_identifier =
        DocumentIdentifierUserData::GetOrCreateForCurrentDocument(
            actor_surface->GetWebContents()->GetPrimaryMainFrame())
            ->serialized_token();

    target.emplace(
        PageTarget(DomNode{.node_id = kRootElementDomNodeId,
                           .document_identifier = document_identifier}));
  }

  if (!target) {
    return nullptr;
  }

  Direction direction;
  switch (action.direction()) {
    case apc::ScrollAction_ScrollDirection_LEFT:
      direction = Direction::kLeft;
      break;
    case apc::ScrollAction_ScrollDirection_RIGHT:
      direction = Direction::kRight;
      break;
    case apc::ScrollAction_ScrollDirection_UP:
      direction = Direction::kUp;
      break;
    case apc::ScrollAction_ScrollDirection_DOWN:
      direction = Direction::kDown;
      break;
    case apc::ScrollAction_ScrollDirection_UNKNOWN_SCROLL_DIRECTION:
    case apc::
        ScrollAction_ScrollDirection_ScrollAction_ScrollDirection_INT_MIN_SENTINEL_DO_NOT_USE_:
    case apc::
        ScrollAction_ScrollDirection_ScrollAction_ScrollDirection_INT_MAX_SENTINEL_DO_NOT_USE_:
      // TODO(crbug.com/412700289): Revert once this is set.
      direction = Direction::kDown;
      break;
  }

  return std::make_unique<ScrollToolRequest>(
      actor_surface_handle, target.value(), direction, action.distance());
}

std::unique_ptr<ToolRequest> CreateMoveMouseRequest(
    const MoveMouseAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (!action.has_target() || actor_surface_handle.is_null()) {
    return nullptr;
  }

  auto target = ToPageTarget(action.target());
  if (!target.has_value()) {
    return nullptr;
  }

  return std::make_unique<MoveMouseToolRequest>(actor_surface_handle,
                                                target.value());
}

std::unique_ptr<ToolRequest> CreateScrollToRequest(
    const ScrollToAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (!action.has_target() || actor_surface_handle.is_null()) {
    return nullptr;
  }

  auto target = ToPageTarget(action.target());
  if (!target.has_value()) {
    return nullptr;
  }

  return std::make_unique<ScrollToToolRequest>(actor_surface_handle,
                                               target.value());
}

std::unique_ptr<ToolRequest> CreateDragAndReleaseRequest(
    const DragAndReleaseAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);

  if (!action.has_from_target() || !action.has_to_target() ||
      actor_surface_handle.is_null()) {
    return nullptr;
  }

  auto from_target = ToPageTarget(action.from_target());
  if (!from_target.has_value()) {
    return nullptr;
  }

  auto to_target = ToPageTarget(action.to_target());
  if (!to_target.has_value()) {
    return nullptr;
  }

  return std::make_unique<DragAndReleaseToolRequest>(
      actor_surface_handle, from_target.value(), to_target.value());
}

std::unique_ptr<ToolRequest> CreateSelectRequest(const SelectAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (!action.has_value() || !action.has_target() ||
      actor_surface_handle.is_null()) {
    return nullptr;
  }

  auto target = ToPageTarget(action.target());
  if (!target.has_value()) {
    return nullptr;
  }

  return std::make_unique<SelectToolRequest>(actor_surface_handle,
                                             target.value(), action.value());
}

std::unique_ptr<ToolRequest> CreateNavigateRequest(
    const NavigateAction& action) {
  if (!action.has_url()) {
    return nullptr;
  }

  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  // A navigate either names the tab to navigate, or opens a new background tab
  // (in the most recently active window).
  if (actor_surface_handle.is_null() != action.has_new_surface()) {
    return nullptr;
  }

  return std::make_unique<OpenUrlToolRequest>(
      actor_surface_handle, GURL(action.url()),
      action.has_new_surface()
          ? OpenUrlToolRequest::TargetTab::kNewBackgroundTab
          : OpenUrlToolRequest::TargetTab::kExistingTab);
}

std::unique_ptr<ToolRequest> CreateCreateTabRequest(
    const CreateTabAction& action) {
  if (!action.has_window_id()) {
    return nullptr;
  }

  int32_t window_id = action.window_id();

  // TODO(bokan): Is the foreground bit always set? If not, should this return
  // an error or default to what? For now we default to foreground.
  ::ui::mojom::WindowOpenDisposition disposition =
      !action.has_foreground() || action.foreground()
          ? ::ui::mojom::WindowOpenDisposition::kNewForegroundTab
          : ::ui::mojom::WindowOpenDisposition::kNewBackgroundTab;

  return std::make_unique<CreateTabToolRequest>(window_id, disposition);
}

std::unique_ptr<ToolRequest> CreateActivateTabRequest(
    const ActivateTabAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }
  return std::make_unique<ActivateTabToolRequest>(actor_surface_handle);
}

std::unique_ptr<ToolRequest> CreateCloseTabRequest(
    const CloseTabAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }
  return std::make_unique<CloseTabToolRequest>(actor_surface_handle);
}

std::unique_ptr<ToolRequest> CreateCreateWindowRequest(
    const CreateWindowAction& action) {
  return std::make_unique<CreateWindowToolRequest>();
}

std::unique_ptr<ToolRequest> CreateCloseWindowRequest(
    const CloseWindowAction& action) {
  if (!action.has_window_id()) {
    return nullptr;
  }

  return std::make_unique<CloseWindowToolRequest>(action.window_id());
}

std::unique_ptr<ToolRequest> CreateActivateWindowRequest(
    const ActivateWindowAction& action) {
  if (!action.has_window_id()) {
    return nullptr;
  }

  return std::make_unique<ActivateWindowToolRequest>(action.window_id());
}

#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
std::unique_ptr<ToolRequest> CreateLoadAndExtractContentRequest(
    const LoadAndExtractContentAction& action) {
  if (!base::FeatureList::IsEnabled(
          actor::kGlicActorLoadAndExtractContentTool)) {
    return nullptr;
  }

  std::vector<GURL> urls;
  urls.reserve(action.urls_size());
  std::ranges::transform(action.urls(), std::back_inserter(urls),
                         [](const auto& url) { return GURL(url); });

  return std::make_unique<LoadAndExtractContentToolRequest>(std::move(urls));
}

#endif  // !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)

base::expected<std::unique_ptr<ToolRequest>, mojom::ActionResultCode>
CreateClickToUploadRequest(const ClickToUploadAction& action) {
  if (!base::FeatureList::IsEnabled(actor::kGlicActorFileUploadTool)) {
    return base::unexpected(mojom::ActionResultCode::kToolUnknown);
  }

  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return base::unexpected(mojom::ActionResultCode::kTabWentAway);
  }

  if (!action.has_target()) {
    return base::unexpected(mojom::ActionResultCode::kArgumentsInvalid);
  }

  std::optional<PageTarget> target = ToPageTarget(action.target());
  if (!target) {
    return base::unexpected(mojom::ActionResultCode::kArgumentsInvalid);
  }

  if (action.files().empty()) {
    return base::unexpected(mojom::ActionResultCode::kFileUploadEmptyFileList);
  }

  std::vector<FileUploadSource> files;
  files.reserve(action.files_size());
  for (const ClickToUploadAction::File& file : action.files()) {
    // The download URL is the only way to obtain the file contents.
    if (!file.has_download_url()) {
      return base::unexpected(mojom::ActionResultCode::kArgumentsInvalid);
    }
    files.emplace_back(GURL(file.download_url()), file.file_name());
  }

  return std::make_unique<FileUploadToolRequest>(actor_surface_handle, *target,
                                                 std::move(files));
}

std::unique_ptr<ToolRequest> CreateBackRequest(
    const HistoryBackAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }
  return std::make_unique<HistoryBackToolRequest>(actor_surface_handle);
}

std::unique_ptr<ToolRequest> CreateForwardRequest(
    const HistoryForwardAction& action) {
  ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }
  return std::make_unique<HistoryForwardToolRequest>(actor_surface_handle);
}

std::unique_ptr<ToolRequest> CreateWaitRequest(const WaitAction& action) {
  const base::TimeDelta wait_time =
      action.has_wait_time_ms() ? base::Milliseconds(action.wait_time_ms())
                                : base::Seconds(3);
  // `observe_tab_id` holds an actor surface ID; the proto field predates actor
  // surfaces.
  const ActorSurfaceHandle observe_actor_surface_handle =
      action.has_observe_tab_id()
          ? ActorSurfaceHandle::FromRawValue(action.observe_tab_id())
          : ActorSurfaceHandle::Null();
  return std::make_unique<WaitToolRequest>(wait_time,
                                           observe_actor_surface_handle);
}

std::unique_ptr<ToolRequest> CreateAttemptLoginRequest(
    const AttemptLoginAction& action) {
  const ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }

  std::optional<PageTarget> password_button;
  std::optional<PageTarget> sign_in_with_google_button;
  if (base::FeatureList::IsEnabled(features::kFedCmEmbedderInitiatedLogin)) {
    for (const auto& login_target : action.login_targets()) {
      if (!login_target.has_login_type() || !login_target.has_target()) {
        return nullptr;
      }

      std::optional<PageTarget> target = ToPageTarget(login_target.target());
      if (!target) {
        return nullptr;
      }

      switch (login_target.login_type()) {
        case optimization_guide::proto::
            AttemptLoginAction_LoginTarget_LoginType_PASSWORD_FORM_SUBMIT:
          password_button = target;
          break;
        case optimization_guide::proto::
            AttemptLoginAction_LoginTarget_LoginType_FEDERATED_GOOGLE_SIGNIN:
          sign_in_with_google_button = target;
          break;
        default:
          // We ignore unknown types and proceed to attempt login with the
          // options we do understand. For example, maybe a future version of
          // chrome supports another federated signin provider.
          break;
      }
    }
  }

  return std::make_unique<AttemptLoginToolRequest>(
      actor_surface_handle, password_button, sign_in_with_google_button);
}

std::unique_ptr<ToolRequest> CreateAttemptFormFillingRequest(
    const AttemptFormFillingAction& action) {
  if (!base::FeatureList::IsEnabled(autofill::features::kGlicActorAutofill)) {
    return nullptr;
  }

  const ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }

  if (action.form_filling_requests_size() == 0) {
    return nullptr;
  }

  auto requested_data_enum_converter = [](optimization_guide::proto::
                                              FormFillingRequest_RequestedData
                                                  proto_enum) {
    using RequestedData = AttemptFormFillingToolRequest::RequestedData;
    switch (proto_enum) {
      case optimization_guide::proto::FormFillingRequest_RequestedData_ADDRESS:
        return RequestedData::kAddress;
      case optimization_guide::proto::
          FormFillingRequest_RequestedData_BILLING_ADDRESS:
        return RequestedData::kBillingAddress;
      case optimization_guide::proto::
          FormFillingRequest_RequestedData_SHIPPING_ADDRESS:
        return RequestedData::kShippingAddress;
      case optimization_guide::proto::
          FormFillingRequest_RequestedData_WORK_ADDRESS:
        return RequestedData::kWorkAddress;
      case optimization_guide::proto::
          FormFillingRequest_RequestedData_HOME_ADDRESS:
        return RequestedData::kHomeAddress;
      case optimization_guide::proto::
          FormFillingRequest_RequestedData_CREDIT_CARD:
        return RequestedData::kCreditCard;
      case optimization_guide::proto::
          FormFillingRequest_RequestedData_CONTACT_INFORMATION:
        return RequestedData::kContactInformation;
      default:
        // A default is needed:
        // 1. To ease importing the actions_data.proto from an external
        //    repository. Otherwise, the actions_data.proto import would be
        //    blocked by the implementation here.
        // 2. Since an old build may receive a yet unimported enum value in a
        //    new proto message.
        NOTIMPLEMENTED();
        return RequestedData::kUnknown;
    }
  };

  std::vector<AttemptFormFillingToolRequest::FormFillingRequest> requests;
  for (const auto& request_proto : action.form_filling_requests()) {
    AttemptFormFillingToolRequest::FormFillingRequest request;
    request.requested_data =
        requested_data_enum_converter(request_proto.requested_data());
    if (base::FeatureList::IsEnabled(
            features::kGlicActorAutofillSectionLabel)) {
      request.section_label = request_proto.section_label();
    }
    for (const auto& trigger_field : request_proto.trigger_fields()) {
      std::optional<PageTarget> page_target = ToPageTarget(trigger_field);
      if (!page_target) {
        // One of the targets is invalid.
        return nullptr;
      }
      request.trigger_fields.push_back(*page_target);
    }
    requests.push_back(request);
  }

  return std::make_unique<AttemptFormFillingToolRequest>(
      actor_surface_handle, std::move(requests),
      action.credit_card_opaque_token());
}

std::unique_ptr<ToolRequest> CreateAttemptOtpFillingRequest(
    const AttemptOtpFillingAction& action) {
  if (!base::FeatureList::IsEnabled(
          features::kGlicActorAutofillOneTimePassword)) {
    return nullptr;
  }

  const ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }

  if (action.target_fields_size() == 0) {
    return nullptr;
  }

  std::vector<PageTarget> trigger_fields;
  for (const auto& target_field : action.target_fields()) {
    std::optional<PageTarget> page_target = ToPageTarget(target_field);
    if (!page_target) {
      // One of the targets is invalid.
      return nullptr;
    }
    trigger_fields.push_back(*page_target);
  }

  return std::make_unique<AttemptOtpFillingToolRequest>(
      actor_surface_handle, std::move(trigger_fields), action.for_signin(),
      ToActorOtpType(action.predicted_otp_type()));
}

std::unique_ptr<ToolRequest> CreateChangePasswordRequest(
    const ChangePasswordAction& action) {
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kChangePasswordTool)) {
    return nullptr;
  }

  const ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }

  std::optional<PageTarget> current_password_field;
  if (action.has_current_password_field()) {
    current_password_field = ToPageTarget(action.current_password_field());
    if (!current_password_field) {
      return nullptr;
    }
  }

  std::optional<PageTarget> new_password_field;
  if (action.has_new_password_field()) {
    new_password_field = ToPageTarget(action.new_password_field());
    if (!new_password_field) {
      return nullptr;
    }
  }

  std::optional<PageTarget> confirm_new_password_field;
  if (action.has_confirm_new_password_field()) {
    confirm_new_password_field =
        ToPageTarget(action.confirm_new_password_field());
    if (!confirm_new_password_field) {
      return nullptr;
    }
  }

  // Require at least one password field target otherwise the tool would
  // either be a no-op or act as a plain click tool.
  if (!current_password_field && !new_password_field &&
      !confirm_new_password_field) {
    return nullptr;
  }

  std::optional<PageTarget> confirm_button;
  if (action.has_confirm_button()) {
    confirm_button = ToPageTarget(action.confirm_button());
    if (!confirm_button) {
      return nullptr;
    }
  }

  return std::make_unique<ChangePasswordToolRequest>(
      actor_surface_handle, std::move(current_password_field),
      std::move(new_password_field), std::move(confirm_new_password_field),
      std::move(confirm_button));
}

std::unique_ptr<ToolRequest> CreateScriptToolRequest(
    const ScriptToolAction& action) {
  if (!base::FeatureList::IsEnabled(actor::kGlicActorEnableScriptTools)) {
    return nullptr;
  }

  const ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }

  if (!action.has_document_identifier()) {
    return nullptr;
  }

  std::optional<base::UnguessableToken> document_identifier =
      base::UnguessableToken::DeserializeFromString(
          action.document_identifier().serialized_token());
  if (!document_identifier) {
    return nullptr;
  }

  return std::make_unique<ScriptToolRequest>(
      actor_surface_handle, *document_identifier, action.tool_name(),
      action.input_arguments());
}

base::expected<std::unique_ptr<ToolRequest>, mojom::ActionResultCode>
CreateExecuteJsRequest(const ExecuteJsAction& action) {
  const ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  // Check enterprise eligibility before querying `kActorExecuteJsTool` when the
  // target surface is live, so unsolicited requests on blocked clients neither
  // activate the field trial nor attach the surface before failing.
  if (ActorSurface* actor_surface = actor_surface_handle.Get();
      actor_surface && actor_surface->GetWebContents() &&
      !ActorEnterprisePolicyChecker::IsExecuteJsAllowed(
          Profile::FromBrowserContext(
              actor_surface->GetWebContents()->GetBrowserContext()))) {
    return base::unexpected(mojom::ActionResultCode::kToolUnknown);
  }

  if (!base::FeatureList::IsEnabled(actor::kActorExecuteJsTool)) {
    return base::unexpected(mojom::ActionResultCode::kToolUnknown);
  }

  if (actor_surface_handle.is_null()) {
    return base::unexpected(mojom::ActionResultCode::kTabWentAway);
  }

  if (action.script_code().empty()) {
    return base::unexpected(mojom::ActionResultCode::kArgumentsInvalid);
  }

  std::optional<base::UnguessableToken> document_identifier =
      base::UnguessableToken::DeserializeFromString(
          action.document_identifier().serialized_token());
  if (!document_identifier) {
    return nullptr;
  }

  base::TimeDelta timeout = kExecuteJsDefaultTimeout;
  if (action.timeout_ms() > 0) {
    timeout =
        std::min(base::Milliseconds(action.timeout_ms()), kExecuteJsMaxTimeout);
  }

  return std::make_unique<ExecuteJsToolRequest>(
      actor_surface_handle, *document_identifier, action.script_code(),
      base::checked_cast<uint32_t>(timeout.InMilliseconds()));
}

std::unique_ptr<ToolRequest> CreateMediaControlRequest(
    const MediaControlAction& action) {
  const ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }

  switch (action.media_control_action_case()) {
    case MediaControlAction::kPlay:
      return std::make_unique<PlayMediaToolRequest>(actor_surface_handle);
    case MediaControlAction::kPause:
      return std::make_unique<PauseMediaToolRequest>(actor_surface_handle);
    case MediaControlAction::kSeek:
      return std::make_unique<SeekMediaToolRequest>(
          actor_surface_handle,
          base::Milliseconds(action.seek().seek_time_milliseconds()));
    default:
      return nullptr;
  }
}

std::unique_ptr<ToolRequest> CreateTranslatePageRequest(
    const TranslatePageAction& action) {
  const ActorSurfaceHandle actor_surface_handle = GetActorSurfaceHandle(action);
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }

  return std::make_unique<TranslatePageToolRequest>(
      actor_surface_handle,
      action.has_target_language() ? action.target_language() : "");
}

class ActorJournalFetchPageProgressListener
    : public page_content_annotations::FetchPageProgressListener {
 public:
  ActorJournalFetchPageProgressListener(
      base::SafeRef<AggregatedJournal> journal,
      const GURL& url,
      TaskId task_id)
      : journal_(journal), url_(url), task_id_(task_id) {}

  ~ActorJournalFetchPageProgressListener() override = default;

  void BeginScreenshot() override {
    screenshot_entry_ = journal_->CreatePendingAsyncEntry(
        url_, task_id_, journal_->AllocateDynamicTrackUUID(), "GrabScreenshot",
        {});
  }

  void EndScreenshot(std::optional<std::string> error) override {
    if (error.has_value()) {
      screenshot_entry_->EndEntry(
          JournalDetailsBuilder().AddError(*error).Build());
    } else {
      screenshot_entry_->EndEntry({});
    }
  }

  void ScreenshotCaptured(const SkBitmap& bitmap) override {}
  void ScreenshotRedacted(const SkBitmap& bitmap) override {}

  void BeginAPC() override {
    apc_entry_ = journal_->CreatePendingAsyncEntry(
        url_, task_id_, journal_->AllocateDynamicTrackUUID(), "GrabAPC", {});
  }

  void EndAPC(std::optional<std::string> error) override {
    if (error.has_value()) {
      apc_entry_->EndEntry(JournalDetailsBuilder().AddError(*error).Build());
    } else {
      apc_entry_->EndEntry({});
    }
  }

 private:
  base::SafeRef<AggregatedJournal> journal_;
  GURL url_;
  TaskId task_id_;
  std::unique_ptr<AggregatedJournal::PendingAsyncEntry> screenshot_entry_;
  std::unique_ptr<AggregatedJournal::PendingAsyncEntry> apc_entry_;
};

base::expected<std::unique_ptr<ToolRequest>, mojom::ActionResultCode>
CreateToolRequest(const optimization_guide::proto::Action& action) {
  TRACE_EVENT1("actor", "CreateToolRequest", "action_type",
               static_cast<int>(action.action_case()));
  switch (action.action_case()) {
    case optimization_guide::proto::Action::kClick: {
      const ClickAction& click_action = action.click();
      return CreateClickRequest(click_action);
    }
    case optimization_guide::proto::Action::kType: {
      const TypeAction& type_action = action.type();
      return CreateTypeRequest(type_action);
    }
    case optimization_guide::proto::Action::kScroll: {
      const ScrollAction& scroll_action = action.scroll();
      return CreateScrollRequest(scroll_action);
    }
    case optimization_guide::proto::Action::kMoveMouse: {
      const MoveMouseAction& move_mouse_action = action.move_mouse();
      return CreateMoveMouseRequest(move_mouse_action);
    }
    case optimization_guide::proto::Action::kDragAndRelease: {
      const DragAndReleaseAction& drag_action = action.drag_and_release();
      return CreateDragAndReleaseRequest(drag_action);
    }
    case optimization_guide::proto::Action::kSelect: {
      const SelectAction& select_action = action.select();
      return CreateSelectRequest(select_action);
    }
    case optimization_guide::proto::Action::kNavigate: {
      const NavigateAction& navigate_action = action.navigate();
      return CreateNavigateRequest(navigate_action);
    }
    case optimization_guide::proto::Action::kBack: {
      const HistoryBackAction& back_action = action.back();
      return CreateBackRequest(back_action);
    }
    case optimization_guide::proto::Action::kForward: {
      const HistoryForwardAction& forward_action = action.forward();
      return CreateForwardRequest(forward_action);
    }
    case optimization_guide::proto::Action::kWait: {
      const WaitAction& wait_action = action.wait();
      return CreateWaitRequest(wait_action);
    }
    case optimization_guide::proto::Action::kCreateTab: {
      const CreateTabAction& create_tab_action = action.create_tab();
      return CreateCreateTabRequest(create_tab_action);
    }
    case optimization_guide::proto::Action::kCloseTab: {
      const CloseTabAction& close_tab_action = action.close_tab();
      return CreateCloseTabRequest(close_tab_action);
    }
    case optimization_guide::proto::Action::kActivateTab: {
      const ActivateTabAction& activate_tab_action = action.activate_tab();
      return CreateActivateTabRequest(activate_tab_action);
    }
    case optimization_guide::proto::Action::kAttemptLogin: {
      const AttemptLoginAction& attempt_login_action = action.attempt_login();
      return CreateAttemptLoginRequest(attempt_login_action);
    }
    case optimization_guide::proto::Action::kAttemptFormFilling: {
      const AttemptFormFillingAction& attempt_form_fill_action =
          action.attempt_form_filling();
      return CreateAttemptFormFillingRequest(attempt_form_fill_action);
    }
    case optimization_guide::proto::Action::kAttemptOtpFilling: {
      const AttemptOtpFillingAction& attempt_otp_fill_action =
          action.attempt_otp_filling();
      return CreateAttemptOtpFillingRequest(attempt_otp_fill_action);
    }
    case optimization_guide::proto::Action::kChangePassword: {
      const ChangePasswordAction& change_password_action =
          action.change_password();
      return CreateChangePasswordRequest(change_password_action);
    }
    case optimization_guide::proto::Action::kScriptTool: {
      const ScriptToolAction& script_tool_action = action.script_tool();
      return CreateScriptToolRequest(script_tool_action);
    }
    case optimization_guide::proto::Action::kExecuteJs: {
      const ExecuteJsAction& execute_js_action = action.execute_js();
      return CreateExecuteJsRequest(execute_js_action);
    }
    case optimization_guide::proto::Action::kScrollTo: {
      const ScrollToAction& scroll_to_action = action.scroll_to();
      return CreateScrollToRequest(scroll_to_action);
    }
    case optimization_guide::proto::Action::kMediaControl: {
      const MediaControlAction& media_control_action = action.media_control();
      return CreateMediaControlRequest(media_control_action);
    }
    case optimization_guide::proto::Action::kTranslatePage: {
      const TranslatePageAction& translate_page_action =
          action.translate_page();
      return CreateTranslatePageRequest(translate_page_action);
    }
    case optimization_guide::proto::Action::kCreateWindow: {
      const CreateWindowAction& create_window_action = action.create_window();
      return CreateCreateWindowRequest(create_window_action);
    }
    case optimization_guide::proto::Action::kCloseWindow: {
      const CloseWindowAction& close_window_action = action.close_window();
      return CreateCloseWindowRequest(close_window_action);
    }
    case optimization_guide::proto::Action::kActivateWindow: {
      const ActivateWindowAction& activate_window_action =
          action.activate_window();
      return CreateActivateWindowRequest(activate_window_action);
    }
#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
    case optimization_guide::proto::Action::kLoadAndExtractContent: {
      const LoadAndExtractContentAction& load_and_extract_content_action =
          action.load_and_extract_content();
      return CreateLoadAndExtractContentRequest(
          load_and_extract_content_action);
    }
#endif  // !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
    case optimization_guide::proto::Action::kClickToUpload: {
      const ClickToUploadAction& click_to_upload_action =
          action.click_to_upload();
      return CreateClickToUploadRequest(click_to_upload_action);
    }
    case optimization_guide::proto::Action::kYieldToUser:
      NOTIMPLEMENTED();
      break;
    case optimization_guide::proto::Action::ACTION_NOT_SET:
      ACTOR_LOG() << "Action Type Not Set!";
      break;
    default:
      NOTIMPLEMENTED();
      break;
  }

  return base::unexpected(mojom::ActionResultCode::kArgumentsInvalid);
}

using ActuationCapability = apc::RuleMetadata::ActuationCapability;

// A callable that maps a `T` tool request to `kCapability`. Used to build
// `kGetCapabilityFn` below.
template <typename T, ActuationCapability kCapability>
constexpr auto ToCapability =
    [](const T&) -> ActuationCapability { return kCapability; };

// `CAPABILITY_UNKNOWN` is never added to a rule's `allowed_tools`, so it is
// never allowed by a `TaskPolicyConfig`.
template <typename T>
constexpr auto ToUnknown =
    ToCapability<T, apc::RuleMetadata::CAPABILITY_UNKNOWN>;

// Maps each `ToolRequestVariant` alternative to its `ActuationCapability`. The
// build flags mirror `ToolRequestVariant`, which omits those types on Android.
constexpr absl::Overload kGetCapabilityFn{
    ToCapability<ActivateTabToolRequest,
                 apc::RuleMetadata::CAPABILITY_ACTIVATE_TAB>,
    ToCapability<AttemptLoginToolRequest,
                 apc::RuleMetadata::CAPABILITY_ATTEMPT_LOGIN>,
    ToCapability<AttemptFormFillingToolRequest,
                 apc::RuleMetadata::CAPABILITY_ATTEMPT_FORM_FILLING>,
    ToCapability<AttemptOtpFillingToolRequest,
                 apc::RuleMetadata::CAPABILITY_ATTEMPT_OTP_FILLING>,
    ToCapability<ChangePasswordToolRequest,
                 apc::RuleMetadata::CAPABILITY_CHANGE_PASSWORD>,
    ToCapability<ClickToolRequest, apc::RuleMetadata::CAPABILITY_CLICK>,
    ToCapability<CloseTabToolRequest, apc::RuleMetadata::CAPABILITY_CLOSE_TAB>,
    ToCapability<CreateTabToolRequest,
                 apc::RuleMetadata::CAPABILITY_CREATE_TAB>,
    ToCapability<DragAndReleaseToolRequest,
                 apc::RuleMetadata::CAPABILITY_DRAG_AND_RELEASE>,
    ToCapability<ExecuteJsToolRequest,
                 apc::RuleMetadata::CAPABILITY_EXECUTE_JS>,
    ToCapability<FileUploadToolRequest,
                 apc::RuleMetadata::CAPABILITY_CLICK_TO_UPLOAD>,
    ToCapability<HistoryBackToolRequest, apc::RuleMetadata::CAPABILITY_BACK>,
    ToCapability<HistoryForwardToolRequest,
                 apc::RuleMetadata::CAPABILITY_FORWARD>,
    ToCapability<MoveMouseToolRequest,
                 apc::RuleMetadata::CAPABILITY_MOVE_MOUSE>,
    ToCapability<NavigateToolRequest, apc::RuleMetadata::CAPABILITY_NAVIGATE>,
    ToCapability<PauseMediaToolRequest,
                 apc::RuleMetadata::CAPABILITY_MEDIA_CONTROL>,
    ToCapability<PlayMediaToolRequest,
                 apc::RuleMetadata::CAPABILITY_MEDIA_CONTROL>,
    ToCapability<ScriptToolRequest, apc::RuleMetadata::CAPABILITY_SCRIPT_TOOL>,
    ToCapability<ScrollToolRequest, apc::RuleMetadata::CAPABILITY_SCROLL>,
    ToCapability<ScrollToToolRequest, apc::RuleMetadata::CAPABILITY_SCROLL_TO>,
    ToCapability<SeekMediaToolRequest,
                 apc::RuleMetadata::CAPABILITY_MEDIA_CONTROL>,
    ToCapability<SelectToolRequest, apc::RuleMetadata::CAPABILITY_SELECT>,
    ToCapability<TranslatePageToolRequest,
                 apc::RuleMetadata::CAPABILITY_TRANSLATE_PAGE>,
    ToCapability<TypeToolRequest, apc::RuleMetadata::CAPABILITY_TYPE>,
    ToCapability<WaitToolRequest, apc::RuleMetadata::CAPABILITY_WAIT>,
    ToCapability<ActivateWindowToolRequest,
                 apc::RuleMetadata::CAPABILITY_ACTIVATE_WINDOW>,
    ToCapability<CloseWindowToolRequest,
                 apc::RuleMetadata::CAPABILITY_CLOSE_WINDOW>,
    ToCapability<CreateWindowToolRequest,
                 apc::RuleMetadata::CAPABILITY_CREATE_WINDOW>,
#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
    ToCapability<LoadAndExtractContentToolRequest,
                 apc::RuleMetadata::CAPABILITY_LOAD_AND_EXTRACT_CONTENT>,
#endif  // !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)

    // Tools that don't have an `ActuationCapability` in the proto yet.
    ToUnknown<AddBookmarkToolRequest>,
    ToUnknown<CloseGeminiPanelToolRequest>,
    ToUnknown<EnterFullscreenToolRequest>,
    ToUnknown<ExitFullscreenToolRequest>,
    ToUnknown<FindAndHighlightToolRequest>,
    ToUnknown<GetPointerToolRequest>,
    ToUnknown<GetScreenshotToolRequest>,
    ToUnknown<OpenKnownPageToolRequest>,
    ToUnknown<OpenUrlToolRequest>,
    ToUnknown<PromptGeminiPanelToolRequest>,
    ToUnknown<ReloadPageToolRequest>,
    ToUnknown<RemoveBookmarkToolRequest>,
    ToUnknown<ScrollPageToolRequest>,
    ToUnknown<SiteBasedSearchToolRequest>,
    ToUnknown<SwitchTabToolRequest>,
    ToUnknown<UndoCloseTabToolRequest>,
    ToUnknown<TemplateUrlSearchToolRequest>,
};

}  // namespace

base::expected<std::vector<std::unique_ptr<ToolRequest>>,
               std::pair<size_t, mojom::ActionResultCode>>
BuildToolRequest(const optimization_guide::proto::Actions& actions) {
  TRACE_EVENT0("actor", "BuildToolRequest");
  std::vector<std::unique_ptr<ToolRequest>> requests;
  requests.reserve(actions.actions_size());
  for (int i = 0; i < actions.actions_size(); ++i) {
    auto result = CreateToolRequest(actions.actions().at(i));
    if (!result.has_value()) {
      return base::unexpected(
          std::make_pair(base::checked_cast<size_t>(i), result.error()));
    }
    auto& tool_request = result.value();
    if (!tool_request) {
      return base::unexpected(
          std::make_pair(base::checked_cast<size_t>(i),
                         mojom::ActionResultCode::kArgumentsInvalid));
    }
    requests.push_back(std::move(tool_request));
  }

  return requests;
}

bool ValidateActionsAreScriptTools(
    const optimization_guide::proto::Actions& actions) {
  for (const auto& action : actions.actions()) {
    if (action.action_case() !=
        optimization_guide::proto::Action::kScriptTool) {
      return false;
    }
  }
  return true;
}

namespace {

tabs::TabInterface* FindTabForDocumentIdentifier(
    Profile& profile,
    std::string_view token,
    tabs::TabInterface* active_tab) {
  if (token.empty() ||
      !base::UnguessableToken::DeserializeFromString(token).has_value()) {
    return nullptr;
  }

  if (active_tab && active_tab->GetContents() &&
      active_tab->GetContents()->GetBrowserContext() == &profile &&
      optimization_guide::GetRenderFrameForDocumentIdentifier(
          *active_tab->GetContents(), token)) {
    return active_tab;
  }

  tabs::TabInterface* matching_tab = nullptr;
  auto check_browser = [&token, &matching_tab,
                        active_tab](BrowserWindowInterface* browser) {
    TabListInterface* tab_list = TabListInterface::From(browser);
    if (!tab_list) {
      return true;
    }
    const std::vector<tabs::TabInterface*> tabs = tab_list->GetAllTabs();
    auto it = std::ranges::find_if(tabs, [&](tabs::TabInterface* tab) {
      return tab && tab != active_tab && tab->GetContents() &&
             optimization_guide::GetRenderFrameForDocumentIdentifier(
                 *tab->GetContents(), token);
    });
    if (it != tabs.end()) {
      matching_tab = *it;
      return false;
    }
    return true;
  };

#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
  if (auto* browser_collection =
          ProfileBrowserCollection::GetForProfile(&profile)) {
    browser_collection->ForEach(check_browser,
                                BrowserCollection::Order::kActivation);
  }
#else
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&profile, &check_browser](BrowserWindowInterface* browser) {
        if (browser->GetProfile() != &profile) {
          return true;
        }
        return check_browser(browser);
      },
      BrowserCollection::Order::kActivation);
#endif
  return matching_tab;
}

}  // namespace

// Normally tab IDs should be pre-populated before action execution; this
// function exists primarily to support the Glic experimental triggering path
// where callers provide document identifiers instead of tab IDs.
// TODO(crbug.com/541366310): Remove or consolidate once callers populate tab
// IDs directly.
bool PopulateTabIdsForScriptToolActions(
    Profile& profile,
    optimization_guide::proto::Actions& actions,
    tabs::TabInterface* active_tab) {
  CHECK(base::FeatureList::IsEnabled(
      features::kGlicExperimentalTriggeringScriptTools));
  std::map<std::string, tabs::TabInterface*, std::less<>> resolved_tabs;

  for (auto& action : *actions.mutable_actions()) {
    if (action.action_case() !=
        optimization_guide::proto::Action::kScriptTool) {
      continue;
    }

    auto& script_tool = *action.mutable_script_tool();
    if (script_tool.has_tab_id() && script_tool.tab_id() > 0) {
      continue;
    }

    if (!script_tool.has_document_identifier() ||
        script_tool.document_identifier().serialized_token().empty()) {
      return false;
    }

    const std::string& doc_token =
        script_tool.document_identifier().serialized_token();

    auto [it, inserted] = resolved_tabs.try_emplace(doc_token, nullptr);
    if (inserted) {
      it->second = FindTabForDocumentIdentifier(profile, doc_token, active_tab);
    }
    tabs::TabInterface* tab = it->second;

    if (!tab) {
      return false;
    }

    // `tab_id` holds an actor surface ID.
    ActorSurfaceHandle actor_surface_handle =
        ActorSurfaceHandle::From(tab->GetHandle());
    if (actor_surface_handle.is_null()) {
      return false;
    }
    script_tool.set_tab_id(actor_surface_handle.raw_value());
  }

  return true;
}

void FillInTabObservation(
    const page_content_annotations::FetchPageContextResult& fetch_result,
    apc::TabObservation& tab_observation) {
  TRACE_EVENT0("actor", "FillInTabObservation");
  if (fetch_result.screenshot_result.has_value()) {
    auto& data = fetch_result.screenshot_result->screenshot_data;
    if (data.size() != 0) {
      tab_observation.set_screenshot_mime_type(
          fetch_result.screenshot_result->mime_type);
      // TODO(bokan): Can we avoid a copy here?
      tab_observation.set_screenshot(data.data(), data.size());
    }
  }

  if (fetch_result.screenshot_info.has_value()) {
    *tab_observation.mutable_screenshot_info() = *fetch_result.screenshot_info;
  }

  if (fetch_result.annotated_page_content_result.has_value()) {
    *tab_observation.mutable_annotated_page_content() =
        fetch_result.annotated_page_content_result->proto;
    if (fetch_result.annotated_page_content_result->metadata) {
      auto* proto_metadata = tab_observation.mutable_metadata();
      const auto& mojom_metadata =
          *fetch_result.annotated_page_content_result->metadata;
      for (const auto& mojom_frame_metadata : mojom_metadata.frame_metadata) {
        auto* proto_frame_metadata = proto_metadata->add_frame_metadata();
        proto_frame_metadata->set_url(mojom_frame_metadata->url.spec());
        for (const auto& mojom_meta_tag : mojom_frame_metadata->meta_tags) {
          auto* proto_meta_tag = proto_frame_metadata->add_meta_tags();
          proto_meta_tag->set_name(mojom_meta_tag->name);
          proto_meta_tag->set_content(mojom_meta_tag->content);
        }
      }
    }
  }
}

namespace {

base::expected<std::string_view, std::string_view> ConvertProtocol(
    optimization_guide::proto::Protocol protocol) {
  switch (protocol) {
    case optimization_guide::proto::Protocol::PROTOCOL_HTTPS:
      return base::ok(url::kHttpsScheme);
    case optimization_guide::proto::Protocol::PROTOCOL_HTTP:
      return base::ok(url::kHttpScheme);
    case optimization_guide::proto::Protocol::PROTOCOL_WSS:
      return base::ok(url::kWssScheme);
    case optimization_guide::proto::Protocol::PROTOCOL_WS:
      return base::ok(url::kWsScheme);
    case optimization_guide::proto::Protocol::PROTOCOL_UNKNOWN:
    default:
      return base::unexpected("Unknown protocol");
  }
}

base::expected<net::SchemefulSite, std::string_view> ConvertSite(
    const optimization_guide::proto::Site& site) {
  if (!site.has_domain()) {
    return base::unexpected("Site message is missing domain");
  }
  ASSIGN_OR_RETURN(std::string_view protocol, ConvertProtocol(site.protocol()));
  net::SchemefulSite converted_site(GURL(
      base::StrCat({protocol, url::kStandardSchemeSeparator, site.domain()})));
  if (converted_site.GetURL().host() != site.domain()) {
    return base::unexpected("SchemefulSite domain does not match the message");
  }
  return converted_site;
}

base::expected<url::Origin, std::string_view> ConvertOrigin(
    const optimization_guide::proto::Origin& origin) {
  if (!origin.has_host()) {
    return base::unexpected("Origin message is missing host");
  }
  ASSIGN_OR_RETURN(std::string_view protocol,
                   ConvertProtocol(origin.protocol()));
  std::string port =
      origin.has_port()
          ? base::StrCat({":", base::NumberToString(origin.port())})
          : "";
  return url::Origin::Create(GURL(base::StrCat(
      {protocol, url::kStandardSchemeSeparator, origin.host(), port})));
}

base::expected<origin_gating::TaskPolicyConfig::Location, std::string_view>
ConvertLocation(const optimization_guide::proto::Location& location) {
  switch (location.identifier_oneof_case()) {
    case optimization_guide::proto::Location::kWildcard:
      return origin_gating::TaskPolicyConfig::Location(
          origin_gating::TaskPolicyConfig::Wildcard());
    case optimization_guide::proto::Location::kSite: {
      ASSIGN_OR_RETURN(net::SchemefulSite site, ConvertSite(location.site()));
      return origin_gating::TaskPolicyConfig::Location(std::move(site));
    }
    case optimization_guide::proto::Location::kOrigin: {
      ASSIGN_OR_RETURN(url::Origin origin, ConvertOrigin(location.origin()));
      return origin_gating::TaskPolicyConfig::Location(std::move(origin));
    }
    case optimization_guide::proto::Location::IDENTIFIER_ONEOF_NOT_SET:
      return base::unexpected("Location missing value");
    default:
      return base::unexpected("Unknown location type");
  }
}

base::expected<origin_gating::TaskPolicyConfig::Rule, std::string_view>
ConvertRule(const optimization_guide::proto::LocationRule& location_rule) {
  absl::flat_hash_set<origin_gating::TaskPolicyConfig::Location>
      navigation_sources;
  navigation_sources.reserve(location_rule.navigation_sources_size());
  for (const auto& nav_source : location_rule.navigation_sources()) {
    if (!nav_source.has_source()) {
      return base::unexpected("NavigationSource has no source location set");
    }
    ASSIGN_OR_RETURN(origin_gating::TaskPolicyConfig::Location source,
                     ConvertLocation(nav_source.source()));
    navigation_sources.insert(source);
  }
  origin_gating::TaskPolicyConfig::Rule::ResourceSet resources;
  for (const auto& resource : location_rule.metadata().accessible_resources()) {
    switch (resource) {
      case optimization_guide::proto::RuleMetadata::RESOURCE_SESSION:
        resources.Put(
            origin_gating::TaskPolicyConfig::Rule::Resource::kSession);
        break;
      case optimization_guide::proto::RuleMetadata::RESOURCE_UNKNOWN:
        break;
    }
  }
  return origin_gating::TaskPolicyConfig::Rule(
      std::move(navigation_sources), resources,
      ConvertCapabilitiesToTools(location_rule.metadata()));
}

apc::TabObservation::TabObservationResult ToTabObservationResult(
    FetchPageContextError error) {
  switch (error) {
    case FetchPageContextError::kUnknown:
      return apc::TabObservation::TAB_OBSERVATION_UNKNOWN_ERROR;
    case FetchPageContextError::kWebContentsChanged:
      return apc::TabObservation::TAB_OBSERVATION_WEB_CONTENTS_CHANGED;
    case FetchPageContextError::kPageContextNotEligible:
      return apc::TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE;
    case FetchPageContextError::kWebContentsWentAway:
      return apc::TabObservation::TAB_OBSERVATION_TAB_WENT_AWAY;
  }
}

void FetchCallback(ActorSurfaceHandle actor_surface_handle,
                   base::WeakPtr<Profile> profile,
                   TaskId task_id,
                   base::RepeatingClosure barrier,
                   apc::TabObservation* tab_observation,
                   std::vector<actor::ToolResultWithLatencyInfo> action_results,
                   base::TimeTicks start_time,
                   base::TimeTicks fetch_context_time,
                   apc::ActionsResult_LatencyInformation* latency_info,
                   ActorKeyedService::TabObservationResult result) {
  TRACE_EVENT0("actor", "FetchCallback");
  CHECK(tab_observation);
  CHECK(latency_info);
  base::ScopedClosureRunner run_barrier_at_return(barrier);

  if (!profile) {
    return;
  }

  auto* actor_service = actor::ActorKeyedService::Get(profile.get());
  ActorSurface* const actor_surface = actor_surface_handle.Get();

  if (!GetTabObservationResultOverrideForTesting().is_null()) {
    // TODO(bokan): result might not have a value in which case this CHECKs (but
    // this is a test-only issue).
    GetTabObservationResultOverrideForTesting().Run(tab_observation,  // IN-TEST
                                                    **result);
    return;
  }

  if (!actor_surface || !actor_surface->GetWebContents()) {
    actor_service->GetJournal().Log(GURL(), task_id, "FetchCallback",
                                    JournalDetailsBuilder()
                                        .Add("tabId", tab_observation->id())
                                        .AddError("TabWentAway")
                                        .Build());
    tab_observation->set_result(
        apc::TabObservation::TAB_OBSERVATION_TAB_WENT_AWAY);
    return;
  }

  if (actor_surface->GetWebContents()->IsCrashed()) {
    actor_service->GetJournal().Log(GURL(), task_id, "FetchCallback",
                                    JournalDetailsBuilder()
                                        .Add("tabId", tab_observation->id())
                                        .AddError("Page crashed")
                                        .Build());
    tab_observation->set_result(
        apc::TabObservation::TAB_OBSERVATION_PAGE_CRASHED);
    return;
  }

  if (std::optional<std::string> error_message =
          ActorKeyedService::ExtractErrorMessageIfFailed(result)) {
    actor_service->GetJournal().Log(
        GURL(), task_id, *error_message,
        JournalDetailsBuilder().Add("tabId", tab_observation->id()).Build());
  }

  if (!result.has_value()) {
    tab_observation->set_result(
        ToTabObservationResult(result.error().error_code));
    return;
  }

  FetchPageContextResult& fetch_result = **result;
  bool has_apc = fetch_result.annotated_page_content_result.has_value();
  RecordPageContextApcStatus(
      has_apc ? optimization_guide::AIPageContentExtractionStatus::kSuccess
              : fetch_result.annotated_page_content_result.error().status);
  tab_observation->set_annotated_page_content_result(
      has_apc ? apc::TabObservation::ANNOTATED_PAGE_CONTENT_OK
              : ToAnnotatedPageContentResult(
                    fetch_result.annotated_page_content_result.error().status));

  bool has_screenshot = fetch_result.screenshot_result.has_value();
  bool screenshot_required =
      !base::FeatureList::IsEnabled(actor::kGlicActorSkipScreenshot);
  if (screenshot_required) {
    RecordPageContextScreenshotStatus(
        has_screenshot
            ? page_content_annotations::ScreenshotCaptureStatus::kSuccess
            : fetch_result.screenshot_result.error().status);
  }
  tab_observation->set_screenshot_result(
      has_screenshot || !screenshot_required
          ? apc::TabObservation::SCREENSHOT_OK
          : ToScreenshotResult(fetch_result.screenshot_result.error().status));

  // Context for actor observations should always have an APC. It should also
  // have a screenshot unless it was skipped.
  if (!has_apc || (screenshot_required && !has_screenshot)) {
    tab_observation->set_result(
        apc::TabObservation::TAB_OBSERVATION_FETCH_ERROR);
    return;
  }

  tab_observation->set_result(apc::TabObservation::TAB_OBSERVATION_OK);
  {
    apc::ActionsResult_LatencyInformation_LatencyStep* latency_step =
        latency_info->add_latency_steps();
    latency_step->mutable_annotated_page_content()->set_id(
        tab_observation->id());
    latency_step->set_latency_start_ms(
        (fetch_context_time - start_time).InMilliseconds());
    latency_step->set_latency_stop_ms(
        (fetch_result.annotated_page_content_result.value().end_time -
         start_time)
            .InMilliseconds());
    RecordPageContextApcDuration(
        fetch_result.annotated_page_content_result.value().end_time -
        fetch_context_time);
  }

  if (has_screenshot) {
    apc::ActionsResult_LatencyInformation_LatencyStep* latency_step =
        latency_info->add_latency_steps();
    latency_step->mutable_screenshot()->set_id(tab_observation->id());
    latency_step->set_latency_start_ms(
        (fetch_context_time - start_time).InMilliseconds());
    latency_step->set_latency_stop_ms(
        (fetch_result.screenshot_result.value().end_time - start_time)
            .InMilliseconds());
    RecordPageContextScreenshotDuration(
        fetch_result.screenshot_result.value().end_time - fetch_context_time);
  }

  // TODO(khushalsagar): Remove this once consumers use ActionResults for script
  // tool results.
  CopyScriptToolResults(*fetch_result.annotated_page_content_result->proto
                             .mutable_main_frame_data(),
                        action_results);

  FillInTabObservation(fetch_result, *tab_observation);
}

}  // namespace

void SetTabObservationResultOverrideForTesting(  // IN-TEST
    base::RepeatingCallback<void(
        optimization_guide::proto::TabObservation*,
        const page_content_annotations::FetchPageContextResult&)> callback) {
  GetTabObservationResultOverrideForTesting() = callback;  // IN-TEST
}

TabObservationResultOverrideCallback&
GetTabObservationResultOverrideForTesting() {
  static base::NoDestructor<TabObservationResultOverrideCallback> callback;
  return *callback;
}

apc::TabObservation::AnnotatedPageContentResult ToAnnotatedPageContentResult(
    AIPageContentExtractionStatus status) {
  switch (status) {
    case AIPageContentExtractionStatus::kSuccess:
      return apc::TabObservation::ANNOTATED_PAGE_CONTENT_OK;
    case AIPageContentExtractionStatus::kMainFrameTimeout:
      return apc::TabObservation::ANNOTATED_PAGE_CONTENT_TIMEOUT;
    case AIPageContentExtractionStatus::kUnknown:
    case AIPageContentExtractionStatus::kMainFrameNotLive:
    case AIPageContentExtractionStatus::
        kMainFrameEmptyOrDisconnectedRendererResponse:
    case AIPageContentExtractionStatus::kMainFrameRedacted:
    case AIPageContentExtractionStatus::kMainFrameTornDown:
    case AIPageContentExtractionStatus::kAttributeTypeMismatch:
    case AIPageContentExtractionStatus::kMissingIframeData:
    case AIPageContentExtractionStatus::kSubframeTornDown:
    case AIPageContentExtractionStatus::kIframeNotChildOfCurrentFrame:
    case AIPageContentExtractionStatus::kRemoteFrameHasChildNodes:
    case AIPageContentExtractionStatus::kRemoteFrameHasInlineContent:
    case AIPageContentExtractionStatus::kLocalFrameMissingContent:
    case AIPageContentExtractionStatus::kUnexpectedIframeInPopup:
      return apc::TabObservation::ANNOTATED_PAGE_CONTENT_ERROR;
  }
}

apc::TabObservation::ScreenshotResult ToScreenshotResult(
    ScreenshotCaptureStatus status) {
  switch (status) {
    case ScreenshotCaptureStatus::kSuccess:
      return apc::TabObservation::SCREENSHOT_OK;
    case ScreenshotCaptureStatus::kTimeout:
      return apc::TabObservation::SCREENSHOT_TIMEOUT;
    case ScreenshotCaptureStatus::kUnknown:
    case ScreenshotCaptureStatus::kNoViewOrSurface:
    case ScreenshotCaptureStatus::kCopyFromSurfaceError:
    case ScreenshotCaptureStatus::kPaintPreviewError:
    case ScreenshotCaptureStatus::kRedactionError:
    case ScreenshotCaptureStatus::kEncodingError:
    case ScreenshotCaptureStatus::kBlockedByEnterprisePolicy:
      return apc::TabObservation::SCREENSHOT_ERROR;
  }
}

std::optional<
    page_content_annotations::ScreenshotOptions::ScreenshotCollectionOptions>
GetScreenshotCollectionOptions(
    const optimization_guide::proto::Actions& actions) {
  if (!actions.has_screenshot_options()) {
    return std::nullopt;
  }
  const auto& screenshot_collection_options = actions.screenshot_options();
  page_content_annotations::ScreenshotOptions::ScreenshotCollectionOptions
      screenshot_collection_options_value;
  screenshot_collection_options_value.max_width =
      screenshot_collection_options.max_width();
  screenshot_collection_options_value.max_height =
      screenshot_collection_options.max_height();
  if (screenshot_collection_options.has_compression_quality()) {
    switch (screenshot_collection_options.compression_quality()) {
      case optimization_guide::proto::CompressionQuality::
          COMPRESSION_QUALITY_LOW:
        screenshot_collection_options_value.screenshot_compression_quality =
            page_content_annotations::ScreenshotOptions::
                ScreenshotCompressionQuality::kLow;
        break;
      case optimization_guide::proto::CompressionQuality::
          COMPRESSION_QUALITY_MEDIUM:
        screenshot_collection_options_value.screenshot_compression_quality =
            page_content_annotations::ScreenshotOptions::
                ScreenshotCompressionQuality::kMedium;
        break;
      case optimization_guide::proto::CompressionQuality::
          COMPRESSION_QUALITY_HIGH:
        screenshot_collection_options_value.screenshot_compression_quality =
            page_content_annotations::ScreenshotOptions::
                ScreenshotCompressionQuality::kHigh;
        break;
      case optimization_guide::proto::CompressionQuality::
          COMPRESSION_QUALITY_NONE:
        screenshot_collection_options_value.screenshot_compression_quality =
            page_content_annotations::ScreenshotOptions::
                ScreenshotCompressionQuality::kNone;
        break;
      default:
        break;
    }
  }
  if (screenshot_collection_options.has_screenshot_format()) {
    switch (screenshot_collection_options.screenshot_format()) {
      case optimization_guide::proto::ScreenshotImageFormat::
          SCREENSHOT_IMAGE_FORMAT_JPEG:
        screenshot_collection_options_value.screenshot_image_format =
            page_content_annotations::ScreenshotOptions::ScreenshotImageFormat::
                kJpeg;
        break;
      case optimization_guide::proto::ScreenshotImageFormat::
          SCREENSHOT_IMAGE_FORMAT_PNG:
        screenshot_collection_options_value.screenshot_image_format =
            page_content_annotations::ScreenshotOptions::ScreenshotImageFormat::
                kPng;
        break;
      case optimization_guide::proto::ScreenshotImageFormat::
          SCREENSHOT_IMAGE_FORMAT_WEBP:
        screenshot_collection_options_value.screenshot_image_format =
            page_content_annotations::ScreenshotOptions::ScreenshotImageFormat::
                kWebp;
        break;
      default:
        break;
    }
  }

  return screenshot_collection_options_value;
}

apc::ExecuteJsResult::JavaScriptDialog::Type ToProtoJavaScriptDialogType(
    JavaScriptDialogType type) {
  switch (type) {
    case JavaScriptDialogType::kAlert:
      return apc::ExecuteJsResult::JavaScriptDialog::TYPE_ALERT;
    case JavaScriptDialogType::kConfirm:
      return apc::ExecuteJsResult::JavaScriptDialog::TYPE_CONFIRM;
    case JavaScriptDialogType::kPrompt:
      return apc::ExecuteJsResult::JavaScriptDialog::TYPE_PROMPT;
  }
  NOTREACHED();
}

bool IsExecuteJsToolName(std::string_view tool_name) {
  return tool_name == ExecuteJsToolRequest::kName;
}

int32_t GetObservationIdForTab(tabs::TabHandle tab_handle) {
  return ActorSurfaceHandle::From(tab_handle).raw_value();
}

void BuildActionsResultWithObservations(
    content::BrowserContext& browser_context,
    base::TimeTicks actions_start_time,
    std::vector<actor::ToolResultWithLatencyInfo> action_results,
    const ActorTask& task,
    bool skip_async_observation_information,
    std::optional<page_content_annotations::ScreenshotOptions::
                      ScreenshotCollectionOptions>
        screenshot_collection_options,
    base::OnceCallback<
        void(base::TimeTicks actions_start_time,
             std::vector<actor::ToolResultWithLatencyInfo> action_results,
             actor::TaskId task_id,
             bool skip_async_observation_information,
             std::optional<page_content_annotations::ScreenshotOptions::
                               ScreenshotCollectionOptions>
                 screenshot_collection_options,
             std::unique_ptr<apc::ActionsResult>,
             std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry>)>
        callback) {
  TRACE_EVENT0("actor", "BuildActionsResultWithObservations");
  auto* profile = Profile::FromBrowserContext(&browser_context);
  auto* actor_service = actor::ActorKeyedService::Get(profile);
  CHECK(actor_service);

  mojom::ActionResultCode result_code = mojom::ActionResultCode::kOk;
  std::optional<size_t> index_of_failed_action;
  ExtractErrorResult(action_results, result_code, index_of_failed_action);

  std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry> journal_entry =
      actor_service->GetJournal().CreatePendingAsyncEntry(
          GURL(), task.id(), MakeBrowserTrackUUID(task.id()),
          "BuildActionsResultWithObservations",
          JournalDetailsBuilder()
              .Add("result_code", base::ToString(result_code))
              .Add("index_of_failed_action",
                   index_of_failed_action.has_value()
                       ? base::ToString(*index_of_failed_action)
                       : std::string("<empty>"))
              .Add("skip_async_observation_information",
                   skip_async_observation_information)
              .Add("action_results", action_results.size())
              .Build());

  auto response = std::make_unique<apc::ActionsResult>();

  response->set_action_result(static_cast<int32_t>(result_code));
  if (index_of_failed_action) {
    response->set_index_of_failed_action(*index_of_failed_action);
  }
  CopyScriptToolResults(*response, action_results);
  CopyExecuteJsResults(*response, action_results);

  for (const auto& action_result : action_results) {
    const mojom::ActionResult& result =
        *action_result.tool_result.deprecated_action_result();
    if (action_result.tool_result.Ok()) {
      response->add_extra_information(result.message);
    } else {
      // In case of an error, the message is copied to `error_message` instead.
      response->add_extra_information(std::string());
    }
  }

  apc::ActionsResult_LatencyInformation* latency_info =
      response->mutable_latency_information();
  for (size_t i = 0; i < action_results.size(); ++i) {
    auto& action_result = action_results.at(i);
    const mojom::ActionResult& result =
        *action_result.tool_result.deprecated_action_result();
    CHECK(result.execution_end_time);
    {
      apc::ActionsResult_LatencyInformation_LatencyStep* latency_step =
          latency_info->add_latency_steps();
      latency_step->mutable_action()->set_action_index(i);
      latency_step->set_latency_start_ms(
          (action_result.start_time - actions_start_time).InMilliseconds());
      latency_step->set_latency_stop_ms(
          (*result.execution_end_time - actions_start_time).InMilliseconds());
    }
    // Don't report a page stabilization time if the start and end
    // are the same. Not every tool needs stabilization.
    if (*result.execution_end_time != action_result.end_time) {
      apc::ActionsResult_LatencyInformation_LatencyStep* latency_step =
          latency_info->add_latency_steps();
      latency_step->mutable_page_stabilization()->set_action_index(i);
      latency_step->set_latency_start_ms(
          (*result.execution_end_time - actions_start_time).InMilliseconds());
      latency_step->set_latency_stop_ms(
          (action_result.end_time - actions_start_time).InMilliseconds());
    }
    if (!action_result.tool_result.Ok()) {
      CHECK_EQ(*index_of_failed_action, i);
      response->set_error_message(result.message);
    }
  }

#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
  ProfileBrowserCollection::GetForProfile(profile)->ForEach(
      [&response](BrowserWindowInterface* browser) {
        apc::WindowObservation* window_observation = response->add_windows();
        window_observation->set_id(browser->GetSessionID().id());
        window_observation->set_active(browser->IsActive());

        if (tabs::TabInterface* tab = browser->GetActiveTabInterface()) {
          window_observation->set_activated_tab_id(
              GetObservationIdForTab(tab->GetHandle()));
        }

        for (const tabs::TabInterface* tab : *browser->GetTabStripModel()) {
          window_observation->add_tab_ids(
              GetObservationIdForTab(tab->GetHandle()));
        }
        return true;
      });
#else
  // TODO(b/482430429): Use the same implementation in Desktop and Android once
  // ProfileBrowserCollection is implemented on Android.
  GlobalBrowserCollection* browser_collection =
      GlobalBrowserCollection::GetInstance();
  browser_collection->ForEach(
      [&response, &profile](BrowserWindowInterface* browser) {
        if (browser->GetProfile() != profile) {
          return true;
        }

        apc::WindowObservation* window_observation = response->add_windows();
        window_observation->set_id(browser->GetSessionID().id());
        // Treat the first window as active.
        window_observation->set_active(response->windows_size() == 1);

        if (TabListInterface* tab_list = TabListInterface::From(browser)) {
          if (tabs::TabInterface* active_tab = tab_list->GetActiveTab()) {
            window_observation->set_activated_tab_id(
                GetObservationIdForTab(active_tab->GetHandle()));
          }

          for (const tabs::TabInterface* tab : tab_list->GetAllTabs()) {
            window_observation->add_tab_ids(
                GetObservationIdForTab(tab->GetHandle()));
          }
        }

        return true;
      },
      BrowserCollection::Order::kActivation);
#endif

  absl::flat_hash_map<ActorSurfaceHandle, apc::TabObservation*> tabs_to_fetch;

  const ActorTask::ActorSurfaceHandleSet last_acted_actor_surfaces =
      task.GetLastActedActorSurfaces();
  for (ActorSurfaceHandle actor_surface_handle : last_acted_actor_surfaces) {
    // Include a TabObservation entry for acted on tabs. If the tab no longer
    // exists, is blocked by enterprise policy, or the fetch context failed, the
    // observation keeps its tab id with content withheld (e.g.
    // `TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE` from
    // `ActorKeyedService::RequestActorSurfaceObservation()`).
    // TODO(b/565820285): Decide how to handle headless surfaces here: observe
    // them, or skip them until headless observation is supported.
    TabHandle tab_handle = actor_surface_handle.GetTabHandle();
    if (tab_handle == TabHandle::Null()) {
      continue;
    }

    ActorSurface* actor_surface = actor_surface_handle.Get();
    if (!actor_surface) {
      apc::TabObservation* tab_observation = response->add_tabs();
      tab_observation->set_id(actor_surface_handle.raw_value());
      tab_observation->set_result(
          apc::TabObservation::TAB_OBSERVATION_TAB_WENT_AWAY);
      actor_service->GetJournal().Log(
          GURL(), task.id(), "TabObservationFailed",
          JournalDetailsBuilder()
              .Add("actor_surface_id", actor_surface_handle.raw_value())
              .AddError("TabWentAway")
              .Build());
    } else if (!actor_surface->GetWebContents()
                    ->GetPrimaryMainFrame()
                    ->IsRenderFrameLive()) {
      // TODO(crbug.com/392167142): We should also handle the crashed subframes.
      // However we don't want unrelated subframe crash to terminate the task.
      apc::TabObservation* tab_observation = response->add_tabs();
      tab_observation->set_id(actor_surface_handle.raw_value());
      tab_observation->set_result(
          apc::TabObservation::TAB_OBSERVATION_PAGE_CRASHED);
      actor_service->GetJournal().Log(
          GURL(), task.id(), "TabObservationFailed",
          JournalDetailsBuilder()
              .Add("actor_surface_id", actor_surface_handle.raw_value())
              .AddError("Page crashed")
              .Build());
    } else {
      apc::TabObservation* tab_observation = response->add_tabs();
      tabs_to_fetch.emplace(actor_surface_handle, tab_observation);
      tab_observation->set_id(actor_surface_handle.raw_value());
      if (skip_async_observation_information) {
        tab_observation->set_result(apc::TabObservation::TAB_OBSERVATION_OK);
      }
    }
  }

  // TODO(b/484078735): Consider hooking into the tab observation infrastructure
  // here rather than re-implementing it in the tool. This would require
  // supporting a new 'finalization' phase after observation where we can close
  // the tabs.
  for (const apc::TabObservation& tab_observation :
       task.GetAdditionalTabObservations()) {
    // These observations should be additional to the above, i.e. no overlap,
    // because they're intended to be used only from the LoadAndExtractTool,
    // which doesn't add any tabs to the task's set, and is always the only
    // action in the task. Still, if there is overlap, use the new observation.
    if (last_acted_actor_surfaces.contains(
            ActorSurfaceHandle::FromRawValue(tab_observation.id()))) {
      continue;
    }

    *response->add_tabs() = tab_observation;
  }

  actor_service->GetJournal().Log(
      GURL(), task.id(), "Observing Tabs",
      JournalDetailsBuilder()
          .Add("tab_observations", last_acted_actor_surfaces.size())
          .Add("tabs_to_fetch", tabs_to_fetch.size())
          .Build());

  RecordPageContextTabCount(tabs_to_fetch.size());

  if (skip_async_observation_information) {
    std::move(callback).Run(actions_start_time, std::move(action_results),
                            task.id(), skip_async_observation_information,
                            screenshot_collection_options, std::move(response),
                            std::move(journal_entry));
    return;
  }
  base::RepeatingClosure barrier = base::BarrierClosure(
      tabs_to_fetch.size(),
      base::BindOnce(std::move(callback), actions_start_time, action_results,
                     task.id(), skip_async_observation_information,
                     screenshot_collection_options, std::move(response),
                     std::move(journal_entry)));
  for (auto& [actor_surface_handle, tab_observation] : tabs_to_fetch) {
    // tab_observation can be Unretained because the underlying APC is owned
    // by the barrier which is ref-counted.
    actor_service->RequestActorSurfaceObservation(
        actor_surface_handle, task.id(), screenshot_collection_options,
        base::BindOnce(FetchCallback, actor_surface_handle,
                       profile->GetWeakPtr(), task.id(), barrier,
                       base::Unretained(tab_observation), action_results,
                       actions_start_time, base::TimeTicks::Now(),
                       base::Unretained(latency_info)));
  }
}

apc::ActionsResult BuildErrorActionsResult(
    mojom::ActionResultCode result_code,
    std::optional<size_t> index_of_failed_action) {
  TRACE_EVENT0("actor", "BuildErrorActionsResult");
  apc::ActionsResult response;
  CHECK(!IsOk(result_code));

  response.set_action_result(static_cast<int32_t>(result_code));
  if (index_of_failed_action) {
    response.set_index_of_failed_action(*index_of_failed_action);
  }

  return response;
}

std::string ToBase64(const google::protobuf::MessageLite& proto) {
  TRACE_EVENT0("actor", "ProtoToBase64");
  std::string buffer;
  proto.SerializeToString(&buffer);
  return base::Base64Encode(buffer);
}

std::unique_ptr<page_content_annotations::FetchPageProgressListener>
CreateActorJournalFetchPageProgressListener(
    base::SafeRef<AggregatedJournal> journal,
    const GURL& url,
    TaskId task_id) {
  return std::make_unique<ActorJournalFetchPageProgressListener>(journal, url,
                                                                 task_id);
}

absl::flat_hash_set<origin_gating::ClientTool> GetAllActorTools() {
  using optimization_guide::proto::RuleMetadata;
  absl::flat_hash_set<origin_gating::ClientTool> tools;
  for (int i = RuleMetadata::ActuationCapability_MIN;
       i <= RuleMetadata::ActuationCapability_MAX; ++i) {
    if (!RuleMetadata::ActuationCapability_IsValid(i)) {
      continue;
    }
    auto cap = static_cast<ActuationCapability>(i);
    if (cap == RuleMetadata::CAPABILITY_UNKNOWN ||
        cap == RuleMetadata::CAPABILITY_ALL) {
      continue;
    }
    tools.insert(origin_gating::ClientTool(cap));
  }
  return tools;
}

absl::flat_hash_set<origin_gating::ClientTool> ConvertCapabilitiesToTools(
    const optimization_guide::proto::RuleMetadata& metadata) {
  auto capabilities = base::MakeFlatSet<ActuationCapability>(
      metadata.capabilities(), std::less<>(), [](int capability) {
        if (!apc::RuleMetadata::ActuationCapability_IsValid(capability)) {
          VLOG(1) << "Ignoring unknown actuation capability: " << capability;
          return apc::RuleMetadata::CAPABILITY_UNKNOWN;
        }
        return static_cast<ActuationCapability>(capability);
      });
  if (capabilities.contains(apc::RuleMetadata::CAPABILITY_ALL)) {
    return GetAllActorTools();
  }
  capabilities.erase(apc::RuleMetadata::CAPABILITY_UNKNOWN);
  absl::flat_hash_set<origin_gating::ClientTool> tools;
  std::ranges::transform(
      capabilities, std::inserter(tools, tools.end()),
      [](ActuationCapability cap) { return origin_gating::ClientTool(cap); });
  return tools;
}

origin_gating::ClientTool GetClientToolForRequest(const ToolRequest& request) {
  return origin_gating::ClientTool(
      std::visit(kGetCapabilityFn, ConvertToVariant(request)));
}

origin_gating::TaskPolicyConfig ConvertAgentContainerConfig(
    const optimization_guide::proto::AgentContainerConfig& config) {
  origin_gating::TaskPolicyConfig::LocationRules location_rules;
  for (const auto& rule_proto : config.location_rules()) {
    base::expected<origin_gating::TaskPolicyConfig::Location, std::string_view>
        destination_result = ConvertLocation(rule_proto.location());
    if (!destination_result.has_value()) {
      VLOG(1) << destination_result.error();
      continue;
    }
    base::expected<origin_gating::TaskPolicyConfig::Rule, std::string_view>
        rule = ConvertRule(rule_proto);
    if (!rule.has_value()) {
      VLOG(1) << rule.error();
      continue;
    }
    const origin_gating::TaskPolicyConfig::Location& destination =
        destination_result.value();
    auto [_, inserted] =
        location_rules.insert_or_assign(destination, std::move(rule.value()));
    if (!inserted) {
      VLOG(1) << "Duplicate rule for " << destination.ToDebugString();
    }
  }
  return origin_gating::TaskPolicyConfig(
      /*location_rules=*/std::move(location_rules),
      /*navigate_tool=*/origin_gating::ClientTool(
          apc::RuleMetadata::CAPABILITY_NAVIGATE));
}

std::optional<mojom::ActionResultCode> MaybeGetErrorCodeForActorSurface(
    ActorSurface* actor_surface) {
  content::WebContents* contents =
      actor_surface ? actor_surface->GetWebContents() : nullptr;
  if (!contents || contents->IsBeingDestroyed()) {
    return mojom::ActionResultCode::kTabWentAway;
  } else if (contents->IsCrashed()) {
    return mojom::ActionResultCode::kRendererCrashed;
  }
  return std::nullopt;
}

}  // namespace actor
