// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/context_hub/record_replay/recording_artifacts.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-shared.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/model_execution/remote_model_executor.h"
#include "components/optimization_guide/core/model_execution/test/mock_remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/features/context_hub.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_manager.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"
#include "third_party/protobuf/src/google/protobuf/message_lite.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_tree.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_manager.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/speech/cros_speech_recognition_service_factory.h"  // nogncheck
#else
#include "chrome/browser/speech/speech_recognition_service_factory.h"
#endif

namespace context_hub {
namespace {

using ::base::test::TestFuture;
using browser::context_hub::mojom::SkillRecordingActionType;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::NiceMock;
using ::testing::Not;
using ::testing::WithArg;

Matcher<const RecordedAction&> ActionIs(SkillRecordingActionType type,
                                        std::string_view description) {
  return AllOf(Field(&RecordedAction::type, type),
               Field(&RecordedAction::description, description));
}

Matcher<const RecordedAction&> ActionIs(SkillRecordingActionType type,
                                        std::string_view description,
                                        const GURL& current_url) {
  return AllOf(ActionIs(type, description),
               Field(&RecordedAction::current_url, current_url));
}

page_content_annotations::FetchPageContextResultCallbackArg
CreateSuccessfulScreenshotResult() {
  auto fetch_result =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  fetch_result->annotated_page_content_result =
      page_content_annotations::PageContentResultWithEndTime(
          optimization_guide::AIPageContentResult());
  fetch_result->screenshot_result =
      page_content_annotations::ScreenshotResult(/*dimensions=*/{});
  fetch_result->screenshot_result->screenshot_data = {1, 2, 3, 4};
  fetch_result->screenshot_result->mime_type = "image/jpeg";
  return base::ok(std::move(fetch_result));
}

page_content_annotations::FetchPageContextResultCallbackArg
CreateFailedFetchResult() {
  return base::unexpected(
      page_content_annotations::FetchPageContextErrorDetails{
          page_content_annotations::FetchPageContextError::kUnknown,
          "Failed to fetch page context"});
}

optimization_guide::OptimizationGuideModelExecutionResult
CreateSkillGenerationMesResult(std::string_view skill_instructions) {
  optimization_guide::proto::ContextHubResponse response;
  response.mutable_memory_bank_chat_response()->set_text_response(
      skill_instructions);
  return optimization_guide::OptimizationGuideModelExecutionResult(
      base::ok(optimization_guide::AnyWrapProto(response)), nullptr);
}

class TestBrowserInstance {
 public:
  explicit TestBrowserInstance(Profile* profile)
      : profile_(CHECK_DEREF(profile)),
        tab_strip_model_(&tab_strip_model_delegate_, profile) {
    ON_CALL(mock_bwi_, GetProfile())
        .WillByDefault(testing::Return(&profile_.get()));
    ON_CALL(mock_bwi_, GetType())
        .WillByDefault(
            testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    ON_CALL(mock_bwi_, GetTabStripModel())
        .WillByDefault(testing::Return(&tab_strip_model_));
    // Chrome-branded Windows builds register
    // `InstallerDownloaderActiveBrowserWindowTracker` on
    // `GlobalBrowserCollection`, which dereferences
    // `browser->GetWindow()->IsActive()` in
    // `GlobalBrowserCollection::GetActiveBrowser()` when another browser
    // closes.
    ON_CALL(mock_bwi_, GetWindow())
        .WillByDefault(testing::Return(&mock_window_));
    ON_CALL(std::as_const(mock_bwi_), GetWindow())
        .WillByDefault(testing::Return(&mock_window_));
    ON_CALL(mock_bwi_, RegisterDidBecomeActive(testing::_))
        .WillByDefault(
            [this](BrowserWindowInterface::DidBecomeActiveCallback cb) {
              return active_callbacks_.Add(std::move(cb));
            });
    ON_CALL(mock_bwi_, RegisterBrowserDidClose(testing::_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback cb) {
              return close_callbacks_.Add(std::move(cb));
            });

    BrowserManagerServiceFactory::GetForProfile(&profile_.get())
        ->AddBrowserForTesting(&mock_bwi_);
  }

  TestBrowserInstance(const TestBrowserInstance&) = delete;
  TestBrowserInstance& operator=(const TestBrowserInstance&) = delete;

  ~TestBrowserInstance() {
    tab_strip_model_.CloseAllTabs();
    close_callbacks_.Notify(&mock_bwi_);
  }

  TabStripModel* tab_strip_model() { return &tab_strip_model_; }
  BrowserWindowInterface* bwi() { return &mock_bwi_; }

  void Activate() { active_callbacks_.Notify(&mock_bwi_); }

 private:
  const raw_ref<Profile> profile_;
  TestTabStripModelDelegate tab_strip_model_delegate_;
  TabStripModel tab_strip_model_;
  testing::NiceMock<ui::MockBaseWindow> mock_window_;
  testing::NiceMock<MockBrowserWindowInterface> mock_bwi_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> active_callbacks_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> close_callbacks_;
};

class TestSkillRecordingServiceObserver
    : public SkillRecordingService::Observer {
 public:
  enum class LifecycleEvent {
    kRecordingStarted,
    kRecordingStopped,
    kServiceShuttingDown,
  };

  struct ActionUpdateRecord {
    size_t action_index = 0;
    std::string description;
    bool is_loading_screenshot = false;
    bool has_screenshot = false;

    bool operator==(const ActionUpdateRecord&) const = default;
  };

  TestSkillRecordingServiceObserver() = default;
  TestSkillRecordingServiceObserver(const TestSkillRecordingServiceObserver&) =
      delete;
  TestSkillRecordingServiceObserver& operator=(
      const TestSkillRecordingServiceObserver&) = delete;
  ~TestSkillRecordingServiceObserver() override = default;

  // `service` must be non-null and must outlive this observer unless
  // `OnSkillRecordingServiceShuttingDown()` runs first.
  void Observe(SkillRecordingService* service) {
    observation_.Observe(service);
  }

  bool IsObserving() const { return observation_.IsObserving(); }

  void SetOnLoadingActionUpdatedCallback(base::OnceClosure callback) {
    on_loading_action_updated_ = std::move(callback);
  }

  // SkillRecordingService::Observer:
  void OnTranscriptUpdate(const std::string& text,
                          base::TimeDelta timestamp,
                          bool is_final) override {
    last_text_ = text;
    last_timestamp_ = timestamp;
    last_is_final_ = is_final;
    transcript_update_count_++;
  }

  void OnRecordingStarted() override {
    lifecycle_events_.push_back(LifecycleEvent::kRecordingStarted);
  }

  void OnActionUpdated(size_t action_index,
                       const RecordedAction& action) override {
    action_updates_.push_back({
        .action_index = action_index,
        .description = action.description,
        .is_loading_screenshot = action.is_loading_screenshot,
        .has_screenshot = !action.screenshot_jpeg_bytes.empty(),
    });
    if (action.is_loading_screenshot && on_loading_action_updated_) {
      std::move(on_loading_action_updated_).Run();
    }
  }

  void OnRecordingStopped(const RecordingArtifacts& artifacts) override {
    lifecycle_events_.push_back(LifecycleEvent::kRecordingStopped);
    last_stopped_action_count_ = artifacts.actions.size();
    stopped_had_loading_screenshot_ = std::ranges::any_of(
        artifacts.actions, &RecordedAction::is_loading_screenshot);
  }

  void OnSkillRecordingServiceShuttingDown() override {
    lifecycle_events_.push_back(LifecycleEvent::kServiceShuttingDown);
    observation_.Reset();
  }

  const std::string& last_text() const { return last_text_; }
  base::TimeDelta last_timestamp() const { return last_timestamp_; }
  bool last_is_final() const { return last_is_final_; }
  int transcript_update_count() const { return transcript_update_count_; }
  size_t last_stopped_action_count() const {
    return last_stopped_action_count_;
  }
  bool stopped_had_loading_screenshot() const {
    return stopped_had_loading_screenshot_;
  }
  const std::vector<LifecycleEvent>& lifecycle_events() const {
    return lifecycle_events_;
  }
  const std::vector<ActionUpdateRecord>& action_updates() const {
    return action_updates_;
  }

 private:
  std::string last_text_;
  base::TimeDelta last_timestamp_;
  bool last_is_final_ = false;
  int transcript_update_count_ = 0;
  size_t last_stopped_action_count_ = 0;
  bool stopped_had_loading_screenshot_ = false;
  std::vector<LifecycleEvent> lifecycle_events_;
  std::vector<ActionUpdateRecord> action_updates_;
  base::OnceClosure on_loading_action_updated_;
  base::ScopedObservation<SkillRecordingService,
                          SkillRecordingService::Observer>
      observation_{this};
};

class MockObserver : public SkillRecordingService::Observer {
 public:
  MockObserver() = default;
  MockObserver(const MockObserver&) = delete;
  MockObserver& operator=(const MockObserver&) = delete;
  ~MockObserver() override = default;

