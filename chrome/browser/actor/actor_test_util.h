// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_TEST_UTIL_H_
#define CHROME_BROWSER_ACTOR_ACTOR_TEST_UTIL_H_

#include <stdint.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "base/base64.h"
#include "base/callback_list.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_surface_tab_helper.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/media_control_tool_request.h"
#include "chrome/browser/actor/tools/scroll_tool_request.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/ui/event_dispatcher.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/media_session.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/protobuf/src/google/protobuf/descriptor.h"
#include "ui/gfx/geometry/point.h"
#include "url/gurl.h"

class Profile;

namespace base {
class CommandLine;
}  // namespace base

namespace content {
class RenderFrameHost;
}  // namespace content

namespace policy {
class ScopedManagementServiceOverrideForTesting;
}  // namespace policy

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace actor {

class TabObservationStrategy;
struct TaskSourceInfo;

template <typename T>
auto UiEventDispatcherCallback(
    base::RepeatingCallback<mojom::ActionResultPtr()> result_fn) {
  return [result_fn = std::move(result_fn)](
             const T&,
             ui::UiEventDispatcher::UiCompleteCallback callback) mutable {
    std::move(callback).Run(result_fn.Run());
  };
}

class ActResultFuture
    : public base::test::TestFuture<std::vector<ToolResultWithLatencyInfo>,
                                    TabObservationStrategy> {
 public:
  const std::vector<ToolResultWithLatencyInfo>& Get() {
    return std::get<0>(
        base::test::TestFuture<std::vector<ToolResultWithLatencyInfo>,
                               TabObservationStrategy>::Get());
  }
  std::vector<ToolResultWithLatencyInfo> Take() {
    return std::get<0>(
        base::test::TestFuture<std::vector<ToolResultWithLatencyInfo>,
                               TabObservationStrategy>::Take());
  }
  const TabObservationStrategy& GetStrategy() {
    return std::get<1>(
        base::test::TestFuture<std::vector<ToolResultWithLatencyInfo>,
                               TabObservationStrategy>::Get());
  }
};
using PerformActionsFuture = ActResultFuture;

/////////////////////////
// Proto action makers

optimization_guide::proto::Actions MakeClick(
    content::RenderFrameHost& rfh,
    int content_node_id,
    optimization_guide::proto::ClickAction::ClickType click_type,
    optimization_guide::proto::ClickAction::ClickCount click_count,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeClick(
    tabs::TabHandle tab_handle,
    const gfx::Point& click_point,
    optimization_guide::proto::ClickAction::ClickType click_type,
    optimization_guide::proto::ClickAction::ClickCount click_count,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeHistoryBack(
    tabs::TabHandle tab_handle,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeHistoryForward(
    tabs::TabHandle tab_handle,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeMouseMove(
    content::RenderFrameHost& rfh,
    int content_node_id,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeMouseMove(
    tabs::TabHandle tab_handle,
    const gfx::Point& move_point,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeNavigate(
    tabs::TabHandle tab_handle,
    std::string_view target_url,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeCreateTab(
    SessionID window_id,
    bool foreground,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeActivateWindow(
    SessionID window_id,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeCreateWindow(
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeCloseWindow(
    SessionID window_id,
    std::optional<actor::TaskId> task_id = std::nullopt);

optimization_guide::proto::Actions MakeType(
    content::RenderFrameHost& rfh,
    int content_node_id,
    std::string_view text,
    bool follow_by_enter,
    optimization_guide::proto::TypeAction::TypeMode mode =
        optimization_guide::proto::TypeAction_TypeMode_DELETE_EXISTING,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeType(
    tabs::TabHandle tab_handle,
    const gfx::Point& type_point,
    std::string_view text,
    bool follow_by_enter,
    optimization_guide::proto::TypeAction::TypeMode mode =
        optimization_guide::proto::TypeAction_TypeMode_DELETE_EXISTING,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeSelect(
    content::RenderFrameHost& rfh,
    int content_node_id,
    std::string_view value,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeScroll(
    content::RenderFrameHost& rfh,
    std::optional<int> content_node_id,
    float scroll_offset_x,
    float scroll_offset_y,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeScroll(
    content::RenderFrameHost& rfh,
    const gfx::Point& scroll_point,
    float scroll_offset_x,
    float scroll_offset_y,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeScrollTo(
    content::RenderFrameHost& rfh,
    int content_node_id,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeDragAndRelease(
    tabs::TabHandle tab_handle,
    const gfx::Point& from_point,
    const gfx::Point& to_point,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeDragAndRelease(
    content::RenderFrameHost& rfh,
    int from_node_id,
    int to_node_id,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeWait(
    std::optional<base::TimeDelta> duration = std::nullopt,
    std::optional<tabs::TabHandle> observe_tab_handle = std::nullopt,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeScriptTool(
    content::RenderFrameHost& rfh,
    const std::string& name,
    const std::string& input_arguments,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakePlayMedia(
    tabs::TabHandle tab_handle,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakePauseMedia(
    tabs::TabHandle tab_handle,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeSeekMedia(
    tabs::TabHandle tab_handle,
    base::TimeDelta seek_time,
    std::optional<actor::TaskId> task_id = std::nullopt);
optimization_guide::proto::Actions MakeTranslatePage(
    tabs::TabHandle tab_handle,
    std::string target_language = "",
    std::optional<actor::TaskId> task_id = std::nullopt);

/////////////////////////
// ToolRequest action makers

std::unique_ptr<ToolRequest> MakeClickRequest(
    content::RenderFrameHost& rfh,
    int content_node_id,
    mojom::ClickType type = mojom::ClickType::kLeft,
    mojom::ClickCount count = mojom::ClickCount::kSingle);
std::unique_ptr<ToolRequest> MakeDirectElementActivationClickRequest(
    content::RenderFrameHost& rfh,
    int content_node_id);
std::unique_ptr<ToolRequest> MakeClickRequest(
    tabs::TabInterface& tab,
    const gfx::Point& click_point,
    mojom::ClickType type = mojom::ClickType::kLeft,
    mojom::ClickCount count = mojom::ClickCount::kSingle);
std::unique_ptr<ToolRequest> MakeHistoryBackRequest(tabs::TabInterface& tab);
std::unique_ptr<ToolRequest> MakeHistoryForwardRequest(tabs::TabInterface& tab);
std::unique_ptr<ToolRequest> MakeReloadPageRequest(tabs::TabInterface& tab,
                                                   bool bypass_cache = false);
std::unique_ptr<ToolRequest> MakeMouseMoveRequest(content::RenderFrameHost& rfh,
                                                  int content_node_id);
std::unique_ptr<ToolRequest> MakeMouseMoveRequest(tabs::TabInterface& tab,
                                                  const gfx::Point& move_point);
std::unique_ptr<ToolRequest> MakeNavigateRequest(tabs::TabInterface& tab,
                                                 std::string_view target_url);
std::unique_ptr<ToolRequest> MakeSiteBasedSearchRequest(
    tabs::TabInterface& tab,
    const GURL& site_url,
    std::string_view query,
    TabDisposition tab_disposition = TabDisposition::kDefault);
std::unique_ptr<ToolRequest> MakeTemplateUrlSearchRequest(
    tabs::TabInterface& tab,
    std::optional<GURL> site_url,
    std::string_view query,
    TabDisposition tab_disposition = TabDisposition::kDefault);
std::unique_ptr<ToolRequest> MakeTypeRequest(content::RenderFrameHost& rfh,
                                             int content_node_id,
                                             std::string_view text,
                                             bool follow_by_enter);
std::unique_ptr<ToolRequest> MakeTypeRequest(tabs::TabInterface& tab,
                                             const gfx::Point& type_point,
                                             std::string_view text,
                                             bool follow_by_enter);
std::unique_ptr<ToolRequest> MakeSelectRequest(
    content::RenderFrameHost& rfh,
    int content_node_id,
    std::string_view value,
    mojom::SelectAction::OptionMatchMode match_mode =
        mojom::SelectAction::OptionMatchMode::kValue);
std::unique_ptr<ToolRequest> MakeScrollRequest(
    content::RenderFrameHost& rfh,
    std::optional<int> content_node_id,
    float scroll_offset_x,
    float scroll_offset_y);
std::unique_ptr<ToolRequest> MakeScrollPageRequest(
    content::RenderFrameHost& rfh,
    std::optional<int> content_node_id,
    ScrollPageToolRequest::Granularity granularity,
    ScrollPageToolRequest::Direction direction);
std::unique_ptr<ToolRequest> MakeScrollToRequest(content::RenderFrameHost& rfh,
                                                 int content_node_id);
std::unique_ptr<ToolRequest> MakeDragAndReleaseRequest(
    tabs::TabInterface& tab,
    const gfx::Point& from_point,
    const gfx::Point& to_point);
std::unique_ptr<ToolRequest> MakeWaitRequest(
    tabs::TabInterface* observe_tab = nullptr);
std::unique_ptr<ToolRequest> MakeCreateTabRequest(SessionID window_id,
                                                  bool foreground);
std::unique_ptr<ToolRequest> MakeActivateTabRequest(tabs::TabHandle tab);
std::unique_ptr<ToolRequest> MakeCloseTabRequest(tabs::TabHandle tab);
std::unique_ptr<ToolRequest> MakeAttemptLoginRequest(
    tabs::TabInterface& tab,
    std::optional<PageTarget> password_button = std::nullopt,
    std::optional<PageTarget> sign_in_with_google_button = std::nullopt);
std::unique_ptr<ToolRequest> MakeAttemptLoginRequestByNodeIds(
    tabs::TabInterface& tab,
    std::optional<int> password_button_id,
    std::optional<int> sign_in_with_google_button_id);
std::unique_ptr<ToolRequest> MakeScriptToolRequest(
    content::RenderFrameHost& rfh,
    const std::string& name,
    const std::string& input_arguments);
std::unique_ptr<ToolRequest> MakePlayMediaRequest(
    tabs::TabInterface& tab,
    content::MediaSession::SuspendType suspend_type =
        content::MediaSession::SuspendType::kSystem);
std::unique_ptr<ToolRequest> MakePauseMediaRequest(
    tabs::TabInterface& tab,
    content::MediaSession::SuspendType suspend_type =
        content::MediaSession::SuspendType::kSystem);
std::unique_ptr<ToolRequest> MakeSeekMediaRequest(tabs::TabInterface& tab,
                                                  base::TimeDelta seek_time);
std::unique_ptr<ToolRequest> MakeTranslatePageRequest(tabs::TabInterface& tab);
std::unique_ptr<ToolRequest> MakeTranslatePageRequest(
    tabs::TabInterface& tab,
    std::string_view target_language);
std::unique_ptr<ToolRequest> MakeFindAndHighlightRequest(
    tabs::TabInterface& tab,
    const std::string& query);
std::unique_ptr<ToolRequest> MakeGetScreenshotRequest(tabs::TabInterface& tab);

// A helper to create a vector of ToolRequests suitable for passing to
// ExecutionEngine::Act. Note that this will necessarily move the ToolRequest
// from the unique_ptr parameters into the new list.
template <typename T, typename... Args>
std::vector<std::unique_ptr<ToolRequest>> ToRequestList(T&& first,
                                                        Args&&... rest) {
  using DecayedT = std::decay_t<T>;

  static_assert(std::is_same_v<DecayedT, std::unique_ptr<ToolRequest>>,
                "All arguments must be unique_ptr<ToolRequest>.");
  static_assert((std::is_same_v<DecayedT, std::decay_t<Args>> && ...),
                "All arguments must be unique_ptr<ToolRequest>.");

  std::vector<std::unique_ptr<ToolRequest>> items;
  items.reserve(1 + sizeof...(rest));
  items.push_back(std::move(first));
  (items.push_back(std::move(rest)), ...);

  return items;
}

void ExpectOkResult(const mojom::ActionResult& result);
void ExpectOkResult(const ToolResult& result);
void ExpectOkResult(base::test::TestFuture<mojom::ActionResultPtr>& future);
void ExpectOkResult(ActResultFuture& future);
void ExpectErrorResult(const ToolResult& result,
                       mojom::ActionResultCode expected_code);
void ExpectErrorResult(ActResultFuture& future,
                       mojom::ActionResultCode expected_code);
// Checks the standard disabled-target error and its reason-specific message.
void ExpectElementDisabledResultWithReason(ActResultFuture& future,
                                           std::string_view reason);

// Gets the DOM node matching `query_selector` in `rfh`, or returns
// `std::nullopt` when the node ID or document identifier cannot be retrieved.
std::optional<DomNode> GetDomNodeOnPage(content::RenderFrameHost& rfh,
                                        std::string_view query_selector);

// Gets the DOM node matching `query_selector` inside `iframe_rfh` (located
// within `main_rfh` by `iframe_selector` when same-process), or returns
// `std::nullopt` when the node ID cannot be retrieved. Creates
// `DocumentIdentifierUserData` on `iframe_rfh` if not yet present.
std::optional<DomNode> GetDomNodeInIframe(content::RenderFrameHost& main_rfh,
                                          content::RenderFrameHost& iframe_rfh,
                                          std::string_view iframe_selector,
                                          std::string_view query_selector);

// Sets up GLIC_ACTION_PAGE_BLOCK to block the given host via component updater.
bool SetUpOptimizationGuideComponentBlocklist(const base::FilePath& path,
                                              const std::string& blocked_host);

// Sets up GLIC_ACTION_PAGE_BLOCK to block the given host via the command line.
void SetUpBlocklist(base::CommandLine* command_line,
                    const std::string& blocked_host);

// Waits until a posted task is invoked. Used to ensures any prior posted tasks
// are run (assuming a sequenced task runner).
void WaitForPostedTask();

// Helper to parse a Base64 string into a protobuf of type `ProtoType`.
template <typename ProtoType>
base::expected<ProtoType, std::string> ParseBase64Proto(
    std::string_view base64_string) {
  std::string decoded_result;
  if (!base::Base64Decode(base64_string, &decoded_result)) {
    return base::unexpected(
        base::StrCat({"Failed to Base64-decode the result (", base64_string,
                      ") from JavaScript."}));
  }
  ProtoType proto_result;
  proto_result.ParseFromString(decoded_result);
  return base::ok(proto_result);
}

// Helper used to wait on an ExecutionEngine state transition. The provided
// callback is synchronously invoked when ExecutionEngine transitions to the
// target state.
class ExecutionEngineStateWaiter : public ExecutionEngine::StateObserver {
 public:
  ExecutionEngineStateWaiter(base::OnceClosure callback,
                             ExecutionEngine& execution_engine,
                             ExecutionEngine::State target_state);
  ~ExecutionEngineStateWaiter() override;

  // `ExecutionEngine::StateObserver`:
  void OnStateChanged(ExecutionEngine::State old_state,
                      ExecutionEngine::State new_state) override;

 private:
  base::OnceClosure callback_;
  const base::WeakPtr<ExecutionEngine> execution_engine_;
  ExecutionEngine::State target_state_;
};

class ActorTaskStateWaiter {
 public:
  ActorTaskStateWaiter(base::OnceClosure callback,
                       ActorKeyedService& service,
                       ActorTask& task,
                       ActorTask::State target_state);
  ~ActorTaskStateWaiter();

 private:
  void StateChanged(ActorTask& task);

  base::OnceClosure callback_;
  TaskId task_id_;
  ActorTask::State target_state_;
  base::CallbackListSubscription subscription_;
};

// Use this RAII helper to provide a factory function for constructing
// ExecutionEngine. This allows tests to provide a mock ExecutionEngine or one
// constructed specially to be instrumented for testing.
class ScopedExecutionEngineFactory {
 public:
  explicit ScopedExecutionEngineFactory(
      ExecutionEngine::FactoryFunction factory);
  ~ScopedExecutionEngineFactory();
};

class MockActorTaskDelegate : public ActorTaskDelegate {
 public:
  MockActorTaskDelegate();
  ~MockActorTaskDelegate() override;

  // Allows by default.
  MOCK_METHOD(mojom::ActionResultCode,
              CanAddTabToTask,
              (TaskId task_id, const tabs::TabInterface::Handle& tab_handle),
              (override));

  MOCK_METHOD(void,
              OnTabAddedToTask,
              (TaskId task_id, const tabs::TabInterface::Handle& tab_handle),
              (override));

  MOCK_METHOD(void,
              OnTaskTabsVisibilityChanged,
              (TaskId task_id, bool has_visible_tab),
              (override));

  MOCK_METHOD(void,
              RequestToShowCredentialSelectionDialog,
              (TaskId task_id,
               (const base::flat_map<std::string, gfx::Image>&)icons,
               const std::vector<actor_login::Credential>& credentials,
               CredentialSelectedCallback callback),
              (override));

  MOCK_METHOD(void,
              RequestToShowUserConfirmationDialog,
              (TaskId task_id,
               const url::Origin& destination,
               bool for_blocklisted_origin,
               UserConfirmationDialogCallback callback),
              (override));

  MOCK_METHOD(void,
              RequestToConfirmNavigation,
              (TaskId task_id,
               const url::Origin& destination,
               NavigationConfirmationCallback callback),
              (override));

  MOCK_METHOD(void,
              RequestToShowAutofillSuggestionsDialog,
              (actor::TaskId task_id,
               std::vector<autofill::ActorFormFillingRequest> requests,
               base::WeakPtr<AutofillSelectionDialogEventHandler> handler,
               AutofillSuggestionSelectedCallback callback),
              (override));

  MOCK_METHOD(void,
              RequestToShowGmailOtpOptInDialog,
              (TaskId task_id, GmailOtpOptInCallback callback),
              (override));

  MOCK_METHOD(void,
              RequestToShowGmailOtpConfirmationDialog,
              (TaskId task_id,
               const std::string& verification_code,
               const std::string& sender_address,
               GmailOtpConfirmationCallback callback),
              (override));

  // Approves by default.
  MOCK_METHOD(void,
              DidToolValidation,
              (TaskId task_id,
               const ToolRequest& request,
               ToolValidationCallback callback),
              (override));

  // Returns true by default.
  MOCK_METHOD(bool,
              CanObserveActorSurface,
              (TaskId task_id, ActorSurfaceHandle actor_surface_handle),
              (const, override));

  base::WeakPtr<MockActorTaskDelegate> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockActorTaskDelegate> weak_factory_{this};
};

class MockPolicyChecker : public EnterprisePolicyChecker {
 public:
  explicit MockPolicyChecker(
      UrlBlockReason reason,
      std::optional<ContentValidationReason> content_reason =
          ContentValidationReason::kAllowed);
  ~MockPolicyChecker() override;

  void set_reason(UrlBlockReason reason) { reason_ = reason; }

  // EnterprisePolicyChecker:
  UrlBlockReason Evaluate(const GURL& url) const override;
  bool HasUrlPolicy() const override;
  void ValidateContentSentToRenderer(
      content::RenderFrameHost* frame,
      const std::string& content,
      ContentValidationCallback callback) const override;

 private:
  UrlBlockReason reason_;
  std::optional<ContentValidationReason> content_reason_;
};

// Returns a passthrough EnterprisePolicyChecker tests can use to avoid
// policy checks.
const EnterprisePolicyChecker* NoEnterprisePolicyChecker();

// Returns a common mock TaskSourceInfo used by actor tests.
const TaskSourceInfo& TestTaskSourceInfo();

// Adds a tab to a task and waits for the operation to complete.
void AddTabToTask(tabs::TabInterface& tab, ActorTask& actor_task);

// Helper to mock the result returned on a TabObservation built using
// actor::BuildActionsResultWithObservations. While live, use the provided
// function to set TabObservationResults. Unset on destruction.
class ScopedMockTabObservationResult {
 public:
  explicit ScopedMockTabObservationResult(
      TabObservationResultOverrideCallback callback);
  ~ScopedMockTabObservationResult();
};

// Helper struct for unit tests that require a mock TabInterface. When
// `web_contents` is provided, the tab also gets an ActorSurfaceTabHelper so it
// has a surface (and the surface's ActorTabData) in ActorSurfaceRegistry, as
// real tabs do via TabFeatures.
struct TestTabState {
  explicit TestTabState(content::WebContents* web_contents = nullptr);
  ~TestTabState();

  using WillDetachCallbackList =
      base::RepeatingCallbackList<void(tabs::TabInterface*,
                                       tabs::TabInterface::DetachReason)>;
  WillDetachCallbackList will_detach_callback_list_;

  tabs::MockTabInterface tab;
  ::ui::UnownedUserDataHost user_data_host;
  std::unique_ptr<ActorSurfaceTabHelper> actor_surface_tab_helper;
};

// Records the entries added to an actor journal while it's alive.
class ActorJournalRecorder : public AggregatedJournal::Observer {
 public:
  struct Entry {
    Entry();
    Entry(const Entry&);
    Entry& operator=(const Entry&);
    ~Entry();

    mojom::JournalEntryType type = mojom::JournalEntryType::kInstant;
    std::string event;
    TaskId task_id;
    uint64_t track_uuid = 0;
    std::map<std::string, std::string> details;
  };

  explicit ActorJournalRecorder(AggregatedJournal& journal);
  ActorJournalRecorder(const ActorJournalRecorder&) = delete;
  ActorJournalRecorder& operator=(const ActorJournalRecorder&) = delete;
  ~ActorJournalRecorder() override;

  // Returns the recorded entries for `event`, in the order they were added.
  std::vector<Entry> GetEntries(std::string_view event) const;

  // AggregatedJournal::Observer:
  void WillAddJournalEntry(const AggregatedJournal::Entry& entry) override;

 private:
  std::vector<Entry> entries_;
  base::ScopedObservation<AggregatedJournal, AggregatedJournal::Observer>
      observation_{this};
};

// Overrides both platform and `profile` enterprise management authorities to
// `NONE` for the lifetime of the object so tests behave deterministically on
// managed bots and developer machines. Must be destroyed before `profile`.
class ScopedUnmanagedForTesting {
 public:
  explicit ScopedUnmanagedForTesting(Profile* profile);
  ScopedUnmanagedForTesting(const ScopedUnmanagedForTesting&) = delete;
  ScopedUnmanagedForTesting& operator=(const ScopedUnmanagedForTesting&) =
      delete;
  ~ScopedUnmanagedForTesting();

 private:
  // Destroy `profile_override_` before `platform_override_`.
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      platform_override_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      profile_override_;
};

// Flow delegate for tests that returns configured UI options.
class FakeActorFlowDelegate final : public ActorFlowDelegate {
 public:
  explicit FakeActorFlowDelegate(ActorTaskUiOptions ui_options = {});
  FakeActorFlowDelegate(const FakeActorFlowDelegate&) = delete;
  FakeActorFlowDelegate& operator=(const FakeActorFlowDelegate&) = delete;
  ~FakeActorFlowDelegate() override;

  // ActorFlowDelegate:
  ActorTaskUiOptions GetUiOptions() const override;
  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override;

 private:
  const ActorTaskUiOptions ui_options_;
  base::WeakPtrFactory<FakeActorFlowDelegate> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_TEST_UTIL_H_