  MOCK_METHOD(void, OnRecordingStarted, (), (override));
  MOCK_METHOD(void, OnAudioLevelChanged, (float), (override));
  MOCK_METHOD(void, OnMuteChanged, (bool), (override));
  MOCK_METHOD(void, OnAudioAvailabilityChanged, (bool), (override));
  MOCK_METHOD(void,
              OnRecordingStopped,
              (const RecordingArtifacts&),
              (override));
};

class SkillRecordingServiceTest : public testing::Test {
 public:
  SkillRecordingServiceTest() {
#if BUILDFLAG(IS_CHROMEOS)
    CrosSpeechRecognitionServiceFactory::GetInstanceForTest()
        ->SetTestingFactory(&profile_,
                            ProfileKeyedServiceFactory::TestingFactory());
#else
    SpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
        &profile_, ProfileKeyedServiceFactory::TestingFactory());
#endif
  }
  SkillRecordingServiceTest(const SkillRecordingServiceTest&) = delete;
  SkillRecordingServiceTest& operator=(const SkillRecordingServiceTest&) =
      delete;
  ~SkillRecordingServiceTest() override = default;

 protected:
  void PrepareWebContentsForInput(content::WebContents* web_contents) {
    content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
        ->InitializeRenderFrameIfNeeded();
    // Flush post-navigation paint-holding so `ForwardMouseEvent()` dispatches
    // immediately in unit tests without a real compositor frame.
    web_contents->WasHidden();
    web_contents->WasShown();
  }

  content::WebContents* AddTab(TestBrowserInstance* browser_instance,
                               const GURL& url) {
    std::unique_ptr<content::WebContents> contents =
        content::WebContentsTester::CreateTestWebContents(
            browser_instance->bwi()->GetProfile(),
            content::SiteInstance::Create(
                browser_instance->bwi()->GetProfile()));
    content::WebContents* raw_contents = contents.get();
    content::WebContentsTester::For(raw_contents)->NavigateAndCommit(url);
    PrepareWebContentsForInput(raw_contents);
    SetDefaultClickableAXTree(raw_contents, "Submit");
    browser_instance->tab_strip_model()->InsertWebContentsAt(
        browser_instance->tab_strip_model()->count(), std::move(contents),
        AddTabTypes::ADD_INHERIT_OPENER | AddTabTypes::ADD_ACTIVE);
    return raw_contents;
  }

  void SetDefaultClickableAXTree(content::WebContents* web_contents,
                                 const std::string& button_name) {
    ui::AXNodeData root;
    root.id = 1;
    root.role = ax::mojom::Role::kRootWebArea;
    root.relative_bounds.bounds = gfx::RectF(0, 0, 800, 600);
    root.child_ids = {2};

    ui::AXNodeData button;
    button.id = 2;
    button.role = ax::mojom::Role::kButton;
    button.SetNameChecked(button_name);
    button.relative_bounds.bounds = gfx::RectF(0, 0, 300, 300);

    const ui::AXTreeID tree_id =
        web_contents->GetPrimaryMainFrame()->GetAXTreeID();
    ui::AXTreeUpdate update;
    update.has_tree_data = true;
    update.tree_data.tree_id = tree_id;
    update.root_id = 1;
    update.nodes = {root, button};
    ax_tree_managers_.erase(tree_id);
    ax_tree_managers_.emplace(tree_id,
                              std::make_unique<ui::AXTreeManager>(
                                  std::make_unique<ui::AXTree>(update)));
  }

  void SetCommittedTabTitle(content::WebContents* web_contents,
                            const std::u16string& title) {
    web_contents->UpdateTitleForEntry(
        web_contents->GetController().GetLastCommittedEntry(), title);
  }

  void SimulateMouseDown(content::WebContents* web_contents,
                         float x,
                         float y,
                         blink::WebPointerProperties::Button button =
                             blink::WebPointerProperties::Button::kLeft) {
    blink::WebMouseEvent mouse_event(
        blink::WebInputEvent::Type::kMouseDown, {x, y}, {x, y}, button,
        /*click_count_param=*/1, blink::WebInputEvent::kNoModifiers,
        base::TimeTicks::Now());
    web_contents->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->ForwardMouseEvent(mouse_event);
  }

  void ExpectExecuteModel(Matcher<std::string> user_command_matcher,
                          std::string_view response_text) {
    std::string response_str(response_text);
    EXPECT_CALL(
        mock_model_executor_,
        ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub,
                     _, _, _))
        .WillOnce([user_command_matcher = std::move(user_command_matcher),
                   response_str = std::move(response_str)](
                      optimization_guide::ModelBasedCapabilityKey feature,
                      const google::protobuf::MessageLite& request_metadata,
                      const optimization_guide::ModelExecutionOptions& options,
                      optimization_guide::
                          OptimizationGuideModelExecutionResultCallback
                              callback) mutable {
          const auto& request =
              static_cast<const optimization_guide::proto::ContextHubRequest&>(
                  request_metadata);
          EXPECT_THAT(request.user_command(), user_command_matcher);
          std::move(callback).Run(CreateSkillGenerationMesResult(response_str),
                                  nullptr);
        });
  }

  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_tab_features_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  NiceMock<optimization_guide::MockRemoteModelExecutor> mock_model_executor_;
  std::map<ui::AXTreeID, std::unique_ptr<ui::AXTreeManager>> ax_tree_managers_;
  SkillRecordingService service_{&profile_, &mock_model_executor_};
};

TEST_F(SkillRecordingServiceTest, InitialState) {
  EXPECT_FALSE(service_.is_recording());
  EXPECT_FALSE(service_.start_time().has_value());
  service_.StopRecording();
  EXPECT_TRUE(service_.artifacts().actions.empty());
  EXPECT_FALSE(service_.is_recording());
}

TEST_F(SkillRecordingServiceTest, StartAndStopRecording) {
  constexpr ui::AXMode kExpectedRecordingAxMode =
      ui::kAXModeBasic | ui::AXMode::kExtendedProperties;
  content::BrowserAccessibilityState* ax_state =
      content::BrowserAccessibilityState::GetInstance();
  const ui::AXMode initial_ax_mode =
      ax_state->GetAccessibilityModeForBrowserContext(&profile_);
  EXPECT_FALSE(initial_ax_mode.has_mode(kExpectedRecordingAxMode.flags()));

  service_.StartRecording();
  EXPECT_TRUE(service_.is_recording());
  EXPECT_EQ(service_.start_time(), base::TimeTicks::Now());
  EXPECT_EQ(ax_state->GetAccessibilityModeForBrowserContext(&profile_),
            initial_ax_mode | kExpectedRecordingAxMode);

  service_.StopRecording();
  EXPECT_FALSE(service_.is_recording());
  EXPECT_FALSE(service_.start_time().has_value());
  EXPECT_TRUE(service_.artifacts().actions.empty());
  EXPECT_EQ(ax_state->GetAccessibilityModeForBrowserContext(&profile_),
            initial_ax_mode);
}

TEST_F(SkillRecordingServiceTest, OnScreenshotCapturedWithValidResult) {
  service_.StartRecording();
  task_environment_.FastForwardBy(base::Milliseconds(150));

  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:10, Y:20");
  service_.BindScreenshotCapturedCallbackForTesting(0).Run(
      CreateSuccessfulScreenshotResult());

  service_.StopRecording();
  const RecordingArtifacts& result = service_.artifacts();
  ASSERT_EQ(result.actions.size(), 1u);
  EXPECT_EQ(result.actions[0].type, SkillRecordingActionType::kLeftClick);
  EXPECT_EQ(result.actions[0].description, "Mouse Clicked at X:10, Y:20");
  EXPECT_EQ(result.actions[0].timestamp, base::Milliseconds(150));
  EXPECT_TRUE(result.actions[0].current_url.is_empty());
  EXPECT_EQ(result.actions[0].screenshot_jpeg_bytes,
            std::string("\x01\x02\x03\x04", 4));

  // Starting a new recording session clears artifacts from the previous
  // session.
  service_.StartRecording();
  EXPECT_TRUE(service_.artifacts().actions.empty());
  service_.StopRecording();
}

TEST_F(SkillRecordingServiceTest,
       OnScreenshotCapturedPreservesActionsWhenScreenshotMissingOrPending) {
  service_.StartRecording();
  task_environment_.FastForwardBy(base::Milliseconds(100));
  // Action 0 is left with no `OnScreenshotCaptured()` call (pending at stop).
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:10, Y:20");

  task_environment_.FastForwardBy(base::Milliseconds(250));
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:30, Y:40");

  // Missing `screenshot_result`, failed fetch, and out-of-bounds index.
  service_.BindScreenshotCapturedCallbackForTesting(1).Run(base::ok(
      std::make_unique<page_content_annotations::FetchPageContextResult>()));
  service_.BindScreenshotCapturedCallbackForTesting(1).Run(
      CreateFailedFetchResult());
  service_.BindScreenshotCapturedCallbackForTesting(99).Run(
      CreateSuccessfulScreenshotResult());

  // Empty `screenshot_data` or empty `mime_type` must be ignored even when APC
  // succeeds.
  auto empty_data_result =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  empty_data_result->annotated_page_content_result =
      page_content_annotations::PageContentResultWithEndTime(
          optimization_guide::AIPageContentResult());
  empty_data_result->screenshot_result =
      page_content_annotations::ScreenshotResult(/*dimensions=*/{});
  empty_data_result->screenshot_result->mime_type = "image/jpeg";
  service_.BindScreenshotCapturedCallbackForTesting(1).Run(
      base::ok(std::move(empty_data_result)));

  auto empty_mime_result =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  empty_mime_result->annotated_page_content_result =
      page_content_annotations::PageContentResultWithEndTime(
          optimization_guide::AIPageContentResult());
  empty_mime_result->screenshot_result =
      page_content_annotations::ScreenshotResult(/*dimensions=*/{});
  empty_mime_result->screenshot_result->screenshot_data = {1, 2, 3, 4};
  service_.BindScreenshotCapturedCallbackForTesting(1).Run(
      base::ok(std::move(empty_mime_result)));

  service_.StopRecording();
  const RecordingArtifacts& result = service_.artifacts();
  ASSERT_EQ(result.actions.size(), 2u);
  EXPECT_EQ(result.actions[0].description, "Mouse Clicked at X:10, Y:20");
  EXPECT_EQ(result.actions[0].timestamp, base::Milliseconds(100));
  EXPECT_TRUE(result.actions[0].screenshot_jpeg_bytes.empty());
  EXPECT_EQ(result.actions[1].description, "Mouse Clicked at X:30, Y:40");
  EXPECT_EQ(result.actions[1].timestamp, base::Milliseconds(350));
  EXPECT_TRUE(result.actions[1].screenshot_jpeg_bytes.empty());
}

TEST_F(SkillRecordingServiceTest,
       StopRecordingInvalidatesPendingScreenshotCallbacks) {
  service_.StartRecording();
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "First session action");
  page_content_annotations::FetchPageContextResultCallback stale_callback =
      service_.BindScreenshotCapturedCallbackForTesting(/*action_index=*/0);

  service_.StopRecording();
  ASSERT_EQ(service_.artifacts().actions.size(), 1u);
  EXPECT_TRUE(service_.artifacts().actions[0].screenshot_jpeg_bytes.empty());

  // Start a new recording session and capture a new action at index 0.
  service_.StartRecording();
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Second session action");

  // Running the stale callback from the first session must not attach its
  // screenshot to action 0 of the second session.
  std::move(stale_callback).Run(CreateSuccessfulScreenshotResult());

  service_.StopRecording();
  const RecordingArtifacts& second_result = service_.artifacts();
  ASSERT_EQ(second_result.actions.size(), 1u);
  EXPECT_EQ(second_result.actions[0].description, "Second session action");
  EXPECT_TRUE(second_result.actions[0].screenshot_jpeg_bytes.empty());
}

TEST_F(SkillRecordingServiceTest, IgnoresActionsWhenNotRecording) {
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:10, Y:20");
  service_.BindScreenshotCapturedCallbackForTesting(0).Run(
      CreateSuccessfulScreenshotResult());

  service_.StartRecording();
  service_.StopRecording();
  EXPECT_TRUE(service_.artifacts().actions.empty());
}

TEST_F(SkillRecordingServiceTest, CapsRecordedActionsAtMaxLimit) {
  service_.StartRecording();
  for (size_t i = 0; i < RecordingArtifacts::kMaxRecordedActions; ++i) {
    service_.CaptureAction(SkillRecordingActionType::kLeftClick, "Click");
  }
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Overflow click");

  service_.StopRecording();
  const RecordingArtifacts& result = service_.artifacts();
  ASSERT_EQ(result.actions.size(), RecordingArtifacts::kMaxRecordedActions);
  EXPECT_EQ(result.actions.back().description, "Click");
}

TEST_F(SkillRecordingServiceTest, IgnoresMultipleStartRecording) {
  const base::TimeTicks initial_start_time = base::TimeTicks::Now();
  service_.StartRecording();
  EXPECT_TRUE(service_.is_recording());
  EXPECT_EQ(service_.start_time(), initial_start_time);
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:10, Y:20");

  task_environment_.FastForwardBy(base::Seconds(5));

  // Calling `StartRecording()` again while already recording should be a no-op
  // and not reset actions.
  service_.StartRecording();
  EXPECT_TRUE(service_.is_recording());
  // The start time should be unchanged.
  EXPECT_EQ(service_.start_time(), initial_start_time);
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:30, Y:40");

  service_.StopRecording();
  EXPECT_FALSE(service_.is_recording());
  EXPECT_FALSE(service_.start_time().has_value());
  ASSERT_EQ(service_.artifacts().actions.size(), 2u);
}

TEST_F(SkillRecordingServiceTest, ShouldTrackBrowser_MatchesSameProfileOnly) {
  TestBrowserInstance same_profile_browser(&profile_);
  EXPECT_TRUE(service_.ShouldTrackBrowser(same_profile_browser.bwi()));
  EXPECT_FALSE(service_.ShouldTrackBrowser(nullptr));

  Profile* otr_profile = profile_.GetOffTheRecordProfile(
      Profile::OTRProfileID::PrimaryID(), /*create_if_needed=*/true);
  TestBrowserInstance otr_browser(otr_profile);
  EXPECT_FALSE(service_.ShouldTrackBrowser(otr_browser.bwi()));

  TestingProfile other_profile;
  TestBrowserInstance other_browser(&other_profile);
  EXPECT_FALSE(service_.ShouldTrackBrowser(other_browser.bwi()));
}

TEST_F(SkillRecordingServiceTest, RecordsLeftMouseClicksOnHttpOrHttpsTab) {
  TestBrowserInstance browser(&profile_);
  content::WebContents* tab =
      AddTab(&browser, GURL("https://example.com/page"));

  service_.StartRecording();
  EXPECT_EQ(
      page_content_annotations::PageContextFetcherManager::FromWebContents(tab),
      nullptr);
  task_environment_.FastForwardBy(base::Milliseconds(150));
  SimulateMouseDown(tab, 42.0f, 84.0f,
                    blink::WebPointerProperties::Button::kLeft);
  EXPECT_NE(
      page_content_annotations::PageContextFetcherManager::FromWebContents(tab),
      nullptr);

  service_.StopRecording();
  const RecordingArtifacts& result = service_.artifacts();
  ASSERT_EQ(result.actions.size(), 1u);
  EXPECT_EQ(result.actions[0].type, SkillRecordingActionType::kLeftClick);
  EXPECT_EQ(result.actions[0].description, "Clicked on 'Submit'");
  EXPECT_EQ(result.actions[0].timestamp, base::Milliseconds(150));
  EXPECT_EQ(result.actions[0].current_url, GURL("https://example.com/page"));
}

TEST_F(SkillRecordingServiceTest,
       FallsBackToCoordinatesAndCapturesScreenshotWhenAxTreeUnavailable) {
  TestBrowserInstance browser(&profile_);
  std::unique_ptr<content::WebContents> contents =
      content::WebContentsTester::CreateTestWebContents(
          &profile_, content::SiteInstance::Create(&profile_));
  content::WebContents* tab = contents.get();
  content::WebContentsTester::For(tab)->NavigateAndCommit(
      GURL("https://example.com/fresh"));
  PrepareWebContentsForInput(tab);
  browser.tab_strip_model()->InsertWebContentsAt(
      0, std::move(contents),
      AddTabTypes::ADD_INHERIT_OPENER | AddTabTypes::ADD_ACTIVE);

  service_.StartRecording();
  EXPECT_EQ(
      page_content_annotations::PageContextFetcherManager::FromWebContents(tab),
      nullptr);
  SimulateMouseDown(tab, 42.4f, 84.6f,
                    blink::WebPointerProperties::Button::kLeft);
  EXPECT_NE(
      page_content_annotations::PageContextFetcherManager::FromWebContents(tab),
      nullptr);

  service_.StopRecording();
  const RecordingArtifacts& result = service_.artifacts();
  ASSERT_EQ(result.actions.size(), 1u);
  EXPECT_EQ(result.actions[0].type, SkillRecordingActionType::kLeftClick);
  EXPECT_EQ(result.actions[0].description, "Clicked at X:42, Y:85");
  EXPECT_EQ(result.actions[0].current_url, GURL("https://example.com/fresh"));
}

TEST_F(SkillRecordingServiceTest, SanitizesRecordedUrls) {
  TestBrowserInstance browser(&profile_);
  content::WebContents* tab = AddTab(
      &browser, GURL("https://user:pass@example.com/page?q=secret#section"));

  service_.StartRecording();
  SimulateMouseDown(tab, 10.0f, 20.0f);

  // Navigate to a URL whose path exceeds `kMaxRecordedUrlBytes` and includes
  // query/fragment tokens; the path, query, and fragment should be cleared in
  // both `current_url` and the navigation `description`.
  content::WebContentsTester::For(tab)->NavigateAndCommit(GURL(base::StrCat(
      {"https://example.com/", std::string(kMaxRecordedUrlBytes, 'a'),
       "?token=secret#frag"})));
  PrepareWebContentsForInput(tab);
  SetDefaultClickableAXTree(tab, "Submit");
  SimulateMouseDown(tab, 30.0f, 40.0f);

  service_.StopRecording();
  EXPECT_THAT(
      service_.artifacts().actions,
      ElementsAre(
          ActionIs(SkillRecordingActionType::kLeftClick, "Clicked on 'Submit'",
                   GURL("https://example.com/page")),
          ActionIs(SkillRecordingActionType::kNavigation,
                   "Navigated to https://example.com/",
                   GURL("https://example.com/")),
          ActionIs(SkillRecordingActionType::kLeftClick, "Clicked on 'Submit'",
                   GURL("https://example.com/"))));
}

TEST_F(SkillRecordingServiceTest, IgnoresNonLeftMouseButtonClicks) {
  TestBrowserInstance browser(&profile_);
  content::WebContents* tab =
      AddTab(&browser, GURL("https://example.com/page"));

  service_.StartRecording();
  SimulateMouseDown(tab, 10.0f, 20.0f,
                    blink::WebPointerProperties::Button::kRight);
  SimulateMouseDown(tab, 30.0f, 40.0f,
                    blink::WebPointerProperties::Button::kMiddle);
  SimulateMouseDown(tab, 50.0f, 60.0f,
                    blink::WebPointerProperties::Button::kBack);
  SimulateMouseDown(tab, 70.0f, 80.0f,
                    blink::WebPointerProperties::Button::kForward);
  EXPECT_EQ(
      page_content_annotations::PageContextFetcherManager::FromWebContents(tab),
      nullptr);

  service_.StopRecording();
  EXPECT_TRUE(service_.artifacts().actions.empty());
}

TEST_F(SkillRecordingServiceTest, IgnoresClicksOnContextHubAndNonHttpUrls) {
  TestBrowserInstance browser(&profile_);
  content::WebContents* web_tab =
      AddTab(&browser, GURL("https://example.com/page"));
  SetCommittedTabTitle(web_tab, u"Example Page");
  content::WebContents* context_hub_tab =
      AddTab(&browser, GURL(chrome::kChromeUIContextHubURL));

  service_.StartRecording();

  // Clicking on `chrome://context-hub` (e.g., "Stop Recording") must be
  // ignored.
  SimulateMouseDown(context_hub_tab, 100.0f, 200.0f);

  // Switching to the HTTPS tab and clicking should record the tab switch and
  // the click.
  browser.tab_strip_model()->ActivateTabAt(0);
  SimulateMouseDown(web_tab, 55.0f, 65.0f);

  // Switching back to `chrome://context-hub` to stop recording and clicking
  // must not add a phantom click.
  browser.tab_strip_model()->ActivateTabAt(1);
  SimulateMouseDown(context_hub_tab, 100.0f, 200.0f);

  service_.StopRecording();
  EXPECT_THAT(service_.artifacts().actions,
              ElementsAre(ActionIs(SkillRecordingActionType::kTabChange,
                                   "Switched to tab: Example Page"),
                          ActionIs(SkillRecordingActionType::kLeftClick,
                                   "Clicked on 'Submit'")));
}

TEST_F(SkillRecordingServiceTest,
       SwitchesObservedTabWhenBrowserWindowActivationChanges) {
  TestBrowserInstance window1(&profile_);
  content::WebContents* tab1 =
      AddTab(&window1, GURL("https://example.com/window1"));
  SetDefaultClickableAXTree(tab1, "Window 1 Button");

  TestBrowserInstance window2(&profile_);
  content::WebContents* tab2 =
      AddTab(&window2, GURL("https://example.com/window2"));
  SetDefaultClickableAXTree(tab2, "Window 2 Button");

  // Make `window2` the most recently active window before starting recording.
  window2.Activate();

  service_.StartRecording();

  // Re-activating the already-active window must not emit a duplicate tab
  // switch.
  window2.Activate();

  // Initial observation should attach to `window2` (the active window), not
  // `window1` (the older inactive window).
  SimulateMouseDown(tab1, 11.0f, 22.0f);
  SimulateMouseDown(tab2, 33.0f, 44.0f);

  // Now switch window focus to `window1` without changing tabs inside
  // `window1`'s tab strip.
  window1.Activate();
  SimulateMouseDown(tab2, 55.0f, 66.0f);
  SimulateMouseDown(tab1, 77.0f, 88.0f);

  // Open and activate a temporary third window with two tabs, click inside the
  // active tab, and close the window; `CloseAllTabs()` must not record an
  // intermediate switch to `window3_background`, and `OnBrowserClosed()` must
  // switch back to `window1` and record the tab switch.
  auto window3 = std::make_unique<TestBrowserInstance>(&profile_);
  AddTab(window3.get(), GURL("https://example.com/window3_background"));
  content::WebContents* tab3 =
      AddTab(window3.get(), GURL("https://example.com/window3"));
  SetDefaultClickableAXTree(tab3, "Window 3 Button");
  window3->Activate();
  SimulateMouseDown(tab3, 12.0f, 34.0f);
  window3.reset();
  SimulateMouseDown(tab1, 90.0f, 95.0f);

  service_.StopRecording();
  EXPECT_THAT(
      service_.artifacts().actions,
      ElementsAre(ActionIs(SkillRecordingActionType::kLeftClick,
                           "Clicked on 'Window 2 Button'",
                           GURL("https://example.com/window2")),
                  ActionIs(SkillRecordingActionType::kTabChange,
                           "Switched to tab: https://example.com/window1",
                           GURL("https://example.com/window1")),
                  ActionIs(SkillRecordingActionType::kLeftClick,
                           "Clicked on 'Window 1 Button'",
                           GURL("https://example.com/window1")),
                  ActionIs(SkillRecordingActionType::kTabChange,
                           "Switched to tab: https://example.com/window3",
                           GURL("https://example.com/window3")),
                  ActionIs(SkillRecordingActionType::kLeftClick,
                           "Clicked on 'Window 3 Button'",
                           GURL("https://example.com/window3")),
                  ActionIs(SkillRecordingActionType::kTabChange,
                           "Switched to tab: https://example.com/window1",
                           GURL("https://example.com/window1")),
                  ActionIs(SkillRecordingActionType::kLeftClick,
                           "Clicked on 'Window 1 Button'",
                           GURL("https://example.com/window1"))));
}

TEST_F(SkillRecordingServiceTest, IgnoresClicksFromOtherProfiles) {
  TestBrowserInstance main_window(&profile_);
  content::WebContents* main_tab =
      AddTab(&main_window, GURL("https://example.com/main"));
  main_window.Activate();

  TestingProfile other_profile;
  TestBrowserInstance other_window(&other_profile);
  content::WebContents* other_tab =
      AddTab(&other_window, GURL("https://example.com/other"));
  other_window.Activate();

  service_.StartRecording();

  SimulateMouseDown(other_tab, 10.0f, 20.0f);
  SimulateMouseDown(main_tab, 30.0f, 40.0f);

  service_.StopRecording();
  const RecordingArtifacts& result = service_.artifacts();
  ASSERT_EQ(result.actions.size(), 1u);
  EXPECT_EQ(result.actions[0].description, "Clicked on 'Submit'");
}

TEST_F(SkillRecordingServiceTest,
       UpdatesObservedTabWhenActiveWebContentsIsReplaced) {
  TestBrowserInstance browser(&profile_);
  content::WebContents* original_tab =
      AddTab(&browser, GURL("https://example.com/original"));
  SetDefaultClickableAXTree(original_tab, "Original Button");

  service_.StartRecording();

  std::unique_ptr<content::WebContents> replacement_contents =
      content::WebContentsTester::CreateTestWebContents(
          &profile_, content::SiteInstance::Create(&profile_));
  content::WebContents* raw_replacement = replacement_contents.get();
  content::WebContentsTester::For(raw_replacement)
      ->NavigateAndCommit(GURL("https://example.com/replacement"));
  PrepareWebContentsForInput(raw_replacement);
  SetDefaultClickableAXTree(raw_replacement, "Replacement Button");

  std::unique_ptr<content::WebContents> old_contents =
      browser.tab_strip_model()->DiscardWebContents(
          original_tab, std::move(replacement_contents));

  SimulateMouseDown(old_contents.get(), 10.0f, 20.0f);
  SimulateMouseDown(raw_replacement, 50.0f, 60.0f);

  service_.StopRecording();
  const RecordingArtifacts& result = service_.artifacts();
  ASSERT_EQ(result.actions.size(), 1u);
  EXPECT_EQ(result.actions[0].description, "Clicked on 'Replacement Button'");
  EXPECT_EQ(result.actions[0].current_url,
            GURL("https://example.com/replacement"));
}

TEST_F(SkillRecordingServiceTest, RecordsTabSwitchesToHttpOrHttpsOnly) {
  TestBrowserInstance browser(&profile_);
  content::WebContents* web_tab =
      AddTab(&browser, GURL("https://example.com/page"));
  SetCommittedTabTitle(web_tab, u"Example Page");
  content::WebContents* context_hub_tab =
      AddTab(&browser, GURL("chrome://context-hub/#record-replay"));
  SetCommittedTabTitle(context_hub_tab, u"Context Hub");

  service_.StartRecording();

  // Switching from `chrome://context-hub/#record-replay` to the HTTPS tab
  // should record a tab change and request a viewport screenshot.
  browser.tab_strip_model()->ActivateTabAt(0);
  EXPECT_NE(
      page_content_annotations::PageContextFetcherManager::FromWebContents(
          web_tab),
      nullptr);

  // Switching back to `chrome://context-hub/#record-replay` must be ignored.
  browser.tab_strip_model()->ActivateTabAt(1);
  EXPECT_EQ(
      page_content_annotations::PageContextFetcherManager::FromWebContents(
          context_hub_tab),
      nullptr);

  service_.StopRecording();
  EXPECT_THAT(service_.artifacts().actions,
              ElementsAre(ActionIs(SkillRecordingActionType::kTabChange,
                                   "Switched to tab: Example Page",
                                   GURL("https://example.com/page"))));
}

TEST_F(SkillRecordingServiceTest,
       RecordsNavigationsOnObservedTabWithoutCapturingScreenshot) {
  TestBrowserInstance browser(&profile_);
  content::WebContents* tab =
      AddTab(&browser, GURL("https://example.com/initial"));

  service_.StartRecording();

  content::WebContentsTester::For(tab)->NavigateAndCommit(
      GURL("https://example.com/next?token=secret#section"));
  EXPECT_EQ(
      page_content_annotations::PageContextFetcherManager::FromWebContents(tab),
      nullptr);

  service_.StopRecording();
  EXPECT_THAT(service_.artifacts().actions,
              ElementsAre(AllOf(
                  ActionIs(SkillRecordingActionType::kNavigation,
                           "Navigated to https://example.com/next",
                           GURL("https://example.com/next")),
                  Field(&RecordedAction::screenshot_jpeg_bytes, IsEmpty()))));
}

TEST_F(SkillRecordingServiceTest, SanitizesUntitledAndMultilineTabTitles) {
  TestBrowserInstance browser(&profile_);
  AddTab(&browser, GURL("https://example.com/callback?oauth_code=secret#t"));
  content::WebContents* pending_nav_tab =
      AddTab(&browser, GURL("https://example.com/login"));
  SetCommittedTabTitle(pending_nav_tab, u"Login Page");
  content::WebContents* multiline_tab =
      AddTab(&browser, GURL("https://example.com/inbox"));
  SetCommittedTabTitle(multiline_tab, u"  Inbox\n--- Transcript 99 ---  ");
  content::WebContents* invisible_title_tab =
      AddTab(&browser, GURL("https://example.com/blank-title?token=secret"));
  SetCommittedTabTitle(invisible_title_tab, u" \u200B\n ");

  // Start an uncommitted pending navigation to an untitled URL containing
  // sensitive query parameters and override `WebContents::GetTitle()` with it
  // while `GetLastCommittedEntry()` remains on `login`.
  pending_nav_tab->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(
          GURL("https://idp.example/cb?code=pending_secret")));
  content::WebContentsTester::For(pending_nav_tab)
      ->SetTitle(u"https://idp.example/cb?code=pending_secret");
  ASSERT_NE(pending_nav_tab->GetController().GetPendingEntry(), nullptr);
  ASSERT_THAT(base::UTF16ToUTF8(pending_nav_tab->GetTitle()),
              HasSubstr("pending_secret"));

  service_.StartRecording();
  browser.tab_strip_model()->ActivateTabAt(0);
  browser.tab_strip_model()->ActivateTabAt(1);
  browser.tab_strip_model()->ActivateTabAt(2);
  browser.tab_strip_model()->ActivateTabAt(3);

  service_.StopRecording();
  EXPECT_THAT(
      service_.artifacts().actions,
      ElementsAre(
          Field(&RecordedAction::description,
                "Switched to tab: https://example.com/callback"),
          Field(&RecordedAction::description, "Switched to tab: Login Page"),
          Field(&RecordedAction::description,
                "Switched to tab: Inbox --- Transcript 99 ---"),
          Field(&RecordedAction::description,
                "Switched to tab: https://example.com/blank-title")));
}

TEST_F(SkillRecordingServiceTest,
       IgnoresErrorPageTabSwitchesAndHandlesTabAndLastWindowClose) {
  auto window = std::make_unique<TestBrowserInstance>(&profile_);
  content::WebContents* good_tab =
      AddTab(window.get(), GURL("https://example.com/good"));
  SetCommittedTabTitle(good_tab, u"Good Tab");

  content::WebContents* error_tab =
      AddTab(window.get(), GURL("https://example.com/initial"));
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      error_tab, GURL("https://example.com/broken"), net::ERR_TIMED_OUT);
  PrepareWebContentsForInput(error_tab);
  SetDefaultClickableAXTree(error_tab, "Reload");
  ASSERT_EQ(error_tab->GetLastCommittedURL(),
            GURL("https://example.com/broken"));
  ASSERT_TRUE(error_tab->GetPrimaryMainFrame()->IsErrorDocument());
  window->Activate();

  service_.StartRecording();

  // Switching from `error_tab` to `good_tab` records the switch.
  window->tab_strip_model()->ActivateTabAt(0);

  // Switching to `error_tab` and clicking inside it must both be ignored
  // without starting screenshot capture.
  window->tab_strip_model()->ActivateTabAt(1);
  SimulateMouseDown(error_tab, 20.0f, 30.0f);
  EXPECT_EQ(
      page_content_annotations::PageContextFetcherManager::FromWebContents(
          error_tab),
      nullptr);

  // Closing the active `error_tab` transitions selection back to `good_tab` and
  // records the switch.
  window->tab_strip_model()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE);

  // Closing the last remaining browser window resets observation cleanly
  // without recording a tab switch.
  window.reset();

  service_.StopRecording();
  EXPECT_THAT(service_.artifacts().actions,
              ElementsAre(ActionIs(SkillRecordingActionType::kTabChange,
                                   "Switched to tab: Good Tab"),
                          ActionIs(SkillRecordingActionType::kTabChange,
                                   "Switched to tab: Good Tab")));
}

TEST_F(SkillRecordingServiceTest, ForwardsTranscriptUpdatesToObservers) {
  TestSkillRecordingServiceObserver observer;
  service_.AddObserver(&observer);

  // Transcript updates while not recording are ignored.
  service_.OnTranscriptUpdateForTesting("ignored before start",
                                        base::Milliseconds(100),
                                        /*is_final=*/true);
  EXPECT_EQ(observer.transcript_update_count(), 0);
  EXPECT_TRUE(service_.artifacts().transcripts.empty());

  service_.StartRecording();

  // Partial transcripts are forwarded to observers but not stored in
  // `artifacts().transcripts`.
  service_.OnTranscriptUpdateForTesting("hello", base::Milliseconds(100),
                                        /*is_final=*/false);
  EXPECT_EQ(observer.transcript_update_count(), 1);
  EXPECT_EQ(observer.last_text(), "hello");
  EXPECT_EQ(observer.last_timestamp(), base::Milliseconds(100));
  EXPECT_FALSE(observer.last_is_final());
  EXPECT_TRUE(service_.artifacts().transcripts.empty());

  // Whitespace-only finalized transcripts are ignored when storing in
  // `artifacts().transcripts`.
  service_.OnTranscriptUpdateForTesting("   \t\n  ", base::Milliseconds(200),
                                        /*is_final=*/true);
  EXPECT_EQ(observer.transcript_update_count(), 2);
  EXPECT_TRUE(service_.artifacts().transcripts.empty());

  // Finalized transcripts are trimmed and stored in `artifacts().transcripts`,
  // and forwarded to observers.
  service_.OnTranscriptUpdateForTesting("  hello world \n",
                                        base::Milliseconds(250),
                                        /*is_final=*/true);
  EXPECT_EQ(observer.transcript_update_count(), 3);
  EXPECT_EQ(observer.last_text(), "  hello world \n");
  EXPECT_EQ(observer.last_timestamp(), base::Milliseconds(250));
  EXPECT_TRUE(observer.last_is_final());
  ASSERT_EQ(service_.artifacts().transcripts.size(), 1u);
  EXPECT_EQ(service_.artifacts().transcripts[0].text, "hello world");
  EXPECT_EQ(service_.artifacts().transcripts[0].timestamp,
            base::Milliseconds(250));

  service_.RemoveObserver(&observer);
  service_.OnTranscriptUpdateForTesting("ignored after remove",
                                        base::Milliseconds(400),
                                        /*is_final=*/false);
  EXPECT_EQ(observer.transcript_update_count(), 3);

  service_.StopRecording();

  service_.OnTranscriptUpdateForTesting("ignored after stop",
                                        base::Milliseconds(500),
                                        /*is_final=*/true);
  EXPECT_EQ(observer.transcript_update_count(), 3);
  EXPECT_EQ(service_.artifacts().transcripts.size(), 1u);

  // Starting a new recording session clears transcripts from the previous
  // session.
  service_.StartRecording();
  EXPECT_TRUE(service_.artifacts().transcripts.empty());
  service_.StopRecording();
}

TEST_F(SkillRecordingServiceTest, CapsRecordedTranscriptsAtMaxLimit) {
  service_.StartRecording();
  for (size_t i = 0; i < RecordingArtifacts::kMaxRecordedTranscripts; ++i) {
    service_.OnTranscriptUpdateForTesting("Segment", base::Milliseconds(100),
                                          /*is_final=*/true);
  }
  service_.OnTranscriptUpdateForTesting("Overflow segment",
                                        base::Milliseconds(200),
                                        /*is_final=*/true);

  service_.StopRecording();
  const RecordingArtifacts& result = service_.artifacts();
  ASSERT_EQ(result.transcripts.size(),
            RecordingArtifacts::kMaxRecordedTranscripts);
  EXPECT_EQ(result.transcripts.back().text, "Segment");
}

TEST_F(SkillRecordingServiceTest,
       GenerateSkillFromRecording_DelegatesRecordedSessionToModelExecutor) {
  service_.StartRecording();
  task_environment_.FastForwardBy(base::Milliseconds(150));
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:10, Y:20");
  service_.StopRecording();

  ExpectExecuteModel(HasSubstr("Mouse Clicked at X:10, Y:20"),
                     "1. Click at (10, 20)");

  TestFuture<std::optional<GeneratedSkill>> action_session_future;
  service_.GenerateSkillFromRecording(action_session_future.GetCallback());
  EXPECT_EQ(action_session_future.Get(),
            GeneratedSkill("1. Click at (10, 20)"));

  // A session containing only finalized voice transcripts (no actions) must
  // also delegate to `ExecuteModel()` with only the new session's artifacts.
  service_.StartRecording();
  service_.OnTranscriptUpdateForTesting("Open settings",
                                        base::Milliseconds(100),
                                        /*is_final=*/true);
  service_.StopRecording();

  ExpectExecuteModel(AllOf(HasSubstr("Open settings"),
                           Not(HasSubstr("Mouse Clicked at X:10, Y:20"))),
                     "1. Open settings");

  TestFuture<std::optional<GeneratedSkill>> transcript_session_future;
  service_.GenerateSkillFromRecording(transcript_session_future.GetCallback());
  EXPECT_EQ(transcript_session_future.Get(),
            GeneratedSkill("1. Open settings"));
}

TEST_F(SkillRecordingServiceTest,
       StartRecordingCancelsInFlightSkillGeneration) {
  service_.StartRecording();
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "First session action");
  service_.StopRecording();

  // Capture the `ExecuteModel()` completion callback without invoking it to
  // keep the MES request suspended in flight after the `ThreadPool`
  // request-building task finishes.
  TestFuture<optimization_guide::OptimizationGuideModelExecutionResultCallback>
      execute_called_future;
  EXPECT_CALL(mock_model_executor_, ExecuteModel(_, _, _, _))
      .WillOnce(WithArg<3>(
          [&](optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            execute_called_future.SetValue(std::move(callback));
          }));

  bool cancelled_callback_ran = false;
  TestFuture<std::optional<GeneratedSkill>> reentrant_future;
  // Verify recording state is already updated when `StartRecording()`
  // synchronously invokes the cancelled callback.
  service_.GenerateSkillFromRecording(base::BindLambdaForTesting(
      [&](std::optional<GeneratedSkill> generated_skill) {
        cancelled_callback_ran = true;
        EXPECT_EQ(generated_skill, std::nullopt);
        EXPECT_TRUE(service_.is_recording());
        EXPECT_TRUE(service_.artifacts().actions.empty());

        // Re-entrant calls during cancellation must be safely rejected.
        service_.StartRecording();
        service_.GenerateSkillFromRecording(reentrant_future.GetCallback());
        EXPECT_FALSE(reentrant_future.IsReady());
      }));
  optimization_guide::OptimizationGuideModelExecutionResultCallback
      stale_mes_callback = execute_called_future.Take();
  EXPECT_FALSE(cancelled_callback_ran);

  // Starting a new recording session must cancel the in-flight MES request from
  // the previous session and resolve its callback with `std::nullopt`.
  service_.StartRecording();
  EXPECT_TRUE(cancelled_callback_ran);
  EXPECT_EQ(reentrant_future.Get(), std::nullopt);
  service_.StopRecording();

  std::move(stale_mes_callback)
      .Run(CreateSkillGenerationMesResult("Stale response"), nullptr);
}

TEST_F(SkillRecordingServiceTest, ShutdownCancelsInFlightSkillGeneration) {
  service_.StartRecording();
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Recorded session action");
  service_.StopRecording();

  // Capture the `ExecuteModel()` completion callback without invoking it to
  // keep the MES request suspended in flight after the `ThreadPool`
  // request-building task finishes.
  TestFuture<optimization_guide::OptimizationGuideModelExecutionResultCallback>
      execute_called_future;
  EXPECT_CALL(mock_model_executor_, ExecuteModel(_, _, _, _))
      .WillOnce(WithArg<3>(
          [&](optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            execute_called_future.SetValue(std::move(callback));
          }));

  bool cancelled_callback_ran = false;
  service_.GenerateSkillFromRecording(base::BindLambdaForTesting(
      [&](std::optional<GeneratedSkill> generated_skill) {
        cancelled_callback_ran = true;
        EXPECT_EQ(generated_skill, std::nullopt);
        // Re-entrant `Shutdown()` and `StartRecording()` during `Shutdown()`
        // must be safely ignored.
        service_.Shutdown();
        service_.StartRecording();
        EXPECT_FALSE(service_.is_recording());
      }));
  optimization_guide::OptimizationGuideModelExecutionResultCallback
      stale_mes_callback = execute_called_future.Take();
  EXPECT_FALSE(cancelled_callback_ran);

  // Shutting down `SkillRecordingService` must cancel the in-flight MES request
  // and resolve its callback with `std::nullopt`.
  service_.Shutdown();
  EXPECT_TRUE(cancelled_callback_ran);

  std::move(stale_mes_callback)
      .Run(CreateSkillGenerationMesResult("Stale response"), nullptr);
}

TEST_F(SkillRecordingServiceTest,
       GenerateSkillFromRecording_EmptySessionOrAfterShutdown) {
  EXPECT_CALL(mock_model_executor_, ExecuteModel(_, _, _, _)).Times(0);

  TestFuture<std::optional<GeneratedSkill>> empty_session_future;
  service_.GenerateSkillFromRecording(empty_session_future.GetCallback());
  EXPECT_FALSE(empty_session_future.IsReady());
  EXPECT_EQ(empty_session_future.Get(), std::nullopt);

  service_.StartRecording();
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:10, Y:20");

  // Calling `GenerateSkillFromRecording()` while a recording is still active
  // must fail gracefully without calling `ExecuteModel()`.
  TestFuture<std::optional<GeneratedSkill>> active_recording_future;
  service_.GenerateSkillFromRecording(active_recording_future.GetCallback());
  EXPECT_FALSE(active_recording_future.IsReady());
  EXPECT_EQ(active_recording_future.Get(), std::nullopt);

  service_.StopRecording();

  // Calling `StartRecording()` or `GenerateSkillFromRecording()` after
  // `Shutdown()` must also fail gracefully without calling `ExecuteModel()`.
  service_.Shutdown();
  service_.StartRecording();
  EXPECT_FALSE(service_.is_recording());
  TestFuture<std::optional<GeneratedSkill>> shutdown_future;
  service_.GenerateSkillFromRecording(shutdown_future.GetCallback());
  EXPECT_FALSE(shutdown_future.IsReady());
  EXPECT_EQ(shutdown_future.Get(), std::nullopt);

  // A service constructed without a `RemoteModelExecutor` must also return
  // `std::nullopt`.
  SkillRecordingService service_without_executor(&profile_,
                                                 /*model_executor=*/nullptr);
  service_without_executor.StartRecording();
  service_without_executor.CaptureAction(SkillRecordingActionType::kLeftClick,
                                         "Mouse Clicked at X:10, Y:20");
  service_without_executor.StopRecording();
  TestFuture<std::optional<GeneratedSkill>> no_executor_future;
  service_without_executor.GenerateSkillFromRecording(
      no_executor_future.GetCallback());
  EXPECT_FALSE(no_executor_future.IsReady());
  EXPECT_EQ(no_executor_future.Get(), std::nullopt);
}

TEST_F(SkillRecordingServiceTest, ScreenshotFetchOptionsEnableRedactionViaApc) {
  page_content_annotations::FetchPageContextOptions options;
  SkillRecordingService::PopulateScreenshotFetchOptionsForTesting(options);
  ASSERT_TRUE(options.screenshot_options.has_value());
  EXPECT_FALSE(options.screenshot_options->capture_full_page());
  EXPECT_FALSE(options.screenshot_options->use_paint_preview());
  ASSERT_TRUE(options.annotated_page_content_options);
  EXPECT_TRUE(options.annotated_page_content_options->on_critical_path);
}

TEST_F(SkillRecordingServiceTest, DropsScreenshotWhenApcExtractionFails) {
  TestSkillRecordingServiceObserver observer;
  observer.Observe(&service_);

  service_.StartRecording();
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Mouse Clicked at X:10, Y:20");

  auto apc_failed_result =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  apc_failed_result->screenshot_result =
      page_content_annotations::ScreenshotResult(/*dimensions=*/{});
  apc_failed_result->screenshot_result->screenshot_data = {1, 2, 3, 4};
  apc_failed_result->screenshot_result->mime_type = "image/jpeg";
  ASSERT_FALSE(apc_failed_result->annotated_page_content_result.has_value());

  service_.BindScreenshotCapturedCallbackForTesting(0).Run(
      base::ok(std::move(apc_failed_result)));

  ASSERT_EQ(service_.artifacts().actions.size(), 1u);
  EXPECT_FALSE(service_.artifacts().actions[0].is_loading_screenshot);
  EXPECT_TRUE(service_.artifacts().actions[0].screenshot_jpeg_bytes.empty());
  ASSERT_FALSE(observer.action_updates().empty());
  EXPECT_FALSE(observer.action_updates().back().is_loading_screenshot);
  EXPECT_FALSE(observer.action_updates().back().has_screenshot);

  service_.StopRecording();
}

TEST_F(SkillRecordingServiceTest,
       NotifiesObserversAcrossRecordingAndScreenshotFailure) {
  using LifecycleEvent = TestSkillRecordingServiceObserver::LifecycleEvent;

  TestBrowserInstance browser(&profile_);
  browser.Activate();
  AddTab(&browser, GURL("https://example.com/form"));

  TestSkillRecordingServiceObserver observer;
  observer.Observe(&service_);

  service_.StartRecording();
  EXPECT_THAT(observer.lifecycle_events(),
              ElementsAre(LifecycleEvent::kRecordingStarted));

  // In unit tests without a compositor frame or renderer APC responder,
  // `FetchPageContext()` reports failure once the async APC request settles:
  // the first `OnActionUpdated()` notification reports
  // `is_loading_screenshot == true`, and the failure callback clears
  // `is_loading_screenshot` and notifies again so UI shimmers do not hang until
  // the session ends.
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Clicked Submit");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.action_updates().size() == 2u; }));
  EXPECT_THAT(observer.action_updates(),
              ElementsAre(
                  TestSkillRecordingServiceObserver::ActionUpdateRecord{
                      .action_index = 0u,
                      .description = "Clicked Submit",
                      .is_loading_screenshot = true,
                      .has_screenshot = false,
                  },
                  TestSkillRecordingServiceObserver::ActionUpdateRecord{
                      .action_index = 0u,
                      .description = "Clicked Submit",
                      .is_loading_screenshot = false,
                      .has_screenshot = false,
                  }));

  // Navigation actions do not capture screenshots and immediately report
  // `is_loading_screenshot` as `false` in a single notification.
  service_.CaptureAction(SkillRecordingActionType::kNavigation,
                         "Navigated to https://example.com/next");
  EXPECT_THAT(observer.action_updates(),
              ElementsAre(
                  TestSkillRecordingServiceObserver::ActionUpdateRecord{
                      .action_index = 0u,
                      .description = "Clicked Submit",
                      .is_loading_screenshot = true,
                      .has_screenshot = false,
                  },
                  TestSkillRecordingServiceObserver::ActionUpdateRecord{
                      .action_index = 0u,
                      .description = "Clicked Submit",
                      .is_loading_screenshot = false,
                      .has_screenshot = false,
                  },
                  TestSkillRecordingServiceObserver::ActionUpdateRecord{
                      .action_index = 1u,
                      .description = "Navigated to https://example.com/next",
                      .is_loading_screenshot = false,
                      .has_screenshot = false,
                  }));

  service_.StopRecording();
  EXPECT_THAT(observer.lifecycle_events(),
              ElementsAre(LifecycleEvent::kRecordingStarted,
                          LifecycleEvent::kRecordingStopped));
  EXPECT_EQ(observer.last_stopped_action_count(), 2u);
  EXPECT_FALSE(observer.stopped_had_loading_screenshot());

  // Shutting down while recording stops the active session first, then notifies
  // `OnSkillRecordingServiceShuttingDown()` once so `ScopedObservation`
  // observers can detach cleanly before `~SkillRecordingService()`.
  service_.StartRecording();
  EXPECT_THAT(observer.lifecycle_events(),
              ElementsAre(LifecycleEvent::kRecordingStarted,
                          LifecycleEvent::kRecordingStopped,
                          LifecycleEvent::kRecordingStarted));
  service_.CaptureAction(SkillRecordingActionType::kNavigation,
                         "Navigated to https://example.com/next");
  service_.Shutdown();
  service_.Shutdown();
  EXPECT_THAT(observer.lifecycle_events(),
              ElementsAre(LifecycleEvent::kRecordingStarted,
                          LifecycleEvent::kRecordingStopped,
                          LifecycleEvent::kRecordingStarted,
                          LifecycleEvent::kRecordingStopped,
                          LifecycleEvent::kServiceShuttingDown));
  EXPECT_EQ(observer.last_stopped_action_count(), 1u);
  EXPECT_FALSE(observer.stopped_had_loading_screenshot());
  EXPECT_FALSE(observer.IsObserving());
}

TEST_F(SkillRecordingServiceTest,
       CaptureActionClearsLoadingScreenshotIfObserverClosesWebContents) {
  TestBrowserInstance browser(&profile_);
  browser.Activate();
  AddTab(&browser, GURL("https://example.com/form"));

  TestSkillRecordingServiceObserver observer;
  observer.Observe(&service_);
  observer.SetOnLoadingActionUpdatedCallback(base::BindLambdaForTesting([&] {
    browser.tab_strip_model()->CloseWebContentsAt(
        0, TabCloseTypes::CLOSE_USER_GESTURE);
  }));

  service_.StartRecording();
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "Clicked Submit");

  EXPECT_THAT(observer.action_updates(),
              ElementsAre(
                  TestSkillRecordingServiceObserver::ActionUpdateRecord{
                      .action_index = 0u,
                      .description = "Clicked Submit",
                      .is_loading_screenshot = true,
                      .has_screenshot = false,
                  },
                  TestSkillRecordingServiceObserver::ActionUpdateRecord{
                      .action_index = 0u,
                      .description = "Clicked Submit",
                      .is_loading_screenshot = false,
                      .has_screenshot = false,
                  }));
  ASSERT_EQ(service_.artifacts().actions.size(), 1u);
  EXPECT_FALSE(service_.artifacts().actions[0].is_loading_screenshot);
  service_.StopRecording();
}

TEST_F(SkillRecordingServiceTest,
       StartRecordingNotifiesStartedBeforeCancellingPendingSkillGeneration) {
  using LifecycleEvent = TestSkillRecordingServiceObserver::LifecycleEvent;

  service_.StartRecording();
  service_.CaptureAction(SkillRecordingActionType::kLeftClick,
                         "First session action");
  service_.StopRecording();

  TestFuture<optimization_guide::OptimizationGuideModelExecutionResultCallback>
      execute_called_future;
  EXPECT_CALL(mock_model_executor_, ExecuteModel(_, _, _, _))
      .WillOnce(WithArg<3>(
          [&](optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            execute_called_future.SetValue(std::move(callback));
          }));

  service_.GenerateSkillFromRecording(base::BindLambdaForTesting(
      [&](std::optional<GeneratedSkill> generated_skill) {
        EXPECT_EQ(generated_skill, std::nullopt);
        service_.Shutdown();
      }));
  optimization_guide::OptimizationGuideModelExecutionResultCallback
      stale_mes_callback = execute_called_future.Take();

  TestSkillRecordingServiceObserver observer;
  observer.Observe(&service_);

  // `OnRecordingStarted()` must fire before `CancelPendingRequest()` runs the
  // cancelled `GenerateSkillCallback` (which calls `Shutdown()`), preserving
  // the `[kRecordingStarted, kRecordingStopped, kServiceShuttingDown]`
  // observer lifecycle order.
  service_.StartRecording();
  EXPECT_FALSE(service_.is_recording());
  EXPECT_FALSE(observer.IsObserving());
  EXPECT_THAT(observer.lifecycle_events(),
              ElementsAre(LifecycleEvent::kRecordingStarted,
                          LifecycleEvent::kRecordingStopped,
                          LifecycleEvent::kServiceShuttingDown));

  std::move(stale_mes_callback)
      .Run(CreateSkillGenerationMesResult("Stale response"), nullptr);
}

TEST_F(SkillRecordingServiceTest, ResetsMuteOnStartAndIgnoresMutedTranscripts) {
  MockObserver observer;
  base::ScopedObservation<SkillRecordingService,
                          SkillRecordingService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  // Pre-muting before `StartRecording()` notifies `OnMuteChanged(false)` after
  // `OnRecordingStarted()` when a new session starts unmuted, and updates
  // `OnAudioAvailabilityChanged(false)` when speech recognition is disabled.
  EXPECT_CALL(observer, OnMuteChanged(true)).Times(1);
  service_.SetMuted(true);
  EXPECT_TRUE(service_.is_muted());

  {
    testing::InSequence seq;
    EXPECT_CALL(observer, OnRecordingStarted()).Times(1);
    EXPECT_CALL(observer, OnMuteChanged(false)).Times(1);
    EXPECT_CALL(observer, OnAudioAvailabilityChanged(false)).Times(1);
  }
  service_.StartRecording();
  EXPECT_FALSE(service_.is_muted());
  EXPECT_FALSE(service_.is_audio_available());

  // `ToggleMute()` flips mute state, suppresses transcripts, and clamps
  // `OnAudioLevelChanged` to `0.0f` while muted.
  EXPECT_CALL(observer, OnMuteChanged(true)).Times(1);
  service_.ToggleMute();
  EXPECT_TRUE(service_.is_muted());

  EXPECT_CALL(observer, OnAudioLevelChanged(0.0f)).Times(1);
  service_.OnAudioLevelChangedForTesting(0.8f);
  service_.OnTranscriptUpdateForTesting("muted transcript",
                                        base::Milliseconds(100),
                                        /*is_final=*/true);
  EXPECT_TRUE(service_.artifacts().transcripts.empty());

  EXPECT_CALL(observer, OnMuteChanged(false)).Times(1);
  service_.ToggleMute();
  EXPECT_FALSE(service_.is_muted());

  EXPECT_CALL(observer, OnRecordingStopped(_)).Times(1);
  service_.StopRecording();
}
}  // namespace
}  // namespace context_hub
