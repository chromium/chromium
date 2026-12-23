// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/accessibility/read_anything/read_anything_app_controller.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "chrome/common/read_anything/read_anything.mojom-shared.h"
#include "chrome/common/read_anything/read_anything_util.h"
#include "chrome/common/read_anything/read_anything_webui_enums.mojom-shared.h"
#include "chrome/renderer/accessibility/ax_tree_distiller.h"
#include "chrome/renderer/accessibility/read_anything/read_aloud_app_model.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_distiller.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_distiller_factory.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_test_utils.h"
#include "components/translate/core/common/translate_features.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/test/mock_render_thread.h"
#include "gin/array_buffer.h"
#include "gin/public/isolate_holder.h"
#include "gin/v8_initializer.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/strings/grit/services_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_features.mojom.h"
#include "ui/accessibility/ax_location_and_scroll_updates.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/base/l10n/l10n_util.h"
#include "v8/include/cppgc/allocation.h"
#include "v8/include/v8-cppgc.h"

namespace {

constexpr char kAXTreeReadyHistogramName[] =
    "Accessibility.ReadAnything.TimeFromActiveAXTreeIDChangedToAXTreeReady2";

}  // namespace

class MockAXTreeDistiller : public AXTreeDistiller {
 public:
  explicit MockAXTreeDistiller(content::RenderFrame* render_frame)
      : AXTreeDistiller(render_frame, base::NullCallback()) {}
  MOCK_METHOD(void,
              Distill,
              (const ui::AXTree& tree,
               const ui::AXTreeUpdate& snapshot,
               const ukm::SourceId ukm_source_id),
              (override));
};

class MockReadAnythingUntrustedPageHandler
    : public read_anything::mojom::UntrustedPageHandler {
 public:
  MockReadAnythingUntrustedPageHandler() {
    ON_CALL(*this, RequestReadabilityDistillation(testing::_, testing::_))
        .WillByDefault([](read_anything::mojom::ReadabilityDistillationReason,
                          RequestReadabilityDistillationCallback callback) {
          std::move(callback).Run(
              read_anything::mojom::ReadabilityDistillationResult::kEmpty, "",
              "");
        });
    ON_CALL(*this, OnSelectionChange)
        .WillByDefault(base::test::RunOnceCallbackRepeatedly<5>(true));
    ON_CALL(*this, OnCollapseSelection)
        .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  }

  MOCK_METHOD(void,
              GetDependencyParserModel,
              (GetDependencyParserModelCallback mojo_callback),
              (override));
  MOCK_METHOD(void,
              GetVoicePackInfo,
              (const std::string& language),
              (override));
  MOCK_METHOD(void,
              InstallVoicePack,
              (const std::string& language),
              (override));
  MOCK_METHOD(void, UninstallVoice, (const std::string& language), (override));
  MOCK_METHOD(void,
              OnLinkClicked,
              (const ui::AXTreeID& target_tree_id, ui::AXNodeID target_node_id),
              (override));
  MOCK_METHOD(void,
              OnSelectionChange,
              (const ui::AXTreeID& target_tree_id,
               ui::AXNodeID anchor_node_id,
               int anchor_offset,
               ui::AXNodeID focus_node_id,
               int focus_offset,
               OnSelectionChangeCallback callback),
              (override));
  MOCK_METHOD(void,
              OnCollapseSelection,
              (OnCollapseSelectionCallback callback),
              (override));
  MOCK_METHOD(void, OnCopy, (), (override));
  MOCK_METHOD(void,
              OnLineSpaceChange,
              (read_anything::mojom::LineSpacing line_spacing),
              (override));
  MOCK_METHOD(void,
              OnLetterSpaceChange,
              (read_anything::mojom::LetterSpacing letter_spacing),
              (override));
  MOCK_METHOD(void, OnFontChange, (const std::string& font), (override));
  MOCK_METHOD(void, OnFontSizeChange, (double font_size), (override));
  MOCK_METHOD(void, OnLinksEnabledChanged, (bool enabled), (override));
  MOCK_METHOD(void, OnTranslationRequested, (), (override));
  MOCK_METHOD(void,
              CanManuallyTranslate,
              (CanManuallyTranslateCallback callback),
              (override));
  MOCK_METHOD(void, OnSendFeedback, (), (override));
  MOCK_METHOD(void, OnImagesEnabledChanged, (bool enabled), (override));
  MOCK_METHOD(void, OnSpeechRateChange, (double rate), (override));
  MOCK_METHOD(void,
              OnVoiceChange,
              (const std::string& voice, const std::string& lang),
              (override));
  MOCK_METHOD(void,
              OnLanguagePrefChange,
              (const std::string& lang, bool enabled),
              (override));
  MOCK_METHOD(void,
              OnColorChange,
              (read_anything::mojom::Colors color),
              (override));
  MOCK_METHOD(void,
              OnHighlightGranularityChanged,
              (read_anything::mojom::HighlightGranularity granularity),
              (override));
  MOCK_METHOD(void,
              OnLineFocusChanged,
              (read_anything::mojom::LineFocus current_line_focus,
               read_anything::mojom::LineFocus last_non_disabled_line_focus),
              (override));
  MOCK_METHOD(void,
              OnImageDataRequested,
              (const ::ui::AXTreeID& target_tree_id, int32_t target_node_id),
              (override));
  MOCK_METHOD(void, OnReadAloudAudioStateChange, (bool playing), (override));
  MOCK_METHOD(void, OnAiPlaybackStateChanged, (bool enabled), (override));
  MOCK_METHOD(void,
              OnAiPlaybackFeedback,
              (read_anything::mojom::AiPlaybackFeedbackPtr feedback),
              (override));
  MOCK_METHOD(void, LogExtensionState, (), (override));
  MOCK_METHOD(void,
              OnDistillationStatus,
              (read_anything::mojom::DistillationStatus, int word_count),
              (override));
  MOCK_METHOD(void, CloseUI, (), (override));
  MOCK_METHOD(void, TogglePinState, (), (override));
  MOCK_METHOD(void, TogglePresentation, (), (override));
  MOCK_METHOD(void, AckReadingModeHidden, (), (override));
  MOCK_METHOD(void, SendPinStateRequest, (), (override));
  MOCK_METHOD(void,
              OnDistillationStateChanged,
              (read_anything::mojom::ReadAnythingDistillationState new_state),
              (override));
  MOCK_METHOD(void, OnSpeechEngineStalled, (), (override));
  MOCK_METHOD(void,
              RequestReadabilityDistillation,
              (read_anything::mojom::ReadabilityDistillationReason,
               RequestReadabilityDistillationCallback),
              (override));

  mojo::PendingRemote<read_anything::mojom::UntrustedPageHandler>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }
  void FlushForTesting() { receiver_.FlushForTesting(); }

 private:
  mojo::Receiver<read_anything::mojom::UntrustedPageHandler> receiver_{this};
};

using testing::ElementsAre;
using testing::Mock;
using testing::SizeIs;

class ReadAnythingAppControllerTest : public testing::Test {
 public:
  ReadAnythingAppControllerTest() = default;
  ~ReadAnythingAppControllerTest() override = default;
  ReadAnythingAppControllerTest(const ReadAnythingAppControllerTest&) = delete;
  ReadAnythingAppControllerTest& operator=(
      const ReadAnythingAppControllerTest&) = delete;

  const std::string DOCS_URL =
      "https://docs.google.com/document/d/"
      "1t6x1PQaQWjE8wb9iyYmFaoK1XAEgsl8G1Hx3rzfpoKA/"
      "edit?ouid=103677288878638916900&usp=docs_home&ths=true";

  void SetUpIsolate() {
#ifdef V8_USE_EXTERNAL_STARTUP_DATA
    gin::V8Initializer::LoadV8Snapshot();
#endif
    gin::IsolateHolder::Initialize(gin::IsolateHolder::kStrictMode,
                                   gin::ArrayBufferAllocator::SharedInstance());
    isolate_holder_ = std::make_unique<gin::IsolateHolder>(
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        gin::IsolateHolder::kSingleThread,
        gin::IsolateHolder::IsolateType::kTest);
    controller_ = cppgc::MakeGarbageCollected<ReadAnythingAppController>(
        isolate_holder_->isolate()->GetCppHeap()->GetAllocationHandle(),
        /*render_frame=*/nullptr);

    auto test_ukm_recorder = std::make_unique<ukm::TestUkmRecorder>();
    test_ukm_recorder_ = test_ukm_recorder.get();
    controller_->ukm_recorder_ = std::move(test_ukm_recorder);
  }

  void SetUp() override {
    testing::Test::SetUp();
    SetUpIsolate();

    if (forced_distillation_method_) {
      controller_->set_forced_distillation_method_for_testing(
          *forced_distillation_method_);
    }

    // Set the page handler for testing.
    controller_->page_handler_.reset();
    controller_->page_handler_.Bind(page_handler_.BindNewPipeAndPassRemote());
    EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(page_handler_, AckReadingModeHidden())
        .Times(testing::AnyNumber());

    // Set distiller for testing.
    auto distiller = std::make_unique<MockAXTreeDistiller>(nullptr);
    distiller_ = distiller.get();
    controller_->distiller_ = std::move(distiller);

    // Create a tree id.
    tree_id_ = ui::AXTreeID::CreateNewAXTreeID();

    // Open Reading Mode so distillation isn't paused and metrics are recorded.
    controller_->OnReadingModeShown(
        read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
        read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

    DoInitialDistillation();
    // Stop the distillation status logging timer started during setup to
    // prevent it from firing or logging during test cases.
    controller_->distillation_status_logging_delay_timer_.Stop();
    controller_->has_logged_distillation_status_ = false;
  }

  virtual void DoInitialDistillation() {
    // Create simple AXTreeUpdate with a root node and 3 children.
    std::unique_ptr<ui::AXTreeUpdate> snapshot = test::CreateInitialUpdate();
    test::SetUpdateTreeID(snapshot.get(), tree_id_);

    // Send the snapshot to the controller and set its tree ID to be the active
    // tree ID. When the accessibility event is received and unserialized, the
    // controller will call distiller_->Distill().
    ExpectDistill(1);
    AccessibilityEventReceived({*snapshot});
    controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                         false);
    OnAXTreeDistilled();
    Mock::VerifyAndClearExpectations(distiller_);
  }

  void ExpectDistill(int times) {
    // When Readability is in-use, the Screen2x distiller isn't used, so
    // there will never be a Distill callback.
    int expected_times = (model().current_content_distillation_method() ==
                          read_anything::mojom::DistillationMethod::kScreen2x)
                             ? times
                             : 0;

    EXPECT_CALL(*distiller_, Distill).Times(expected_times);
  }

  void OnAXTreeDistilled() { OnAXTreeDistilled(tree_id_, {}); }

  void OnAXTreeDistilled(const ui::AXTreeID& tree_id,
                         const std::vector<ui::AXNodeID>& content_node_ids) {
    // In production code, OnAXTreeDistilled shouldn't be called when
    // Readability is being used, so tests will crash if they try to call it
    // directly.
    if (model().current_content_distillation_method() !=
        read_anything::mojom::DistillationMethod::kScreen2x) {
      return;
    }
    controller().OnAXTreeDistilled(tree_id, content_node_ids);
  }

  void TearDown() override {
    page_handler_.FlushForTesting();
    if (controller_) {
      controller_->OnDestruct();
      controller_ = nullptr;
    }
    distiller_ = nullptr;
    test_ukm_recorder_ = nullptr;
    isolate_holder_.reset();
    testing::Test::TearDown();
  }

  ReadAnythingAppController& controller() { return *controller_; }
  ReadAnythingAppModel& model() { return controller_->model_; }
  ReadAloudAppModel& read_aloud_model() {
    return controller_->read_aloud_model_;
  }

  void Distill() { controller_->Distill(); }

  // Makes the active tree a PDF with some content, and finishes distilling it.
  void SetUpDistilledPdf() {
    controller_->OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                         /*is_pdf=*/true);
    SendPdfPages({test::TextNode(/*id=*/2, u"Bonjour")}, /*loaded=*/true);
    OnAXTreeDistilled(tree_id_, {2});
  }

  // The distiller the controller is using now. Used for
  // kReadAnythingDistillerRefactor.
  ReadAnythingDistiller* active_distiller() {
    return controller_->active_distiller_.get();
  }

  // Replaces the controller's distiller factory with a `FactoryT`, built with
  // the same arguments the controller uses. Used for
  // kReadAnythingDistillerRefactor.
  template <typename FactoryT>
  void SetDistillerFactory() {
    controller_->active_distiller_.reset();
    controller_->distiller_factory_ = std::make_unique<FactoryT>(
        /*render_frame=*/nullptr,
        base::BindRepeating(&ReadAnythingAppModel::is_screen_ai_service_ready,
                            base::Unretained(&controller_->model_)),
        base::BindRepeating(
            &ReadAnythingAppController::RequestReadabilityDistillation,
            controller_->weak_ptr_factory_.GetWeakPtr()));
  }

  // Delivers pending replies from the page handler to the controller.
  void FlushPageHandlerReplies() {
    controller_->page_handler_.FlushForTesting();
  }

  void ClearForcedDistillationMethod() {
    controller_->forced_distillation_method_for_testing_.reset();
  }

  void LogSpeechStop(int source) { controller_->LogSpeechStop(source); }
  void ProcessModelUpdates() { controller_->ProcessModelUpdates(); }
  bool IsPdfDrawDebouncerRunning() const {
    return controller_->pdf_draw_debouncer_->IsRunning();
  }
  bool IsPostUserEntryDrawTimerRunning() const {
    return controller_->post_user_entry_draw_timer_->IsRunning();
  }
  bool IsNodePendingDeletion(ui::AXNodeID node_id) {
    return model().displayed_nodes_pending_deletion().contains(node_id);
  }
  void RecordScreen2xDistillationStatus() {
    controller_->RecordScreen2xDistillationStatus();
    page_handler_.FlushForTesting();
  }
  void VerifyAndClearPageHandlerExpectations() {
    page_handler_.FlushForTesting();
    Mock::VerifyAndClearExpectations(&page_handler_);
    EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(page_handler_, AckReadingModeHidden())
        .Times(testing::AnyNumber());
  }

  // Closes Reading Mode, then reopens it with the given `owner`.
  void CloseAndReopen(read_anything::mojom::ReadAnythingWebUiOwner owner) {
    CloseReadingMode();
    controller_->OnReadingModeShown(
        read_anything::mojom::ReadAnythingOpenTrigger::
            kReadAnythingTogglePresentationButton,
        owner);
  }

  // Closes Reading Mode. Closing acks the hide. Allow that even in tests that
  // cleared the expectations on `page_handler_`.
  void CloseReadingMode() {
    EXPECT_CALL(page_handler_, AckReadingModeHidden())
        .Times(testing::AnyNumber());
    controller_->OnReadingModeHidden(
        /*tab_active=*/true,
        read_anything::mojom::ReadAnythingWebUiOwner::kController);
  }

  // Switches to another tab. By default, Reading Mode is in the side panel,
  // which keeps hosting it in the background tab. Like closing, this acks the
  // hide.
  void SwitchToAnotherTab(
      read_anything::mojom::ReadAnythingWebUiOwner owner =
          read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel) {
    EXPECT_CALL(page_handler_, AckReadingModeHidden())
        .Times(testing::AnyNumber());
    controller_->OnReadingModeHidden(/*tab_active=*/false, owner);
  }

  // Returns to the tab, showing Reading Mode again with the given `owner`.
  void ReturnToTab(
      read_anything::mojom::ReadAnythingWebUiOwner owner =
          read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel) {
    controller_->OnReadingModeShown(
        read_anything::mojom::ReadAnythingOpenTrigger::kTabSwitch, owner);
  }

  void SendBatchUpdates() {
    std::vector<ui::AXTreeUpdate> batch_updates;
    for (int i = 2; i < 5; i++) {
      ui::AXTreeUpdate update;
      test::SetUpdateTreeID(&update, tree_id_);
      ui::AXNodeData node =
          test::TextNode(/* id= */ i, u"Node " + base::NumberToString16(i));
      update.nodes = {std::move(node)};
      batch_updates.push_back(std::move(update));
    }

    AccessibilityEventReceived(batch_updates);
  }

  std::vector<int> SendSimpleUpdateAndGetChildIds() {
    ui::AXTreeUpdate initial_update;
    test::SetUpdateTreeID(&initial_update, tree_id_);
    initial_update.root_id = 1;
    initial_update.nodes.resize(3);
    std::vector<int> child_ids;
    for (int i = 0; i < 3; i++) {
      int id = i + 2;
      child_ids.push_back(id);
      initial_update.nodes[i] = test::TextNodeWithTextFromId(id);
    }
    // No events we care about come about, so there's no distillation.
    ExpectDistill(0);
    AccessibilityEventReceived({std::move(initial_update)});
    EXPECT_EQ(u"234", controller().GetTextContent(1));
    Mock::VerifyAndClearExpectations(distiller_);
    return child_ids;
  }

  void AccessibilityEventReceived(
      const std::vector<ui::AXTreeUpdate>& updates,
      const std::vector<ui::AXEvent>& events = std::vector<ui::AXEvent>()) {
    controller().AccessibilityEventReceived(updates[0].tree_data.tree_id,
                                            updates, events);
  }

  // Simulates a selection change on the main page.
  void SetMainPageSelection(
      ui::AXNodeID anchor_id,
      int anchor_offset,
      ui::AXNodeID focus_id,
      int focus_offset,
      ax::mojom::EventFrom event_from = ax::mojom::EventFrom::kNone) {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_id_);
    update.event_from = event_from;
    update.tree_data.sel_anchor_object_id = anchor_id;
    update.tree_data.sel_anchor_offset = anchor_offset;
    update.tree_data.sel_focus_object_id = focus_id;
    update.tree_data.sel_focus_offset = focus_offset;
    AccessibilityEventReceived({std::move(update)});
  }

  // Simulates the user selecting text from node 2 to node 3 on the main page.
  // Unlike SetMainPageSelection(), this updates the tree's selection, so the
  // selection is processed as a non-collapsed selection on the page.
  void SelectTextOnPage() {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_id_);
    update.has_tree_data = true;
    update.tree_data.sel_anchor_object_id = 2;
    update.tree_data.sel_anchor_offset = 0;
    update.tree_data.sel_focus_object_id = 3;
    update.tree_data.sel_focus_offset = 1;
    AccessibilityEventReceived({std::move(update)});
  }

  // Opens reading mode to translate a PDF, and then fails the translation.
  void FailAwaitedTranslation() {
    controller().OnReadingModeShown(
        read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
        read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
    controller().OnTranslationFailed();
  }

  void ProcessDisplayNodes(const std::vector<ui::AXNodeID>& content_node_ids) {
    model().Reset(content_node_ids);
    model().ComputeDisplayNodeIdsForDistilledTree();
  }

  void SendUpdateWithNodes(std::vector<ui::AXNodeData> nodes) {
    SendUpdateWithNodes(std::move(nodes), tree_id_);
  }

  void SendUpdateWithNodes(std::vector<ui::AXNodeData> nodes,
                           const ui::AXTreeID& tree_id) {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_id);
    update.nodes = std::move(nodes);
    AccessibilityEventReceived({std::move(update)});
  }

  // Sends the active tree's PDF with the given pages under its PDF root, and
  // whether all of its pages are loaded into its accessibility tree.
  void SendPdfPages(std::vector<ui::AXNodeData> pages, bool loaded) {
    ui::AXNodeData root;
    root.id = 1;
    root.role = ax::mojom::Role::kPdfRoot;
    for (const ui::AXNodeData& page : pages) {
      root.child_ids.push_back(page.id);
    }
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_id_);
    update.tree_data.loaded = loaded;
    update.root_id = root.id;
    update.nodes = {std::move(root)};
    std::ranges::move(pages, std::back_inserter(update.nodes));
    AccessibilityEventReceived({std::move(update)});
  }

  void SendUpdateAndDistillNodes(std::vector<ui::AXNodeData> nodes) {
    SendUpdateWithNodes(nodes);

    std::vector<int> node_ids;
    for (const ui::AXNodeData& node : nodes) {
      node_ids.push_back(node.id);
    }

    OnAXTreeDistilled(tree_id_, node_ids);
  }

  // Adds a tree with content without making it active. An optional `url` is
  // set on the root, and optional `events` are sent with the update.
  void AddTree(const ui::AXTreeID& tree_id,
               const std::string& url = "",
               const std::vector<ui::AXEvent>& events = {}) {
    std::unique_ptr<ui::AXTreeUpdate> snapshot = test::CreateInitialUpdate();
    test::SetUpdateTreeID(snapshot.get(), tree_id);
    if (!url.empty()) {
      snapshot->nodes[0].role = ax::mojom::Role::kRootWebArea;
      snapshot->nodes[0].AddStringAttribute(ax::mojom::StringAttribute::kUrl,
                                            url);
    }
    AccessibilityEventReceived({*snapshot}, events);
  }

  void EnableReadAnythingTranslation() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitAndEnableFeature(
        features::kReadAnythingTranslation);
  }

  void EnableReadAnythingSendFeedback() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitAndEnableFeature(
        features::kReadAnythingSendFeedback);
  }

  void EnableReadability() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitAndEnableFeature(
        features::kReadAnythingWithReadability);
  }

  void StartLineFocusSession() { controller_->StartLineFocusSession(); }

  void LogLineFocusSession() { controller_->LogLineFocusSession(); }

  void AddLineFocusScrollDistance(int distance) {
    controller_->AddLineFocusScrollDistance(distance);
  }

  void AddLineFocusMouseDistance(int distance) {
    controller_->AddLineFocusMouseDistance(distance);
  }

  void IncrementLineFocusKeyboardLines() {
    controller_->IncrementLineFocusKeyboardLines();
  }

  void IncrementLineFocusSpeechLines() {
    controller_->IncrementLineFocusSpeechLines();
  }

  static constexpr ui::AXNodeID kId1 = 2;
  static constexpr ui::AXNodeID kId2 = 3;
  static constexpr ui::AXNodeID kId3 = 4;

  // TODO(crbug.com/571979322): Migrate these tests off the legacy `distiller_`
  // hook and remove this override once kReadAnythingDistillerRefactor is
  // removed.
  base::test::ScopedFeatureList distiller_refactor_feature_list_{
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kReadAnythingDistillerRefactor}};
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::MockRenderThread render_thread_;
  std::unique_ptr<gin::IsolateHolder> isolate_holder_;

  std::optional<read_anything::mojom::DistillationMethod>
      forced_distillation_method_;

  ui::AXTreeID tree_id_;
  raw_ptr<MockAXTreeDistiller> distiller_ = nullptr;
  raw_ptr<ukm::TestUkmRecorder> test_ukm_recorder_ = nullptr;
  testing::StrictMock<MockReadAnythingUntrustedPageHandler> page_handler_;
  base::test::ScopedFeatureList scoped_feature_list_;

  // ReadAnythingAppController constructor and destructor are protected so
  // it's not accessible by std::make_unique.
  raw_ptr<ReadAnythingAppController> controller_ = nullptr;
};

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ReadAnythingAppControllerTest, OnDeviceLocked_OnlyLogsIfSpeechPlaying) {
  read_aloud_model().SetSpeechPlaying(false);
  base::HistogramTester histogram_tester;

  controller().OnDeviceLocked();
  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));

  controller().OnDeviceLocked();
  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));

  read_aloud_model().SetSpeechPlaying(true);
  controller().OnDeviceLocked();
  histogram_tester.ExpectUniqueSample(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kLockChromeosDevice, 1);
}

TEST_F(ReadAnythingAppControllerTest, OnDeviceLocked_LogsWordsSeen) {
  base::HistogramTester histogram_tester;
  controller().UpdateWordsSeen(123);
  controller().OnDeviceLocked();

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsSeenHistogramName, 123, 1);
}

TEST_F(ReadAnythingAppControllerTest, OnDeviceLocked_ResetsWordsSeen) {
  controller().UpdateWordsSeen(123);
  controller().OnDeviceLocked();

  EXPECT_EQ(0, model().words_seen());
}

TEST_F(ReadAnythingAppControllerTest, OnDeviceLocked_LogsWordsHeard) {
  base::HistogramTester histogram_tester;
  controller().UpdateWordsHeard(123);
  controller().OnDeviceLocked();

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsHeardHistogramName, 123, 1);
}

TEST_F(ReadAnythingAppControllerTest, OnDeviceLocked_ResetsWordsHeard) {
  controller().UpdateWordsHeard(123);
  controller().OnDeviceLocked();

  EXPECT_EQ(0, model().words_heard());
}

TEST_F(ReadAnythingAppControllerTest,
       OnDeviceLocked_LogsLineFocusSessionWithFlag) {
  base::HistogramTester histogram_tester;
  StartLineFocusSession();
  controller().OnDeviceLocked();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 1);
}
#endif

TEST_F(ReadAnythingAppControllerTest, OnIsAudioCurrentlyPlayingChanged) {
  controller().OnIsAudioCurrentlyPlayingChanged(true);
  EXPECT_CALL(page_handler_, OnReadAloudAudioStateChange(true)).Times(1);
  controller().OnIsAudioCurrentlyPlayingChanged(false);
  EXPECT_CALL(page_handler_, OnReadAloudAudioStateChange(false)).Times(1);
}

TEST_F(ReadAnythingAppControllerTest, OnReadingModeHidden_SendsAck) {
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);
  EXPECT_CALL(page_handler_, AckReadingModeHidden()).Times(1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeHidden_OnlyLogsIfSpeechPlaying) {
  read_aloud_model().SetSpeechPlaying(false);
  base::HistogramTester histogram_tester;

  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);
  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));

  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);
  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));

  read_aloud_model().SetSpeechPlaying(true);
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);
  histogram_tester.ExpectUniqueSample(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kCloseReadingMode, 1);
  EXPECT_CALL(page_handler_, AckReadingModeHidden()).Times(3);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeHidden_DoesNotLogIfTabActive) {
  read_aloud_model().SetSpeechPlaying(true);
  base::HistogramTester histogram_tester;

  controller().OnReadingModeHidden(
      false, read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
}

TEST_F(ReadAnythingAppControllerTest, OnReadingModeHidden_LogsWordsSeen) {
  base::HistogramTester histogram_tester;
  controller().UpdateWordsSeen(123);
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsSeenHistogramName, 123, 1);
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeHidden_LogsWordsSeenIfTabNotActive) {
  base::HistogramTester histogram_tester;
  controller().UpdateWordsSeen(123);
  controller().OnReadingModeHidden(
      false, read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsSeenHistogramName, 123, 1);
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
}

TEST_F(ReadAnythingAppControllerTest, OnReadingModeHidden_ResetsWordsSeen) {
  controller().UpdateWordsSeen(123);
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);

  EXPECT_EQ(0, model().words_seen());
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
}

TEST_F(ReadAnythingAppControllerTest, OnReadingModeHidden_LogsWordsHeard) {
  base::HistogramTester histogram_tester;
  controller().UpdateWordsHeard(123);
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsHeardHistogramName, 123, 1);
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeHidden_LogsWordsHeardIfTabNotActive) {
  base::HistogramTester histogram_tester;
  controller().UpdateWordsHeard(123);
  controller().OnReadingModeHidden(
      false, read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsHeardHistogramName, 123, 1);
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
}

TEST_F(ReadAnythingAppControllerTest, OnReadingModeHidden_ResetsWordsHeard) {
  controller().UpdateWordsHeard(123);
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);

  EXPECT_EQ(0, model().words_heard());
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
}

TEST_F(ReadAnythingAppControllerTest, OnDistilled_Screen2x_LogsMetric) {
  base::HistogramTester histogram_tester;
  const int word_count = 100;
  // Ensure we are using Screen2x.
  model().set_current_content_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  controller().OnDistilled(word_count);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.WordsDistilledOnNewPage", word_count, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.WordsDistilledByReadability", 0);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeHidden_LogsLineFocusSessionWithFlag) {
  base::HistogramTester histogram_tester;
  StartLineFocusSession();
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 1);
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
}

TEST_F(ReadAnythingAppControllerTest, OnTabWillDetach_OnlyLogsIfSpeechPlaying) {
  read_aloud_model().SetSpeechPlaying(false);
  base::HistogramTester histogram_tester;

  controller().OnTabWillDetach();
  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));

  controller().OnTabWillDetach();
  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));

  read_aloud_model().SetSpeechPlaying(true);
  controller().OnTabWillDetach();
  histogram_tester.ExpectUniqueSample(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kCloseTabOrWindow, 1);
}

TEST_F(ReadAnythingAppControllerTest, OnTabWillDetach_LogsWordsSeen) {
  base::HistogramTester histogram_tester;
  controller().UpdateWordsSeen(123456);
  controller().OnTabWillDetach();

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsSeenHistogramName, 123456, 1);
}

TEST_F(ReadAnythingAppControllerTest, OnTabWillDetach_ResetsWordsSeen) {
  controller().UpdateWordsSeen(123);
  controller().OnTabWillDetach();

  EXPECT_EQ(0, model().words_seen());
}

TEST_F(ReadAnythingAppControllerTest, OnTabWillDetach_LogsWordsHeard) {
  base::HistogramTester histogram_tester;
  controller().UpdateWordsHeard(1357);
  controller().OnTabWillDetach();

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsHeardHistogramName, 1357, 1);
}

TEST_F(ReadAnythingAppControllerTest, OnTabWillDetach_ResetsWordsHeard) {
  controller().UpdateWordsHeard(2468);
  controller().OnTabWillDetach();

  EXPECT_EQ(0, model().words_heard());
}

TEST_F(ReadAnythingAppControllerTest,
       OnTabWillDetach_LogsLineFocusSessionWithFlag) {
  base::HistogramTester histogram_tester;
  StartLineFocusSession();
  controller().OnTabWillDetach();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 1);
}

TEST_F(ReadAnythingAppControllerTest, OnUrlInformationSet_LogsReload) {
  read_aloud_model().SetSpeechPlaying(true);
  ui::AXTreeUpdate update1;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update1, id_1);
  ui::AXNodeData root1 = test::LinkNode(/* id= */ 1, "https://www.google.com");
  update1.root_id = root1.id;
  update1.nodes = {std::move(root1)};

  ui::AXTreeUpdate update2;
  ui::AXTreeID id_2 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update2, id_2);
  ui::AXNodeData root2 = test::LinkNode(/* id= */ 5, "https://www.google.com");
  update2.root_id = root2.id;
  update2.nodes = {std::move(root2)};
  base::HistogramTester histogram_tester;

  AccessibilityEventReceived({std::move(update1)});
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);
  histogram_tester.ExpectBucketCount(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kChangePage, 1);

  AccessibilityEventReceived({std::move(update2)});
  controller().OnActiveAXTreeIDChanged(id_2, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_2)->is_url_information_set);
  histogram_tester.ExpectBucketCount(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kReloadPage, 1);
}

TEST_F(ReadAnythingAppControllerTest, OnUrlInformationSet_LogsNewPage) {
  read_aloud_model().SetSpeechPlaying(true);
  ui::AXTreeUpdate update1;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update1, id_1);
  ui::AXNodeData root1 = test::LinkNode(/* id= */ 1, "https://www.google.com");
  update1.root_id = root1.id;
  update1.nodes = {std::move(root1)};

  ui::AXTreeUpdate update2;
  ui::AXTreeID id_2 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update2, id_2);
  ui::AXNodeData root2 = test::LinkNode(/* id= */ 5, "https://waymo.com");
  update2.root_id = root2.id;
  update2.nodes = {std::move(root2)};
  base::HistogramTester histogram_tester;

  AccessibilityEventReceived({std::move(update1)});
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);

  AccessibilityEventReceived({std::move(update2)});
  controller().OnActiveAXTreeIDChanged(id_2, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_2)->is_url_information_set);
  histogram_tester.ExpectBucketCount(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kChangePage, 2);
}

TEST_F(ReadAnythingAppControllerTest,
       OnUrlInformationSet_DoesNotLogIfSpeechWasNotPlaying) {
  read_aloud_model().SetSpeechPlaying(false);
  ui::AXTreeUpdate update1;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update1, id_1);
  ui::AXNodeData root1 = test::LinkNode(/* id= */ 1, "https://www.google.com");
  update1.root_id = root1.id;
  update1.nodes = {std::move(root1)};

  ui::AXTreeUpdate update2;
  ui::AXTreeID id_2 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update2, id_2);
  ui::AXNodeData root2 = test::LinkNode(/* id= */ 5, "https://waymo.com");
  update2.root_id = root2.id;
  update2.nodes = {std::move(root2)};
  base::HistogramTester histogram_tester;

  AccessibilityEventReceived({std::move(update1)});
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);

  AccessibilityEventReceived({std::move(update2)});
  controller().OnActiveAXTreeIDChanged(id_2, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_2)->is_url_information_set);
  histogram_tester.ExpectTotalCount(
      ReadAloudAppModel::kSpeechStopSourceHistogramName, 0);
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_UnknownTree_LogsChangePageWhenSpeechPlaying) {
  read_aloud_model().SetSpeechPlaying(true);
  base::HistogramTester histogram_tester;

  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  histogram_tester.ExpectUniqueSample(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kChangePage, 1);

  // A later URL update should not fire a leftover callback from the unknown
  // tree.
  read_aloud_model().SetSpeechPlaying(false);
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, ui::AXTreeID::CreateNewAXTreeID());
  ui::AXNodeData root = test::LinkNode(/*id=*/1, "https://www.google.com");
  update.root_id = root.id;
  update.nodes = {std::move(root)};

  AccessibilityEventReceived({std::move(update)});
  histogram_tester.ExpectTotalCount(
      ReadAloudAppModel::kSpeechStopSourceHistogramName, 1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_UnknownTree_LogsPendingUrlCallback) {
  read_aloud_model().SetSpeechPlaying(true);
  base::HistogramTester histogram_tester;

  // Switch to a new tree whose URL update never arrives, queueing the callback.
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  histogram_tester.ExpectTotalCount(
      ReadAloudAppModel::kSpeechStopSourceHistogramName, 0);

  // Switching to an unknown tree after speech stops logs the pending stop
  // immediately and clears the callback so a later URL update does not fire it.
  read_aloud_model().SetSpeechPlaying(false);
  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  histogram_tester.ExpectUniqueSample(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kChangePage, 1);

  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, ui::AXTreeID::CreateNewAXTreeID());
  ui::AXNodeData root = test::LinkNode(/*id=*/1, "https://www.google.com");
  update.root_id = root.id;
  update.nodes = {std::move(root)};

  AccessibilityEventReceived({std::move(update)});
  histogram_tester.ExpectTotalCount(
      ReadAloudAppModel::kSpeechStopSourceHistogramName, 1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_ValidTree_CarriesForwardPendingUrlCallback) {
  ui::AXTreeUpdate initial_update;
  ui::AXTreeID initial_id = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&initial_update, initial_id);
  ui::AXNodeData initial_root =
      test::LinkNode(/*id=*/1, "https://www.google.com");
  initial_update.root_id = initial_root.id;
  initial_update.nodes = {std::move(initial_root)};
  AccessibilityEventReceived({std::move(initial_update)});
  controller().OnActiveAXTreeIDChanged(initial_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);

  read_aloud_model().SetSpeechPlaying(true);
  base::HistogramTester histogram_tester;

  // Switch to an intermediate tree whose URL update never arrives.
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  histogram_tester.ExpectTotalCount(
      ReadAloudAppModel::kSpeechStopSourceHistogramName, 0);

  // Switching to the next valid tree after speech stops carries the pending
  // callback forward so reload vs. page change is still logged once its URL
  // arrives.
  read_aloud_model().SetSpeechPlaying(false);
  ui::AXTreeID next_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(next_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);

  ui::AXTreeUpdate next_update;
  test::SetUpdateTreeID(&next_update, next_id);
  ui::AXNodeData next_root = test::LinkNode(/*id=*/2, "https://www.google.com");
  next_update.root_id = next_root.id;
  next_update.nodes = {std::move(next_root)};
  AccessibilityEventReceived({std::move(next_update)});

  histogram_tester.ExpectUniqueSample(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kReloadPage, 1);
}

TEST_F(ReadAnythingAppControllerTest, OnLetterSpacingChange_ValidChange) {
  static constexpr auto kLetterSpacing =
      read_anything::mojom::LetterSpacing::kWide;
  controller().OnLetterSpacingChange(std::to_underlying(kLetterSpacing));
  EXPECT_CALL(page_handler_, OnLetterSpaceChange(kLetterSpacing)).Times(1);
  ASSERT_EQ(controller().LetterSpacing(), std::to_underlying(kLetterSpacing));
}

TEST_F(ReadAnythingAppControllerTest, OnLetterSpacingChange_InvalidChange) {
  controller().OnLetterSpacingChange(
      std::to_underlying(read_anything::mojom::LetterSpacing::kMaxValue) + 1);
  EXPECT_CALL(page_handler_, OnLetterSpaceChange).Times(0);
}

TEST_F(ReadAnythingAppControllerTest, OnLineSpacingChange_ValidChange) {
  static constexpr auto kLineSpacing =
      read_anything::mojom::LineSpacing::kVeryLoose;
  controller().OnLineSpacingChange(std::to_underlying(kLineSpacing));
  EXPECT_CALL(page_handler_, OnLineSpaceChange(kLineSpacing)).Times(1);
  ASSERT_EQ(controller().LineSpacing(), std::to_underlying(kLineSpacing));
}

TEST_F(ReadAnythingAppControllerTest, OnLineSpacingChange_InvalidChange) {
  controller().OnLineSpacingChange(
      std::to_underlying(read_anything::mojom::LineSpacing::kMaxValue) + 1);
  EXPECT_CALL(page_handler_, OnLineSpaceChange).Times(0);
}

TEST_F(ReadAnythingAppControllerTest, OnThemeChange_ValidChange) {
  static constexpr auto kColor = read_anything::mojom::Colors::kYellow;
  controller().OnThemeChange(std::to_underlying(kColor));
  EXPECT_CALL(page_handler_, OnColorChange(kColor)).Times(1);
  ASSERT_EQ(controller().ColorTheme(), std::to_underlying(kColor));
}

TEST_F(ReadAnythingAppControllerTest, OnThemeChange_InvalidChange) {
  controller().OnThemeChange(
      std::to_underlying(read_anything::mojom::Colors::kMaxValue) + 1);
  EXPECT_CALL(page_handler_, OnColorChange).Times(0);
}

TEST_F(ReadAnythingAppControllerTest, OnFontChange_UpdatesFont) {
  std::string expected_font = "Roboto";

  controller().OnFontChange(expected_font);

  EXPECT_CALL(page_handler_, OnFontChange(expected_font)).Times(1);
  ASSERT_EQ(controller().FontName(), expected_font);
}

TEST_F(ReadAnythingAppControllerTest, GetValidatedFontName_FontWithQuotes) {
  std::string expected_font = "\"Lexend Deca\"";
  std::string actual_font = controller().GetValidatedFontName("Lexend Deca");
  ASSERT_EQ(actual_font, expected_font);
}

TEST_F(ReadAnythingAppControllerTest, GetValidatedFontName_FontWithoutQuotes) {
  std::string expected_font = "serif";
  std::string actual_font = controller().GetValidatedFontName("Serif");
  ASSERT_EQ(actual_font, expected_font);
}

TEST_F(ReadAnythingAppControllerTest, GetValidatedFontName_InvalidFont) {
  // All languages have the same default font.
  std::string expected_font = GetSupportedFonts("en").front();
  std::string actual_font =
      controller().GetValidatedFontName("not a real font");
  ASSERT_EQ(actual_font, expected_font);
}

TEST_F(ReadAnythingAppControllerTest, GetValidatedFontName_UnsupportedFont) {
  // All languages have the same default font.
  std::string expected_font = GetSupportedFonts("en").front();
  std::string actual_font =
      controller().GetValidatedFontName("Times New Roman");
  ASSERT_EQ(actual_font, expected_font);
}

TEST_F(ReadAnythingAppControllerTest, OnSpeechRateChange) {
  double expected_rate = 1.5;

  controller().OnSpeechRateChange(expected_rate);

  EXPECT_CALL(page_handler_, OnSpeechRateChange(expected_rate)).Times(1);
  ASSERT_EQ(read_aloud_model().speech_rate(), expected_rate);
}

TEST_F(ReadAnythingAppControllerTest, IsImprovedReadAloudEnabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeature(features::kImprovedReadAloud);
  EXPECT_TRUE(controller().IsImprovedReadAloudEnabled());

  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(features::kImprovedReadAloud);
  EXPECT_FALSE(controller().IsImprovedReadAloudEnabled());
}

TEST_F(ReadAnythingAppControllerTest, IsReadAnythingImprovedUiEnabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeature(features::kReadAnythingImprovedUi);
  EXPECT_TRUE(controller().IsReadAnythingImprovedUiEnabled());

  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(features::kReadAnythingImprovedUi);
  EXPECT_FALSE(controller().IsReadAnythingImprovedUiEnabled());
}

TEST_F(ReadAnythingAppControllerTest, OnLanguagePrefChange) {
  std::string enabled_lang = "ja-jp";
  std::string disabled_lang = "en-us";

  controller().OnLanguagePrefChange(enabled_lang, true);
  controller().OnLanguagePrefChange(disabled_lang, true);
  controller().OnLanguagePrefChange(disabled_lang, false);

  EXPECT_CALL(page_handler_, OnLanguagePrefChange).Times(3);
  EXPECT_THAT(read_aloud_model().languages_enabled_in_pref(),
              testing::Contains(enabled_lang));
  EXPECT_THAT(read_aloud_model().languages_enabled_in_pref(),
              testing::Not(testing::Contains(disabled_lang)));
}

TEST_F(ReadAnythingAppControllerTest, GetStoredVoice_ReturnsLatestVoice) {
  std::string current_lang = "it-IT";
  std::string current_voice = "Italian voice 3";
  std::string previous_voice = "Dutch voice 1";

  controller().SetLanguageForTesting(current_lang);
  controller().OnVoiceChange(previous_voice, current_lang);
  controller().OnVoiceChange(current_voice, current_lang);

  EXPECT_CALL(page_handler_, OnVoiceChange).Times(2);
  ASSERT_EQ(controller().GetStoredVoice(), current_voice);
}

TEST_F(ReadAnythingAppControllerTest,
       GetStoredVoice_ReturnsPreferredVoiceForLang) {
  std::string current_lang = "it-IT";
  std::string other_lang = "de-DE";
  std::string current_voice = "Italian voice 3";
  std::string previous_voice = "Dutch voice 1";

  controller().SetLanguageForTesting(current_lang);
  controller().OnVoiceChange(previous_voice, current_lang);
  controller().OnVoiceChange(current_voice, other_lang);

  EXPECT_CALL(page_handler_, OnVoiceChange).Times(2);

  // Even though the current language is Italian, the preferred voice for
  // Italian was selected as the Dutch voice, so this is the voice that should
  // be used.
  ASSERT_EQ(controller().GetStoredVoice(), previous_voice);
}

TEST_F(ReadAnythingAppControllerTest, GetStoredVoice_NoVoices_ReturnsEmpty) {
  ASSERT_EQ(controller().GetStoredVoice(), "");
}

TEST_F(ReadAnythingAppControllerTest,
       GetStoredVoice_CurrentBaseLangStored_ReturnsExpectedVoice) {
  std::string base_lang = "fr";
  std::string expected_voice_name = "French voice 1";

  controller().OnVoiceChange(expected_voice_name, base_lang);
  controller().SetLanguageForTesting(base_lang);

  EXPECT_CALL(page_handler_, OnVoiceChange).Times(1);
  ASSERT_EQ(controller().GetStoredVoice(), expected_voice_name);
}

TEST_F(ReadAnythingAppControllerTest,
       GetStoredVoice_CurrentFullLangStored_ReturnsExpectedVoice) {
  std::string full_lang = "en-UK";
  std::string expected_voice_name = "British voice 45";

  controller().OnVoiceChange(expected_voice_name, full_lang);
  controller().SetLanguageForTesting(full_lang);

  EXPECT_CALL(page_handler_, OnVoiceChange).Times(1);
  ASSERT_EQ(controller().GetStoredVoice(), expected_voice_name);
}

TEST_F(
    ReadAnythingAppControllerTest,
    GetStoredVoice_BaseLangStoredButCurrentLangIsFull_ReturnsStoredBaseLang) {
  std::string base_lang = "zh";
  std::string full_lang = "zh-TW";
  std::string expected_voice_name = "Chinese voice";

  controller().OnVoiceChange(expected_voice_name, base_lang);
  controller().SetLanguageForTesting(full_lang);

  EXPECT_CALL(page_handler_, OnVoiceChange).Times(1);
  ASSERT_EQ(controller().GetStoredVoice(), expected_voice_name);
}

TEST_F(ReadAnythingAppControllerTest,
       GetStoredVoice_CurrentLangNotStored_ReturnsEmpty) {
  std::string current_lang = "de-DE";
  std::string stored_lang = "it-IT";

  controller().OnVoiceChange("Italian voice 3", stored_lang);
  controller().SetLanguageForTesting(current_lang);

  EXPECT_CALL(page_handler_, OnVoiceChange).Times(1);
  ASSERT_EQ(controller().GetStoredVoice(), "");
}

TEST_F(ReadAnythingAppControllerTest,
       OnSettingsRestoredFromPrefs_WithLineFocusFlag) {
  auto settings = read_anything::mojom::ReadAnythingSettings::New();
  settings->line_spacing = read_anything::mojom::LineSpacing::kVeryLoose;
  settings->letter_spacing = read_anything::mojom::LetterSpacing::kVeryWide;
  settings->font = "Roboto";
  settings->font_size = 3.0;
  settings->links_enabled = false;
  settings->images_enabled = true;
  settings->color = read_anything::mojom::Colors::kDefaultValue;
  settings->speech_rate = 1.5;
  std::string language_value = "it";
  settings->voices[language_value] = "Italian voice 3";
  settings->languages_enabled_in_pref.push_back(language_value);
  settings->granularity = read_anything::mojom::HighlightGranularity::kWord;
  auto line_focus_enabled_mode = read_anything::mojom::LineFocus::kLineCursor;
  settings->line_focus = read_anything::mojom::LineFocus::kOff;
  settings->last_non_disabled_line_focus = line_focus_enabled_mode;
  controller().SetLanguageForTesting(language_value);

  controller().OnSettingsRestoredFromPrefs(std::move(settings));

  EXPECT_EQ(1.5, controller().SpeechRate());
  EXPECT_EQ("Italian voice 3", controller().GetStoredVoice());
  EXPECT_THAT(controller().GetLanguagesEnabledInPref(),
              ElementsAre(language_value));
  EXPECT_EQ(
      std::to_underlying(read_anything::mojom::HighlightGranularity::kWord),
      controller().HighlightGranularity());
  EXPECT_EQ(std::to_underlying(line_focus_enabled_mode),
            controller().LastNonDisabledLineFocus());
  EXPECT_FALSE(controller().IsLineFocusOn());
}

TEST_F(ReadAnythingAppControllerTest,
       OnSettingsRestoredFromPrefs_LineFocusEnabled) {
  auto settings = read_anything::mojom::ReadAnythingSettings::New();
  auto line_focus_mode = read_anything::mojom::LineFocus::kLineCursor;
  settings->line_focus = line_focus_mode;
  settings->last_non_disabled_line_focus = line_focus_mode;

  controller().OnSettingsRestoredFromPrefs(std::move(settings));

  EXPECT_EQ(std::to_underlying(line_focus_mode),
            controller().LastNonDisabledLineFocus());
  EXPECT_TRUE(controller().IsLineFocusOn());
}

TEST_F(ReadAnythingAppControllerTest,
       StartLineFocusSession_StartsSessionWithFlag) {
  StartLineFocusSession();
  ASSERT_TRUE(model().line_focus_session_start_time().has_value());
}

TEST_F(ReadAnythingAppControllerTest,
       AddLineFocusScrollDistance_AddsDistanceWithFlag) {
  const int distance = 100;

  AddLineFocusScrollDistance(distance);
  ASSERT_EQ(model().line_focus_scroll_distance(), distance);

  AddLineFocusScrollDistance(distance);
  ASSERT_EQ(model().line_focus_scroll_distance(), distance + distance);
}

TEST_F(ReadAnythingAppControllerTest,
       AddLineFocusMouseDistance_AddsDistanceWithFlag) {
  const int distance = 100;

  AddLineFocusMouseDistance(distance);
  ASSERT_EQ(model().line_focus_mouse_distance(), distance);

  AddLineFocusMouseDistance(distance);
  ASSERT_EQ(model().line_focus_mouse_distance(), distance + distance);
}

TEST_F(ReadAnythingAppControllerTest,
       IncrementLineFocusKeyboardLines_IncrementsWithFlag) {

  IncrementLineFocusKeyboardLines();
  ASSERT_EQ(model().line_focus_keyboard_lines(), 1);

  IncrementLineFocusKeyboardLines();
  ASSERT_EQ(model().line_focus_keyboard_lines(), 2);
}

TEST_F(ReadAnythingAppControllerTest,
       IncrementLineFocusSpeechLines_IncrementsWithFlag) {

  IncrementLineFocusSpeechLines();
  ASSERT_EQ(model().line_focus_speech_lines(), 1);

  IncrementLineFocusSpeechLines();
  ASSERT_EQ(model().line_focus_speech_lines(), 2);
}

TEST_F(ReadAnythingAppControllerTest,
       LogLineFocusSession_DoesNothingIfNeverStarted) {
  base::HistogramTester histogram_tester;
  model().set_line_focus_mouse_distance(1000);
  model().set_line_focus_scroll_distance(348);
  model().set_line_focus_keyboard_lines(25);
  model().set_line_focus_speech_lines(102);

  LogLineFocusSession();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionMouseDistance", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionScrollDistance", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionKeyboardLines", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionSpeechLines", 0);
}

TEST_F(ReadAnythingAppControllerTest, LogLineFocusSession_IncrementsWithFlag) {
  base::HistogramTester histogram_tester;
  StartLineFocusSession();
  const int mouse_distance = 2001;
  const int scroll_distance = 202;
  const int keyboard_lines = 405;
  const int speech_lines = 21;
  model().set_line_focus_mouse_distance(mouse_distance);
  model().set_line_focus_scroll_distance(scroll_distance);
  model().set_line_focus_keyboard_lines(keyboard_lines);
  model().set_line_focus_speech_lines(speech_lines);

  LogLineFocusSession();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.LineFocusSessionMouseDistance",
      mouse_distance, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.LineFocusSessionScrollDistance",
      scroll_distance, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.LineFocusSessionKeyboardLines",
      keyboard_lines, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.LineFocusSessionSpeechLines", speech_lines,
      1);
}

TEST_F(ReadAnythingAppControllerTest, LogLineFocusSession_ResetsSession) {
  StartLineFocusSession();
  const int mouse_distance = 2001;
  const int scroll_distance = 202;
  const int keyboard_lines = 405;
  const int speech_lines = 21;
  model().set_line_focus_mouse_distance(mouse_distance);
  model().set_line_focus_scroll_distance(scroll_distance);
  model().set_line_focus_keyboard_lines(keyboard_lines);
  model().set_line_focus_speech_lines(speech_lines);

  LogLineFocusSession();

  ASSERT_FALSE(model().line_focus_session_start_time().has_value());
  ASSERT_EQ(model().line_focus_mouse_distance(), 0);
  ASSERT_EQ(model().line_focus_scroll_distance(), 0);
  ASSERT_EQ(model().line_focus_keyboard_lines(), 0);
  ASSERT_EQ(model().line_focus_speech_lines(), 0);
}

TEST_F(ReadAnythingAppControllerTest,
       TurningLineFocusOffThenClosingReadingModeLogsOneSession) {
  base::HistogramTester histogram_tester;

  auto line_focus = read_anything::mojom::LineFocus::kLineCursor;
  EXPECT_CALL(page_handler_, OnLineFocusChanged).Times(2);
  controller().OnLineFocusChanged(static_cast<int>(line_focus),
                                  static_cast<int>(line_focus));
  StartLineFocusSession();

  auto line_focus_off = read_anything::mojom::LineFocus::kOff;
  controller().OnLineFocusChanged(static_cast<int>(line_focus_off),
                                  static_cast<int>(line_focus));
  LogLineFocusSession();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 1);

  EXPECT_CALL(page_handler_, AckReadingModeHidden()).Times(1);
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 1);
}

TEST_F(ReadAnythingAppControllerTest, RootIdIsSnapshotRootId) {
  OnAXTreeDistilled(tree_id_, {1});
  EXPECT_EQ(1, controller().RootId());
  OnAXTreeDistilled(tree_id_, {2});
  EXPECT_EQ(1, controller().RootId());
  OnAXTreeDistilled(tree_id_, {3});
  EXPECT_EQ(1, controller().RootId());
  OnAXTreeDistilled(tree_id_, {4});
  EXPECT_EQ(1, controller().RootId());
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlTag) {
  std::string span = "span";
  std::string h1 = "h1";
  std::string ul = "ul";
  ui::AXNodeData span_node;
  span_node.id = 2;
  span_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, span);

  ui::AXNodeData h1_node;
  h1_node.id = 3;
  h1_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, h1);

  ui::AXNodeData ul_node;
  ul_node.id = 4;
  ul_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, ul);

  SendUpdateWithNodes(
      {std::move(span_node), std::move(h1_node), std::move(ul_node)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(span, controller().GetHtmlTag(2));
  EXPECT_EQ(h1, controller().GetHtmlTag(3));
  EXPECT_EQ(ul, controller().GetHtmlTag(4));
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlTag_TextFieldReturnsDiv) {
  std::string span = "span";
  std::string h1 = "h1";
  std::string ul = "ul";
  std::string div = "div";
  ui::AXNodeData span_node;
  span_node.id = 2;
  span_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, span);

  ui::AXNodeData h1_node;
  h1_node.id = 3;
  h1_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, h1);
  h1_node.role = ax::mojom::Role::kTextField;

  ui::AXNodeData ul_node;
  ul_node.id = 4;
  ul_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, ul);
  ul_node.role = ax::mojom::Role::kTextFieldWithComboBox;

  SendUpdateWithNodes(
      {std::move(span_node), std::move(h1_node), std::move(ul_node)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(span, controller().GetHtmlTag(2));
  EXPECT_EQ(div, controller().GetHtmlTag(3));
  EXPECT_EQ(div, controller().GetHtmlTag(4));
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlTag_SvgReturnsDivIfGoogleDocs) {
  std::string svg = "svg";
  std::string div = "div";
  ui::AXTreeUpdate update;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update, id_1);
  ui::AXNodeData node;
  node.id = 2;
  node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, svg);

  ui::AXNodeData root = test::LinkNode(/* id= */ 1, DOCS_URL);
  root.child_ids = {node.id};
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(node)};

  AccessibilityEventReceived({std::move(update)});
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);
  OnAXTreeDistilled(tree_id_, {});
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(controller().IsGoogleDocs());
  EXPECT_EQ(div, controller().GetHtmlTag(2));
}

TEST_F(ReadAnythingAppControllerTest,
       GetHtmlTag_paragraphWithTagGReturnsPIfGoogleDocs) {
  std::string g = "g";
  std::string p = "p";
  ui::AXTreeUpdate update;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update, id_1);
  ui::AXNodeData paragraph_node;
  paragraph_node.id = 2;
  paragraph_node.role = ax::mojom::Role::kParagraph;
  paragraph_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, g);

  ui::AXNodeData svg_node;
  svg_node.id = 3;
  svg_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, g);

  ui::AXNodeData root = test::LinkNode(/* id= */ 1, DOCS_URL);
  root.role = ax::mojom::Role::kParagraph;
  root.child_ids = {paragraph_node.id, svg_node.id};
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(paragraph_node),
                  std::move(svg_node)};
  AccessibilityEventReceived({std::move(update)});
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);
  OnAXTreeDistilled(tree_id_, {});
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(controller().IsGoogleDocs());
  EXPECT_EQ("", controller().GetHtmlTag(1));
  EXPECT_EQ(p, controller().GetHtmlTag(2));
  EXPECT_EQ(g, controller().GetHtmlTag(3));
}

TEST_F(ReadAnythingAppControllerTest,
       GetHtmlTag_DivWithHeadingAndAriaLevelReturnsH) {
  std::string h3 = "h3";
  ui::AXNodeData node1;
  node1.id = 2;

  ui::AXNodeData node2;
  node2.id = 3;
  node2.role = ax::mojom::Role::kHeading;
  node2.AddIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel, 3);

  ui::AXNodeData node3;
  node3.id = 4;
  SendUpdateWithNodes({std::move(node1), std::move(node2), std::move(node3)});
  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(h3, controller().GetHtmlTag(3));
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlTag_PDF) {
  // Send pdf iframe update with html tags to test.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node1;
  node1.id = 2;
  node1.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "h1");
  ui::AXNodeData node2;
  node2.id = 3;
  node2.role = ax::mojom::Role::kHeading;
  node2.AddIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel, 2);

  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {node1.id, node2.id};
  root.role = ax::mojom::Role::kPdfRoot;
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(node1), std::move(node2)};
  AccessibilityEventReceived({std::move(update)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ("span", controller().GetHtmlTag(1));
  EXPECT_EQ("h1", controller().GetHtmlTag(2));
  EXPECT_EQ("h2", controller().GetHtmlTag(3));
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlTag_PDFImage_HeuristicsEnabled) {
  base::test::ScopedFeatureList feature_list(
      features::kPdfAccessibilityHeuristicEnhancements);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData image_node;
  image_node.id = 2;
  image_node.role = ax::mojom::Role::kImage;

  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {image_node.id};
  root.role = ax::mojom::Role::kPdfRoot;
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(image_node)};
  AccessibilityEventReceived({std::move(update)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ("img", controller().GetHtmlTag(2));
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlTag_PDFImage_HeuristicsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPdfAccessibilityHeuristicEnhancements);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData image_node;
  image_node.id = 2;
  image_node.role = ax::mojom::Role::kImage;

  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {image_node.id};
  root.role = ax::mojom::Role::kPdfRoot;
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(image_node)};
  AccessibilityEventReceived({std::move(update)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ("span", controller().GetHtmlTag(2));
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlTag_IncorrectlyFormattedPDF) {
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  // Send pdf update with html tags to test. Two headings next to each
  // other should be spans. A heading that's too long should be turned into a
  // paragraph.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData heading_node1;
  heading_node1.id = 2;
  heading_node1.role = ax::mojom::Role::kHeading;
  heading_node1.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "h1");
  ui::AXNodeData heading_node2;
  heading_node2.id = 3;
  heading_node2.role = ax::mojom::Role::kHeading;
  heading_node2.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "h1");

  ui::AXNodeData link_node;
  link_node.id = 4;
  link_node.role = ax::mojom::Role::kLink;

  ui::AXNodeData aria_node;
  aria_node.id = 5;
  aria_node.role = ax::mojom::Role::kHeading;
  aria_node.html_attributes.emplace_back("aria-level", "1");
  aria_node.SetNameChecked(
      "Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod "
      "tempor incididunt ut labore et dolore magna aliqua.");
  aria_node.SetNameFrom(ax::mojom::NameFrom::kContents);

  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {heading_node1.id, heading_node2.id, link_node.id,
                    aria_node.id};
  root.role = ax::mojom::Role::kPdfRoot;
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(heading_node1),
                  std::move(heading_node2), std::move(link_node),
                  std::move(aria_node)};

  AccessibilityEventReceived({std::move(update)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ("span", controller().GetHtmlTag(2));
  EXPECT_EQ("span", controller().GetHtmlTag(3));
  EXPECT_EQ("a", controller().GetHtmlTag(4));
  EXPECT_EQ("p", controller().GetHtmlTag(5));
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlTag_InaccessiblePDF) {
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  // Send pdf iframe update with html tags to test.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node;
  node.id = 2;
  node.role = ax::mojom::Role::kContentInfo;
  node.SetNameChecked(l10n_util::GetStringUTF8(IDS_PDF_OCR_RESULT_END));
  node.SetNameFrom(ax::mojom::NameFrom::kContents);

  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {node.id};
  root.role = ax::mojom::Role::kPdfRoot;
  update.root_id = 1;
  update.nodes = {std::move(root), std::move(node)};
  AccessibilityEventReceived({std::move(update)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ("br", controller().GetHtmlTag(2));
}

TEST_F(ReadAnythingAppControllerTest, GetAltText) {
  std::string img = "img";
  std::string sample_alt_text = "sample_alt_text";
  ui::AXNodeData img_node;
  img_node.id = 2;
  img_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, img);
  img_node.AddStringAttribute(ax::mojom::StringAttribute::kName,
                              sample_alt_text);

  SendUpdateWithNodes({std::move(img_node)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(img, controller().GetHtmlTag(2));
  EXPECT_EQ(sample_alt_text, controller().GetAltText(2));
}

TEST_F(ReadAnythingAppControllerTest, GetAltText_Unset) {
  std::string img = "img";
  ui::AXNodeData img_node;
  img_node.id = 2;
  img_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, img);

  SendUpdateWithNodes({std::move(img_node)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(img, controller().GetHtmlTag(2));
  EXPECT_EQ("", controller().GetAltText(2));
}

TEST_F(ReadAnythingAppControllerTest, GetTextContent_NoSelection) {
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2, u"Hello");
  ui::AXNodeData node2 = test::ExplicitlyEmptyTextNode(/* id= */ 3);
  ui::AXNodeData node3 = test::TextNode(/* id = */ 4, u" world");

  SendUpdateWithNodes({std::move(node1), std::move(node2), std::move(node3)});
  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(u"Hello world", controller().GetTextContent(1));
  EXPECT_EQ(u"Hello", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
  EXPECT_EQ(u" world", controller().GetTextContent(4));
}

TEST_F(ReadAnythingAppControllerTest, GetTextContent_WithSelection) {
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2, u"Hello");
  ui::AXNodeData node2 = test::TextNode(/* id= */ 3, u" world");
  ui::AXNodeData node3 = test::TextNode(/* id= */ 4, u" friend");
  update.nodes = {std::move(node1), std::move(node2), std::move(node3)};

  // Create selection from node 2-3.
  update.tree_data.sel_anchor_object_id = 2;
  update.tree_data.sel_focus_object_id = 3;
  update.tree_data.sel_anchor_offset = 1;
  update.tree_data.sel_focus_offset = 3;
  update.tree_data.sel_is_backward = false;
  AccessibilityEventReceived({std::move(update)});
  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(u"Hello world friend", controller().GetTextContent(1));
  EXPECT_EQ(u"Hello", controller().GetTextContent(2));
  EXPECT_EQ(u" world", controller().GetTextContent(3));
  EXPECT_EQ(u" friend", controller().GetTextContent(4));
}

TEST_F(ReadAnythingAppControllerTest,
       GetTextContent_IgoreStaticTextIfGoogleDocs) {
  ui::AXTreeUpdate update;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update, id_1);
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2, u"Hello");
  ui::AXNodeData node2 = test::ExplicitlyEmptyTextNode(/* id= */ 3);

  ui::AXNodeData root = test::LinkNode(/* id= */ 1, DOCS_URL);
  root.child_ids = {node1.id, node2.id};
  root.role = ax::mojom::Role::kParagraph;
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(node1), std::move(node2)};

  AccessibilityEventReceived({std::move(update)});
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);
  OnAXTreeDistilled(tree_id_, {});
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(controller().IsGoogleDocs());
  EXPECT_EQ(u"", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
}

// Verifies that when Google Docs is opened, the controller falls back from
// Readability to Screen2x distillation and does not recompute display nodes
// during draw.
TEST_F(ReadAnythingAppControllerTest,
       Draw_DoNotRecomputeDisplayNodesForDocs_Screen2xFallback) {
  ui::AXTreeUpdate update;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update, id_1);
  ui::AXNodeData node;
  node.id = 2;

  ui::AXNodeData root = test::LinkNode(/* id= */ 1, DOCS_URL);
  root.child_ids = {node.id};
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(node)};

  EXPECT_CALL(*distiller_, Distill).Times(1);
  ui::AXEvent load_complete(0, ax::mojom::Event::kLoadComplete);
  AccessibilityEventReceived({std::move(update)}, {std::move(load_complete)});

  // Populate display_node_ids_ for tree_id_.
  model().Reset({3});
  model().ComputeDisplayNodeIdsForDistilledTree();

  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(controller().IsGoogleDocs());
  EXPECT_TRUE(model().display_node_ids().contains(1));
  EXPECT_FALSE(model().display_node_ids().contains(2));
  EXPECT_TRUE(model().display_node_ids().contains(3));
  Mock::VerifyAndClearExpectations(distiller_);

  ui::AXNodeData node1;
  node1.id = 4;

  // This update changes the structure of the tree. When the controller receives
  // it in AccessibilityEventReceived, it will re-distill the tree.
  ui::AXTreeUpdate update2;
  test::SetUpdateTreeID(&update2, id_1);
  update2.nodes = {std::move(node1)};
  AccessibilityEventReceived({std::move(update2)});

  model().Reset({3, 4});
  controller().Draw(/* recompute_display_nodes= */ true);
  EXPECT_FALSE(model().display_node_ids().contains(1));
  EXPECT_FALSE(model().display_node_ids().contains(2));
  EXPECT_FALSE(model().display_node_ids().contains(3));
  EXPECT_FALSE(model().display_node_ids().contains(4));
}

TEST_F(ReadAnythingAppControllerTest,
       GetTextContent_UseNameAttributeTextIfGoogleDocs) {
  std::u16string text_content = u"Hello";
  std::u16string more_text_content = u"world";
  ui::AXTreeUpdate update;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update, id_1);
  ui::AXNodeData node1;
  node1.id = 2;
  node1.AddStringAttribute(ax::mojom::StringAttribute::kName, "Hello");

  ui::AXNodeData node2;
  node2.id = 3;
  node2.AddStringAttribute(ax::mojom::StringAttribute::kName, "world");
  ui::AXNodeData root = test::LinkNode(/* id= */ 1, DOCS_URL);
  root.child_ids = {node1.id, node2.id};
  root.role = ax::mojom::Role::kParagraph;
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(node1), std::move(node2)};

  AccessibilityEventReceived({std::move(update)});
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);
  OnAXTreeDistilled(tree_id_, {});
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(controller().IsGoogleDocs());
  EXPECT_EQ(u"Hello world ", controller().GetTextContent(1));
  EXPECT_EQ(text_content + u" ", controller().GetTextContent(2));
  EXPECT_EQ(more_text_content + u" ", controller().GetTextContent(3));
}

TEST_F(ReadAnythingAppControllerTest,
       GetTextContent_DoNotUseNameAttributeTextIfNotGoogleDocs) {
  std::string text_content = "Hello";
  std::string more_text_content = "world";
  ui::AXTreeUpdate update;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update, id_1);
  ui::AXNodeData node1;
  node1.id = 2;
  node1.AddStringAttribute(ax::mojom::StringAttribute::kName, text_content);

  ui::AXNodeData node2;
  node2.id = 3;
  node2.AddStringAttribute(ax::mojom::StringAttribute::kName,
                           more_text_content);

  ui::AXNodeData root = test::LinkNode(/* id= */ 1, "https://www.google.com");
  root.child_ids = {node1.id, node2.id};
  root.role = ax::mojom::Role::kParagraph;
  update.root_id = root.id;
  update.nodes = {std::move(root), std::move(node1), std::move(node2)};

  AccessibilityEventReceived({std::move(update)});
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);
  OnAXTreeDistilled(tree_id_, {});
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_FALSE(controller().IsGoogleDocs());
  EXPECT_EQ(u"", controller().GetTextContent(1));
  EXPECT_EQ(u"", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
}

TEST_F(ReadAnythingAppControllerTest, GetDisplayNameForLocale) {
  EXPECT_EQ(controller().GetDisplayNameForLocale("en-US", "en"),
            u"English (United States)");
  EXPECT_EQ(controller().GetDisplayNameForLocale("en-US", "es"),
            u"Inglés (Estados Unidos)");
  EXPECT_EQ(controller().GetDisplayNameForLocale("en-US", "en-US"),
            u"English (United States)");
  EXPECT_EQ(controller().GetDisplayNameForLocale("en-UK", "en"),
            u"English (United Kingdom)");
  EXPECT_EQ(controller().GetDisplayNameForLocale("en-UK", "foo5"), u"");
  EXPECT_EQ(controller().GetDisplayNameForLocale("foo", "en"), u"");
}

TEST_F(ReadAnythingAppControllerTest, GetUrl) {
  std::string http_url = "http://www.google.com";
  std::string https_url = "https://www.google.com";
  std::string invalid_url = "cats";
  std::string missing_url = "";
  std::string js = "javascript:alert(origin)";

  ui::AXNodeData node1 = test::LinkNode(/* id= */ 2, http_url);
  ui::AXNodeData node2 = test::LinkNode(/*id= */ 3, https_url);
  ui::AXNodeData node3 = test::LinkNode(/* id= */ 4, invalid_url);
  ui::AXNodeData node4 = test::LinkNode(/* id= */ 5, missing_url);
  ui::AXNodeData node5 = test::LinkNode(/* id= */ 6, js);

  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {node1.id, node2.id, node3.id, node4.id, node5.id};
  SendUpdateWithNodes({std::move(root), std::move(node1), std::move(node2),
                       std::move(node3), std::move(node4), std::move(node5)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(http_url, controller().GetUrl(2));
  EXPECT_EQ(https_url, controller().GetUrl(3));
  EXPECT_EQ("", controller().GetUrl(4));
  EXPECT_EQ("", controller().GetUrl(5));
  EXPECT_EQ("", controller().GetUrl(6));
}

TEST_F(ReadAnythingAppControllerTest, GetDocumentUrl) {
  std::string document_url = "https://www.google.com";
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.AddStringAttribute(ax::mojom::StringAttribute::kUrl, document_url);

  SendUpdateWithNodes({std::move(root)});
  OnAXTreeDistilled(tree_id_, {});

  EXPECT_EQ(document_url, controller().GetDocumentUrl());
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlId) {
  ui::AXNodeData node1;
  node1.id = 2;
  node1.AddStringAttribute(ax::mojom::StringAttribute::kHtmlId, "footnote-1");

  ui::AXNodeData node2;
  node2.id = 3;

  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {node1.id, node2.id};
  SendUpdateWithNodes({std::move(root), std::move(node1), std::move(node2)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ("footnote-1", controller().GetHtmlId(2));
  EXPECT_EQ("", controller().GetHtmlId(3));
  EXPECT_EQ("", controller().GetHtmlId(4));
}

TEST_F(ReadAnythingAppControllerTest, GetDocumentUrl_ContainsTreeSafetyCheck) {
  ui::AXTreeID unknown_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(unknown_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  EXPECT_EQ("", controller().GetDocumentUrl());
}

TEST_F(ReadAnythingAppControllerTest, GetHtmlId_ContainsTreeSafetyCheck) {
  ui::AXTreeID unknown_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(unknown_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  EXPECT_EQ("", controller().GetHtmlId(2));
}

TEST_F(ReadAnythingAppControllerTest, ShouldBold) {
  ui::AXNodeData overline_node;
  overline_node.id = 2;
  overline_node.AddTextStyle(ax::mojom::TextStyle::kOverline);

  ui::AXNodeData underline_node;
  underline_node.id = 3;
  underline_node.AddTextStyle(ax::mojom::TextStyle::kUnderline);

  ui::AXNodeData italic_node;
  italic_node.id = 4;
  italic_node.AddTextStyle(ax::mojom::TextStyle::kItalic);
  SendUpdateWithNodes({std::move(overline_node), std::move(underline_node),
                       std::move(italic_node)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(false, controller().ShouldBold(2));
  EXPECT_EQ(true, controller().ShouldBold(3));
  EXPECT_EQ(true, controller().ShouldBold(4));
}

TEST_F(ReadAnythingAppControllerTest, ShouldBold_PDFFontWeight) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPdfAccessibilityHeuristicEnhancements);
  model().SetIsPdf(true);

  ui::AXNodeData semibold_node;
  semibold_node.id = 3;
  semibold_node.AddFloatAttribute(ax::mojom::FloatAttribute::kFontWeight, 600);

  SendUpdateWithNodes({std::move(semibold_node)});
  OnAXTreeDistilled(tree_id_, {});

  EXPECT_TRUE(controller().ShouldBold(3));
}

TEST_F(ReadAnythingAppControllerTest, IsOverline) {
  ui::AXNodeData overline_node;
  overline_node.id = 2;
  overline_node.AddTextStyle(ax::mojom::TextStyle::kOverline);

  ui::AXNodeData underline_node;
  underline_node.id = 3;
  underline_node.AddTextStyle(ax::mojom::TextStyle::kUnderline);
  SendUpdateWithNodes({std::move(overline_node), std::move(underline_node)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(true, controller().IsOverline(2));
  EXPECT_EQ(false, controller().IsOverline(3));
}

TEST_F(ReadAnythingAppControllerTest, IsSuperscriptAndIsSubscript_Pdf) {
  base::test::ScopedFeatureList feature_list(
      features::kPdfAccessibilityHeuristicEnhancements);
  model().SetIsPdf(true);

  ui::AXNodeData sup_node;
  sup_node.id = 2;
  sup_node.SetTextPosition(ax::mojom::TextPosition::kSuperscript);

  ui::AXNodeData sub_node;
  sub_node.id = 3;
  sub_node.SetTextPosition(ax::mojom::TextPosition::kSubscript);

  ui::AXNodeData normal_node;
  normal_node.id = 4;

  SendUpdateWithNodes(
      {std::move(sup_node), std::move(sub_node), std::move(normal_node)});
  OnAXTreeDistilled(tree_id_, {});

  EXPECT_TRUE(controller().IsSuperscript(2));
  EXPECT_FALSE(controller().IsSuperscript(3));
  EXPECT_FALSE(controller().IsSuperscript(4));

  EXPECT_FALSE(controller().IsSubscript(2));
  EXPECT_TRUE(controller().IsSubscript(3));
  EXPECT_FALSE(controller().IsSubscript(4));
}

TEST_F(ReadAnythingAppControllerTest, IsSuperscriptAndIsSubscript_NotPdf) {
  base::test::ScopedFeatureList feature_list(
      features::kPdfAccessibilityHeuristicEnhancements);
  model().SetIsPdf(false);

  ui::AXNodeData sup_node;
  sup_node.id = 2;
  sup_node.SetTextPosition(ax::mojom::TextPosition::kSuperscript);

  ui::AXNodeData sub_node;
  sub_node.id = 3;
  sub_node.SetTextPosition(ax::mojom::TextPosition::kSubscript);

  SendUpdateWithNodes({std::move(sup_node), std::move(sub_node)});
  OnAXTreeDistilled(tree_id_, {});

  EXPECT_FALSE(controller().IsSuperscript(2));
  EXPECT_FALSE(controller().IsSubscript(3));
}

TEST_F(ReadAnythingAppControllerTest,
       IsSuperscriptAndIsSubscript_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPdfAccessibilityHeuristicEnhancements);
  model().SetIsPdf(true);

  ui::AXNodeData sup_node;
  sup_node.id = 2;
  sup_node.SetTextPosition(ax::mojom::TextPosition::kSuperscript);

  ui::AXNodeData sub_node;
  sub_node.id = 3;
  sub_node.SetTextPosition(ax::mojom::TextPosition::kSubscript);

  SendUpdateWithNodes({std::move(sup_node), std::move(sub_node)});
  OnAXTreeDistilled(tree_id_, {});

  EXPECT_FALSE(controller().IsSuperscript(2));
  EXPECT_FALSE(controller().IsSubscript(3));
}

TEST_F(ReadAnythingAppControllerTest, GetTextDirection) {
  ui::AXNodeData node1;
  node1.id = 2;
  node1.AddIntAttribute(
      ax::mojom::IntAttribute::kTextDirection,
      static_cast<int32_t>(ax::mojom::WritingDirection::kLtr));

  ui::AXNodeData node2;
  node2.id = 3;
  node2.AddIntAttribute(
      ax::mojom::IntAttribute::kTextDirection,
      static_cast<int32_t>(ax::mojom::WritingDirection::kRtl));

  ui::AXNodeData node3;
  node3.id = 4;
  node3.AddIntAttribute(
      ax::mojom::IntAttribute::kTextDirection,
      static_cast<int32_t>(ax::mojom::WritingDirection::kTtb));

  ui::AXNodeData node4;
  node4.id = 5;
  node4.AddIntAttribute(
      ax::mojom::IntAttribute::kTextDirection,
      static_cast<int32_t>(ax::mojom::WritingDirection::kBtt));

  ui::AXNodeData node5;
  node5.id = 6;

  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {node1.id, node2.id, node3.id, node4.id, node5.id};
  SendUpdateWithNodes({std::move(root), std::move(node1), std::move(node2),
                       std::move(node3), std::move(node4), std::move(node5)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ("ltr", controller().GetTextDirection(2));
  EXPECT_EQ("rtl", controller().GetTextDirection(3));
  EXPECT_EQ("auto", controller().GetTextDirection(4));
  EXPECT_EQ("auto", controller().GetTextDirection(5));
  EXPECT_EQ("", controller().GetTextDirection(6));
}

TEST_F(ReadAnythingAppControllerTest, GetLanguage) {
  ui::AXNodeData node1;
  node1.id = 2;
  node1.AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "en");

  ui::AXNodeData node2;
  node2.id = 3;
  node2.AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "es");

  ui::AXNodeData node3;
  node3.id = 4;

  ui::AXNodeData root;
  root.id = 1;
  root.AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "zh");
  root.child_ids = {node1.id, node2.id, node3.id};
  SendUpdateWithNodes(
      {std::move(root), std::move(node1), std::move(node2), std::move(node3)});

  ProcessDisplayNodes({2, 3, 4});
  EXPECT_EQ("en", controller().GetLanguage(2));
  EXPECT_EQ("es", controller().GetLanguage(3));
  EXPECT_EQ("zh", controller().GetLanguage(4));
}

TEST_F(ReadAnythingAppControllerTest, IsLeafNode) {
  ui::AXNodeData node1;
  node1.id = 2;

  ui::AXNodeData node2;
  node2.id = 3;

  ui::AXNodeData node3;
  node3.id = 4;

  ui::AXNodeData parent;
  parent.id = 1;
  parent.child_ids = {node1.id, node2.id, node3.id};
  SendUpdateWithNodes({std::move(parent), std::move(node1), std::move(node2),
                       std::move(node3)});

  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(false, controller().IsLeafNode(1));
  EXPECT_EQ(true, controller().IsLeafNode(2));
  EXPECT_EQ(true, controller().IsLeafNode(3));
  EXPECT_EQ(true, controller().IsLeafNode(4));
}

TEST_F(ReadAnythingAppControllerTest,
       DisplayNodeIdsContains_NoSelectionOrContentNodes) {
  OnAXTreeDistilled(tree_id_, {});
  EXPECT_FALSE(model().display_node_ids().contains(1));
  EXPECT_FALSE(model().display_node_ids().contains(2));
  EXPECT_FALSE(model().display_node_ids().contains(3));
  EXPECT_FALSE(model().display_node_ids().contains(4));
}

TEST_F(ReadAnythingAppControllerTest, DoesNotCrashIfContentNodeNotFoundInTree) {
  OnAXTreeDistilled(tree_id_, {6});
}

TEST_F(ReadAnythingAppControllerTest, AccessibilityEventReceived) {
  // Tree starts off with no text content.
  EXPECT_EQ(u"", controller().GetTextContent(1));
  EXPECT_EQ(u"", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
  EXPECT_EQ(u"", controller().GetTextContent(4));

  // Send a new update which settings the text content of node 2.
  ui::AXNodeData node = test::TextNode(/* id= */ 2, u"Hello world");
  SendUpdateWithNodes({std::move(node)});

  EXPECT_EQ(u"Hello world", controller().GetTextContent(1));
  EXPECT_EQ(u"Hello world", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
  EXPECT_EQ(u"", controller().GetTextContent(4));

  // Send three updates which should be merged.
  SendBatchUpdates();
  EXPECT_EQ(u"Node 2Node 3Node 4", controller().GetTextContent(1));
  EXPECT_EQ(u"Node 2", controller().GetTextContent(2));
  EXPECT_EQ(u"Node 3", controller().GetTextContent(3));
  EXPECT_EQ(u"Node 4", controller().GetTextContent(4));

  // Clear node 1.
  ui::AXTreeUpdate clear_update;
  test::SetUpdateTreeID(&clear_update, tree_id_);
  clear_update.root_id = 1;
  clear_update.node_id_to_clear = 1;
  ui::AXNodeData clear_node;
  clear_node.id = 1;
  clear_update.nodes = {std::move(clear_node)};
  AccessibilityEventReceived({std::move(clear_update)});
  EXPECT_EQ(u"", controller().GetTextContent(1));
}

TEST_F(ReadAnythingAppControllerTest,
       AccessibilityEventReceivedWhileDistilling) {
  // Tree starts off with no text content.
  EXPECT_EQ(u"", controller().GetTextContent(1));
  EXPECT_EQ(u"", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
  EXPECT_EQ(u"", controller().GetTextContent(4));

  // Send a new update which settings the text content of node 2.
  ui::AXNodeData start_node = test::TextNode(/* id= */ 2, u"Hello world");
  SendUpdateWithNodes({std::move(start_node)});

  EXPECT_EQ(u"Hello world", controller().GetTextContent(1));
  EXPECT_EQ(u"Hello world", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
  EXPECT_EQ(u"", controller().GetTextContent(4));

  // Send three updates while distilling.
  model().set_screen2x_distiller_running(true);
  SendBatchUpdates();

  // The updates shouldn't be applied yet.
  EXPECT_EQ(u"Hello world", controller().GetTextContent(1));
  EXPECT_EQ(u"Hello world", controller().GetTextContent(2));

  // Send another update after distillation finishes but before
  // OnAXTreeDistilled would unserialize the pending updates. Since a11y events
  // happen asynchronously, they can come between the time distillation finishes
  // and pending updates are unserialized.
  model().set_screen2x_distiller_running(false);
  ui::AXNodeData final_node = test::TextNode(/* id= */ 2, u"Final update");
  SendUpdateWithNodes({std::move(final_node)});

  EXPECT_EQ(u"Final updateNode 3Node 4", controller().GetTextContent(1));
  EXPECT_EQ(u"Final update", controller().GetTextContent(2));
  EXPECT_EQ(u"Node 3", controller().GetTextContent(3));
  EXPECT_EQ(u"Node 4", controller().GetTextContent(4));
}

TEST_F(ReadAnythingAppControllerTest, AccessibilityEventReceivedWhileSpeaking) {
  // Tree starts off with no text content.
  EXPECT_EQ(u"", controller().GetTextContent(1));
  EXPECT_EQ(u"", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
  EXPECT_EQ(u"", controller().GetTextContent(4));

  // Send a new update which settings the text content of node 2.
  ui::AXNodeData start_node = test::TextNode(/* id= */ 2, u"Hello world");
  SendUpdateWithNodes({std::move(start_node)});

  EXPECT_EQ(u"Hello world", controller().GetTextContent(1));
  EXPECT_EQ(u"Hello world", controller().GetTextContent(2));
  EXPECT_EQ(u"", controller().GetTextContent(3));
  EXPECT_EQ(u"", controller().GetTextContent(4));

  // Send three updates while playing.
  controller().OnIsSpeechActiveChanged(/* is_speech_active= */ true);
  SendBatchUpdates();

  // The updates shouldn't be applied yet.
  EXPECT_EQ(u"Hello world", controller().GetTextContent(1));
  EXPECT_EQ(u"Hello world", controller().GetTextContent(2));

  // Send another update after distillation finishes but before
  // OnAXTreeDistilled would unserialize the pending updates. Since a11y events
  // happen asynchronously, they can come between the time distillation finishes
  // and pending updates are unserialized.
  controller().OnIsSpeechActiveChanged(/* is_speech_active= */ false);
  ui::AXNodeData final_node = test::TextNode(/* id= */ 2, u"Final update");
  SendUpdateWithNodes({std::move(final_node)});

  EXPECT_EQ(u"Final updateNode 3Node 4", controller().GetTextContent(1));
  EXPECT_EQ(u"Final update", controller().GetTextContent(2));
  EXPECT_EQ(u"Node 3", controller().GetTextContent(3));
  EXPECT_EQ(u"Node 4", controller().GetTextContent(4));
}

TEST_F(ReadAnythingAppControllerTest, OnActiveAXTreeIDChanged) {
  // Create three AXTreeUpdates with three different tree IDs.
  std::vector<ui::AXTreeID> tree_ids = {ui::AXTreeID::CreateNewAXTreeID(),
                                        ui::AXTreeID::CreateNewAXTreeID(),
                                        tree_id_};
  std::vector<ui::AXTreeUpdate> updates;
  for (int i = 0; i < 3; i++) {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_ids[i]);
    ui::AXNodeData node =
        test::TextNode(/* id= */ 1, u"Tree " + base::NumberToString16(i));
    update.root_id = node.id;
    update.nodes = {std::move(node)};
    updates.push_back(std::move(update));
  }
  // Add the three updates separately since they have different tree IDs.
  // Check that changing the active tree ID changes the active tree which is
  // used when using a v8 getter.
  for (int i = 0; i < 3; i++) {
    AccessibilityEventReceived({std::move(updates[i])});
    OnAXTreeDistilled(tree_id_, {1});
    ExpectDistill(1);
    controller().OnActiveAXTreeIDChanged(tree_ids[i], ukm::kInvalidSourceId,
                                         false);
    EXPECT_EQ(u"Tree " + base::NumberToString16(i),
              controller().GetTextContent(1));
    Mock::VerifyAndClearExpectations(distiller_);
  }

  // Changing the active tree ID to the same ID does nothing.
  ExpectDistill(0);
  controller().OnActiveAXTreeIDChanged(tree_ids[2], ukm::kInvalidSourceId,
                                       false);
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest, OnActiveAXTreeIDChanged_Pdf) {
  ui::AXTreeID pdf_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeID web_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  // Changing to a PDF tree updates IsPdf() to true and distillation method to
  // Screen2x.
  controller().OnActiveAXTreeIDChanged(pdf_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  EXPECT_TRUE(controller().IsPdf());
  EXPECT_TRUE(model().IsPdf());
  EXPECT_EQ(read_anything::mojom::DistillationMethod::kScreen2x,
            model().next_distillation_method());

  // Changing to a non-PDF tree updates IsPdf() to false.
  controller().OnActiveAXTreeIDChanged(web_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  EXPECT_FALSE(controller().IsPdf());
  EXPECT_FALSE(model().IsPdf());

  // Changing back to the PDF tree restores IsPdf() to true.
  controller().OnActiveAXTreeIDChanged(pdf_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  EXPECT_TRUE(controller().IsPdf());
  EXPECT_TRUE(model().IsPdf());
}

TEST_F(ReadAnythingAppControllerTest, IsGoogleDocs) {
  ui::AXTreeUpdate update;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update, id_1);
  update.root_id = 1;

  ui::AXNodeData node = test::LinkNode(/*id = */ 1, "www.google.com");
  update.nodes = {std::move(node)};
  AccessibilityEventReceived({std::move(update)});
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(id_1)->is_url_information_set);
  OnAXTreeDistilled(tree_id_, {1});

  EXPECT_CALL(*distiller_, Distill).Times(0);
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  EXPECT_FALSE(controller().IsGoogleDocs());
  Mock::VerifyAndClearExpectations(distiller_);

  ui::AXTreeUpdate update_1;
  test::SetUpdateTreeID(&update_1, tree_id_);
  ui::AXNodeData root = test::LinkNode(/*id = */ 1, DOCS_URL);
  update_1.root_id = root.id;
  update_1.nodes = {std::move(root)};
  AccessibilityEventReceived({std::move(update_1)});
  EXPECT_TRUE(
      model().tree_infos_for_testing().at(tree_id_)->is_url_information_set);
  OnAXTreeDistilled(tree_id_, {1});

  EXPECT_CALL(*distiller_, Distill).Times(1);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId, false);
  EXPECT_TRUE(controller().IsGoogleDocs());
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest, HasActiveTree) {
  EXPECT_TRUE(controller().HasActiveTree());

  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  EXPECT_FALSE(controller().HasActiveTree());

  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  EXPECT_TRUE(controller().HasActiveTree());
}

TEST_F(ReadAnythingAppControllerTest, DoesNotCrashIfActiveAXTreeIDUnknown) {
  ExpectDistill(0);
  ui::AXTreeID tree_id = ui::AXTreeIDUnknown();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  controller().OnAXTreeDestroyed(tree_id);
  OnAXTreeDistilled(tree_id_, {1});
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest, DoesNotCrashIfActiveAXTreeIDNotInTrees) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  controller().OnAXTreeDestroyed(tree_id);
}

TEST_F(ReadAnythingAppControllerTest, AddAndRemoveTrees) {
  // Create two new trees with new tree IDs.
  std::vector<ui::AXTreeID> tree_ids = {ui::AXTreeID::CreateNewAXTreeID(),
                                        ui::AXTreeID::CreateNewAXTreeID()};
  std::vector<ui::AXTreeUpdate> updates;
  for (int i = 0; i < 2; i++) {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_ids[i]);
    ui::AXNodeData node;
    node.id = 1;
    update.root_id = node.id;
    update.nodes = {std::move(node)};
    updates.push_back(std::move(update));
  }

  // Start with 1 tree (the tree created in SetUp).
  ASSERT_TRUE(model().ContainsTree(tree_id_));

  // Add the two trees.
  AccessibilityEventReceived({std::move(updates[0])});
  ASSERT_TRUE(model().ContainsTree(tree_id_));
  ASSERT_TRUE(model().ContainsTree(tree_ids[0]));
  AccessibilityEventReceived({std::move(updates[1])});
  ASSERT_TRUE(model().ContainsTree(tree_id_));
  ASSERT_TRUE(model().ContainsTree(tree_ids[0]));
  ASSERT_TRUE(model().ContainsTree(tree_ids[1]));

  // Remove all of the trees.
  controller().OnAXTreeDestroyed(tree_id_);
  ASSERT_FALSE(model().ContainsTree(tree_id_));
  ASSERT_TRUE(model().ContainsTree(tree_ids[0]));
  ASSERT_TRUE(model().ContainsTree(tree_ids[1]));
  controller().OnAXTreeDestroyed(tree_ids[0]);
  ASSERT_FALSE(model().ContainsTree(tree_ids[0]));
  ASSERT_TRUE(model().ContainsTree(tree_ids[1]));
  controller().OnAXTreeDestroyed(tree_ids[1]);
  ASSERT_FALSE(model().ContainsTree(tree_ids[1]));
}

TEST_F(ReadAnythingAppControllerTest,
       AccessiblityEvent_DuringSpeech_DoesNothing) {
  ui::AXTreeUpdate initial_update;
  test::SetUpdateTreeID(&initial_update, tree_id_);
  static constexpr int kInitialId = 2;
  ui::AXNodeData initial_node = test::GenericContainerNode(kInitialId);
  initial_update.nodes = {std::move(initial_node)};
  AccessibilityEventReceived({std::move(initial_update)});
  model().Reset({kInitialId});

  EXPECT_FALSE(model().requires_distillation());
  EXPECT_FALSE(model().redraw_required());

  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  static constexpr int kExpandedId = 4;
  ui::AXNodeData updated_node = test::GenericContainerNode(kExpandedId);
  updated_node.AddState(ax::mojom::State::kExpanded);
  update.nodes = {std::move(updated_node)};
  AccessibilityEventReceived({std::move(update)});
}

TEST_F(ReadAnythingAppControllerTest, OnAXTreeDestroyed_EraseTreeCalled) {
  std::vector<int> child_ids = SendSimpleUpdateAndGetChildIds();
  std::vector<ui::AXTreeUpdate> updates =
      test::CreateSimpleUpdateList(child_ids, tree_id_);

  // Send update 0.
  ExpectDistill(0);
  AccessibilityEventReceived({std::move(updates[0])});
  EXPECT_EQ(u"2345", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Send update 1.
  ExpectDistill(0);
  AccessibilityEventReceived({std::move(updates[1])});
  EXPECT_EQ(u"23456", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Destroy the tree.
  ASSERT_TRUE(model().ContainsTree(tree_id_));
  controller().OnAXTreeDestroyed(tree_id_);
  ASSERT_FALSE(model().ContainsTree(tree_id_));
}

TEST_F(ReadAnythingAppControllerTest,
       OnAXTreeDistilledCalledWithInactiveTreeId) {
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, false);
  // Should not crash.
  OnAXTreeDistilled(tree_id_, {});
}

TEST_F(ReadAnythingAppControllerTest,
       OnAXTreeDistilledCalledWithDestroyedTreeId) {
  controller().OnAXTreeDestroyed(tree_id_);
  // Should not crash.
  OnAXTreeDistilled(tree_id_, {});
}

TEST_F(ReadAnythingAppControllerTest,
       OnAXTreeDistilledCalledWithUnknownActiveTreeId) {
  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, false);
  // Should not crash.
  OnAXTreeDistilled(tree_id_, {});
}

TEST_F(ReadAnythingAppControllerTest,
       OnAXTreeDistilledCalledWithUnknownTreeId) {
  // Should not crash.
  controller().OnAXTreeDistilled(ui::AXTreeIDUnknown(), {});
}

TEST_F(ReadAnythingAppControllerTest,
       ChangeActiveTreeWithPendingUpdates_UnknownID) {
  // Create a couple of updates which add additional nodes to the tree.
  std::vector<int> child_ids = {2, 3, 4};
  std::vector<ui::AXTreeUpdate> updates =
      test::CreateSimpleUpdateList(child_ids, tree_id_);

  // Create an update which has no tree id.
  ui::AXTreeUpdate update;
  ui::AXNodeData generic_container_node = test::GenericContainerNode(/*id =*/1);
  update.nodes = {std::move(generic_container_node)};
  updates.push_back(std::move(update));

  // Add the updates.
  ExpectDistill(0);
  AccessibilityEventReceived({std::move(updates[0])});
  updates.erase(updates.begin());
  controller().AccessibilityEventReceived(tree_id_, std::move(updates), {});
  Mock::VerifyAndClearExpectations(distiller_);

  // Switch to a new active tree. Should not crash.
  ExpectDistill(0);
  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, false);
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest, OnLinkClicked) {
  ui::AXNodeID ax_node_id = 2;
  EXPECT_CALL(page_handler_, OnLinkClicked(tree_id_, ax_node_id)).Times(1);
  controller().OnLinkClicked(ax_node_id);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest, RequestImageData) {
  ui::AXNodeID ax_node_id = 2;
  EXPECT_CALL(page_handler_, OnImageDataRequested(tree_id_, ax_node_id))
      .Times(1);

  controller().RequestImageData(ax_node_id);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest, OnSelectionChange) {
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2);
  ui::AXNodeData node2 = test::TextNode(/* id= */ 3);
  ui::AXNodeData node3 = test::TextNode(/* id= */ 4);

  SendUpdateWithNodes({std::move(node1), std::move(node2), std::move(node3)});
  ui::AXNodeID anchor_node_id = 2;
  int anchor_offset = 0;
  ui::AXNodeID focus_node_id = 3;
  int focus_offset = 1;
  EXPECT_CALL(page_handler_,
              OnSelectionChange(tree_id_, anchor_node_id, anchor_offset,
                                focus_node_id, focus_offset, testing::_))
      .Times(1);
  controller().OnSelectionChange(anchor_node_id, anchor_offset, focus_node_id,
                                 focus_offset);
  ASSERT_EQ(1, model().unprocessed_selections_from_reading_mode());
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_AppliedKeepsCounterUntilPostProcess) {
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});

  EXPECT_CALL(page_handler_, OnSelectionChange).Times(1);
  controller().OnSelectionChange(2, 0, 3, 1);
  FlushPageHandlerReplies();
  EXPECT_EQ(1, model().unprocessed_selections_from_reading_mode());

  // The main page reports the applied selection.
  SetMainPageSelection(2, 0, 3, 1);
  EXPECT_EQ(0, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest, OnSelectionChange_RejectedResetsCounter) {
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});

  EXPECT_CALL(page_handler_, OnSelectionChange)
      .WillOnce(base::test::RunOnceCallback<5>(false));
  controller().OnSelectionChange(2, 0, 3, 1);
  EXPECT_EQ(1, model().unprocessed_selections_from_reading_mode());
  FlushPageHandlerReplies();
  EXPECT_EQ(0, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_RejectedAfterUserSelectionKeepsCounterAtZero) {
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});

  EXPECT_CALL(page_handler_, OnSelectionChange)
      .WillOnce(base::test::RunOnceCallback<5>(false));
  controller().OnSelectionChange(2, 0, 3, 1);

  // A user selection on the main page resets the counter before the reply.
  SetMainPageSelection(2, 0, 3, 2, ax::mojom::EventFrom::kUser);
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());

  FlushPageHandlerReplies();
  EXPECT_EQ(0, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest, OnCollapseSelection) {
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2);
  ui::AXNodeData node2 = test::TextNode(/* id= */ 3);
  ui::AXNodeData node3 = test::TextNode(/* id= */ 4);

  SendUpdateWithNodes({std::move(node1), std::move(node2), std::move(node3)});
  SetMainPageSelection(2, 0, 3, 1);
  EXPECT_CALL(page_handler_, OnCollapseSelection).Times(1);
  controller().OnCollapseSelection();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest,
       OnCollapseSelection_IncrementsModelCounter) {
  SetMainPageSelection(2, 0, 3, 1);
  ASSERT_EQ(model().unprocessed_selections_from_reading_mode(), 0);

  EXPECT_CALL(page_handler_, OnCollapseSelection).Times(1);
  controller().OnCollapseSelection();

  EXPECT_EQ(model().unprocessed_selections_from_reading_mode(), 1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnCollapseSelection_PdfWithoutSelection_DoesNotUpdateSelection) {
  model().SetIsPdf(true);
  ASSERT_FALSE(model().has_selection());
  ASSERT_EQ(model().unprocessed_selections_from_reading_mode(), 0);

  EXPECT_CALL(page_handler_, OnSelectionChange).Times(0);
  EXPECT_CALL(page_handler_, OnCollapseSelection).Times(0);
  controller().OnCollapseSelection();

  EXPECT_EQ(model().unprocessed_selections_from_reading_mode(), 0);
}

TEST_F(ReadAnythingAppControllerTest,
       OnCollapseSelection_AppliesWhenReadingModeSelectionPending) {
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});
  ASSERT_FALSE(model().has_selection());
  EXPECT_CALL(page_handler_, OnSelectionChange).Times(1);
  controller().OnSelectionChange(2, 0, 3, 1);
  ASSERT_EQ(1, model().unprocessed_selections_from_reading_mode());

  EXPECT_CALL(page_handler_, OnCollapseSelection).Times(1);
  controller().OnCollapseSelection();

  EXPECT_EQ(2, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest,
       OnCollapseSelection_NoOpWhenReadabilityMappingInProgress) {
  SetMainPageSelection(2, 0, 3, 1);
  model().set_is_readability_mapping_in_progress(true);

  EXPECT_CALL(page_handler_, OnCollapseSelection).Times(0);
  controller().OnCollapseSelection();

  EXPECT_EQ(0, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest,
       OnCollapseSelection_RejectedResetsCounter) {
  SetMainPageSelection(2, 0, 3, 1);

  EXPECT_CALL(page_handler_, OnCollapseSelection)
      .WillOnce(base::test::RunOnceCallback<0>(false));
  controller().OnCollapseSelection();
  EXPECT_EQ(1, model().unprocessed_selections_from_reading_mode());

  FlushPageHandlerReplies();
  EXPECT_EQ(0, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_ClickAfterClickDoesNotUpdateSelection) {
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2);
  ui::AXNodeData node2 = test::TextNode(/* id= */ 3);
  SendUpdateWithNodes({std::move(node1), std::move(node2)});

  ui::AXTreeUpdate selection;
  test::SetUpdateTreeID(&selection, tree_id_);
  selection.has_tree_data = true;
  selection.tree_data.sel_anchor_object_id = 2;
  selection.tree_data.sel_focus_object_id = 2;
  selection.tree_data.sel_anchor_offset = 0;
  selection.tree_data.sel_focus_offset = 0;
  AccessibilityEventReceived({std::move(selection)});

  EXPECT_CALL(page_handler_, OnSelectionChange).Times(0);
  controller().OnSelectionChange(3, 5, 3, 5);
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_MultipleTimesBeforePostProcess) {
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2);
  ui::AXNodeData node2 = test::TextNode(/* id= */ 3);
  SendUpdateWithNodes({std::move(node1), std::move(node2)});

  EXPECT_CALL(page_handler_, OnSelectionChange).Times(2);
  controller().OnSelectionChange(3, 5, 3, 6);
  controller().OnSelectionChange(3, 5, 3, 10);

  ASSERT_EQ(2, model().unprocessed_selections_from_reading_mode());
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_SameSelectionInFlightIsNotResent) {
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});

  EXPECT_CALL(page_handler_,
              OnSelectionChange(tree_id_, 2, 0, 3, 1, testing::_))
      .Times(1);
  controller().OnSelectionChange(2, 0, 3, 1);
  controller().OnSelectionChange(2, 0, 3, 1);

  // The main page reports one selection change for the request, so only one
  // selection is unprocessed.
  EXPECT_EQ(1, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_SameSelectionResentAfterUserSelection) {
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});

  EXPECT_CALL(page_handler_,
              OnSelectionChange(tree_id_, 2, 0, 3, 1, testing::_))
      .Times(2);
  controller().OnSelectionChange(2, 0, 3, 1);
  // A user selection on the main page supersedes the request.
  SetMainPageSelection(2, 0, 3, 2, ax::mojom::EventFrom::kUser);
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());

  controller().OnSelectionChange(2, 0, 3, 1);

  EXPECT_EQ(1, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_SameSelectionResentAfterCollapse) {
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});
  SetMainPageSelection(2, 0, 3, 2);

  EXPECT_CALL(page_handler_,
              OnSelectionChange(tree_id_, 2, 0, 3, 1, testing::_))
      .Times(2);
  EXPECT_CALL(page_handler_, OnCollapseSelection).Times(1);
  controller().OnSelectionChange(2, 0, 3, 1);
  controller().OnCollapseSelection();
  controller().OnSelectionChange(2, 0, 3, 1);

  EXPECT_EQ(3, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_SameSelectionResentAfterRejected) {
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});

  EXPECT_CALL(page_handler_,
              OnSelectionChange(tree_id_, 2, 0, 3, 1, testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(false))
      .WillOnce(base::test::RunOnceCallback<5>(true));
  controller().OnSelectionChange(2, 0, 3, 1);
  FlushPageHandlerReplies();
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());

  controller().OnSelectionChange(2, 0, 3, 1);

  EXPECT_EQ(1, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest, OnSelectionChange_ThenPostProcess) {
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2);
  ui::AXNodeData node2 = test::TextNode(/* id= */ 3);
  SendUpdateWithNodes({std::move(node1), std::move(node2)});

  EXPECT_CALL(page_handler_, OnSelectionChange).Times(2);
  controller().OnSelectionChange(3, 5, 3, 6);
  controller().OnSelectionChange(3, 5, 3, 10);
  ASSERT_EQ(2, model().unprocessed_selections_from_reading_mode());

  ui::AXTreeUpdate selection1;
  test::SetUpdateTreeID(&selection1, tree_id_);
  selection1.has_tree_data = true;
  selection1.tree_data.sel_anchor_object_id = 2;
  selection1.tree_data.sel_focus_object_id = 3;
  selection1.tree_data.sel_anchor_offset = 0;
  selection1.tree_data.sel_focus_offset = 1;
  AccessibilityEventReceived({std::move(selection1)});
  ASSERT_EQ(1, model().unprocessed_selections_from_reading_mode());

  ui::AXTreeUpdate selection2;
  test::SetUpdateTreeID(&selection2, tree_id_);
  selection2.has_tree_data = true;
  selection2.tree_data.sel_anchor_object_id = 2;
  selection2.tree_data.sel_focus_object_id = 3;
  selection2.tree_data.sel_anchor_offset = 0;
  selection2.tree_data.sel_focus_offset = 5;
  AccessibilityEventReceived({std::move(selection2)});
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());

  ui::AXTreeUpdate selection3;
  test::SetUpdateTreeID(&selection3, tree_id_);
  selection3.has_tree_data = true;
  selection3.tree_data.sel_anchor_object_id = 2;
  selection3.tree_data.sel_focus_object_id = 3;
  selection3.tree_data.sel_anchor_offset = 0;
  selection3.tree_data.sel_focus_offset = 7;
  AccessibilityEventReceived({std::move(selection3)});
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());

  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_ClickAfterSelectionClearsSelection) {
  ui::AXNodeData node1 = test::TextNode(/* id= */ 2);
  ui::AXNodeData node2 = test::TextNode(/* id= */ 3);
  SendUpdateWithNodes({std::move(node1), std::move(node2)});

  ui::AXTreeUpdate selection;
  test::SetUpdateTreeID(&selection, tree_id_);
  selection.has_tree_data = true;
  selection.tree_data.sel_anchor_object_id = 2;
  selection.tree_data.sel_focus_object_id = 3;
  selection.tree_data.sel_anchor_offset = 0;
  selection.tree_data.sel_focus_offset = 1;
  AccessibilityEventReceived({std::move(selection)});

  ui::AXNodeID anchor_node_id = 3;
  int anchor_offset = 5;
  ui::AXNodeID focus_node_id = 3;
  int focus_offset = 5;
  EXPECT_CALL(page_handler_, OnCollapseSelection).Times(1);
  controller().OnSelectionChange(anchor_node_id, anchor_offset, focus_node_id,
                                 focus_offset);
  ASSERT_EQ(1, model().unprocessed_selections_from_reading_mode());
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_DistillationInProgress) {
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, new_tree_id);
  ui::AXNodeData root = test::TextNode(/* id= */ 1);
  update.root_id = root.id;
  update.nodes = {std::move(root)};
  AccessibilityEventReceived({std::move(update)});
  ExpectDistill(1);
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       false);
  Mock::VerifyAndClearExpectations(distiller_);

  // If distillation is in progress, OnSelectionChange should not be called.
  EXPECT_CALL(page_handler_, OnSelectionChange).Times(0);
  controller().OnSelectionChange(2, 0, 3, 1);
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest,
       OnSelectionChange_NonTextFieldDoesNotUpdateSelection) {
  ui::AXNodeData text_field_node1;
  text_field_node1.id = 2;
  text_field_node1.role = ax::mojom::Role::kTextField;

  ui::AXNodeData container_node = test::GenericContainerNode(/*id= */ 3);

  ui::AXNodeData text_field_node2;
  text_field_node2.id = 4;
  text_field_node2.role = ax::mojom::Role::kTextField;
  SendUpdateWithNodes({std::move(text_field_node1), std::move(container_node),
                       std::move(text_field_node2)});

  ui::AXNodeID anchor_node_id = 2;
  int anchor_offset = 0;
  ui::AXNodeID focus_node_id = 3;
  int focus_offset = 1;
  EXPECT_CALL(page_handler_,
              OnSelectionChange(tree_id_, anchor_node_id, anchor_offset,
                                focus_node_id, focus_offset, testing::_))
      .Times(0);
  controller().OnSelectionChange(anchor_node_id, anchor_offset, focus_node_id,
                                 focus_offset);
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest, Selection_Forward) {
  // Create selection from node 3-4.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 3;
  update.tree_data.sel_focus_object_id = 4;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_focus_offset = 1;
  update.tree_data.sel_is_backward = false;
  AccessibilityEventReceived({std::move(update)});
  ASSERT_EQ(3, controller().StartNodeId());
  ASSERT_EQ(4, controller().EndNodeId());
  ASSERT_EQ(0, controller().StartOffset());
  ASSERT_EQ(1, controller().EndOffset());
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest, Selection_Backward) {
  // Create backward selection from node 4-3.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 4;
  update.tree_data.sel_focus_object_id = 3;
  update.tree_data.sel_anchor_offset = 1;
  update.tree_data.sel_focus_offset = 0;
  update.tree_data.sel_is_backward = true;
  AccessibilityEventReceived({std::move(update)});
  EXPECT_EQ(3, controller().StartNodeId());
  EXPECT_EQ(4, controller().EndNodeId());
  EXPECT_EQ(0, controller().StartOffset());
  EXPECT_EQ(1, controller().EndOffset());
  ASSERT_EQ(0, model().unprocessed_selections_from_reading_mode());
}

TEST_F(ReadAnythingAppControllerTest, Selection_IgnoredNode) {
  // Make 4 ignored and give 3 some text content.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.root_id = 1;
  ui::AXNodeData text_node = test::TextNode(/* id= */ 3, u"Hello");

  ui::AXNodeData ignored_node;
  ignored_node.id = 4;
  ignored_node.role = ax::mojom::Role::kNone;  // This node is ignored.
  update.nodes = {std::move(text_node), std::move(ignored_node)};
  AccessibilityEventReceived({std::move(update)});
  OnAXTreeDistilled(tree_id_, {});

  // Create selection from node 2-4, where 4 is ignored.
  ui::AXTreeUpdate update_2;
  test::SetUpdateTreeID(&update_2, tree_id_);
  update_2.tree_data.sel_anchor_object_id = 2;
  update_2.tree_data.sel_focus_object_id = 4;
  update_2.tree_data.sel_anchor_offset = 0;
  update_2.tree_data.sel_focus_offset = 0;
  update_2.tree_data.sel_is_backward = false;
  AccessibilityEventReceived({std::move(update_2)});
  OnAXTreeDistilled(tree_id_, {});

  EXPECT_EQ(0, controller().StartNodeId());
  EXPECT_EQ(0, controller().EndNodeId());
  EXPECT_EQ(-1, controller().StartOffset());
  EXPECT_EQ(-1, controller().EndOffset());
  EXPECT_EQ(false, model().has_selection());
}

TEST_F(ReadAnythingAppControllerTest, Selection_IsCollapsed) {
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 2;
  update.tree_data.sel_focus_object_id = 2;
  update.tree_data.sel_anchor_offset = 3;
  update.tree_data.sel_focus_offset = 3;
  AccessibilityEventReceived({std::move(update)});
  EXPECT_EQ(ui::kInvalidAXNodeID, controller().StartNodeId());
  EXPECT_EQ(ui::kInvalidAXNodeID, controller().EndNodeId());
  EXPECT_EQ(-1, controller().StartOffset());
  EXPECT_EQ(-1, controller().EndOffset());
  EXPECT_EQ(false, model().has_selection());
}

TEST_F(ReadAnythingAppControllerTest, OnFontSizeReset_SetsFontSizeToDefault) {
  model().ResetTextSize();
  const double default_font_size = model().font_size();
  EXPECT_CALL(page_handler_, OnFontSizeChange(default_font_size)).Times(1);
  controller().OnFontSizeReset();
}

TEST_F(ReadAnythingAppControllerTest,
       OnLinksEnabledChanged_SetsEnabledToFalse) {
  const bool links_enabled = model().links_enabled();
  EXPECT_CALL(page_handler_, OnLinksEnabledChanged(!links_enabled)).Times(1);
  controller().OnLinksEnabledToggled();
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationRequested_ForwardsToPageHandler) {
  EnableReadAnythingTranslation();
  EXPECT_CALL(page_handler_, OnTranslationRequested()).Times(1);
  controller().OnTranslationRequested();
}

TEST_F(ReadAnythingAppControllerTest,
       RequestCanTranslate_ForwardsToPageHandler) {
  EnableReadAnythingTranslation();
  EXPECT_CALL(page_handler_, CanManuallyTranslate)
      .WillOnce([](read_anything::mojom::UntrustedPageHandler::
                       CanManuallyTranslateCallback callback) {
        std::move(callback).Run(true);
      });
  controller().RequestCanTranslate();
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       RequestCanTranslate_DoesNotForwardWhenFlagDisabled) {
  EXPECT_CALL(page_handler_, CanManuallyTranslate).Times(0);
  controller().RequestCanTranslate();
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest, OnSendFeedback_ForwardsToPageHandler) {
  EnableReadAnythingSendFeedback();
  EXPECT_CALL(page_handler_, OnSendFeedback()).Times(1);
  controller().OnSendFeedback();
}

TEST_F(ReadAnythingAppControllerTest,
       OnSendFeedback_DoesNotForwardWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kReadAnythingSendFeedback);
  EXPECT_CALL(page_handler_, OnSendFeedback()).Times(0);
  controller().OnSendFeedback();
}

TEST_F(ReadAnythingAppControllerTest, IsContentTranslated_DefaultsToFalse) {
  EXPECT_FALSE(controller().IsContentTranslated());
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationStateChanged_UpdatesIsContentTranslated) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnTranslationStateChanged(/*is_translated=*/true);
  EXPECT_TRUE(controller().IsContentTranslated());

  controller().OnTranslationStateChanged(/*is_translated=*/false);
  EXPECT_FALSE(controller().IsContentTranslated());
}

TEST_F(ReadAnythingAppControllerTest, TranslationState_DefaultsToNone) {
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
  EXPECT_EQ(static_cast<int>(ReadAnythingAppModel::TranslationState::kNone),
            controller().GetTranslationState());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_PdfTranslation_AwaitsUntilTranslated) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // A report that the tab isn't translated (yet) doesn't stop awaiting.
  controller().OnTranslationStateChanged(/*is_translated=*/false);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  controller().OnTranslationStateChanged(/*is_translated=*/true);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_PdfTranslation_AlreadyTranslated_DoesNotAwait) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnTranslationStateChanged(/*is_translated=*/true);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_PdfTranslation_FeatureDisabled_DoesNotAwait) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_OtherTrigger_DoesNotAwait) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kReadAnythingContextMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnPresentationTransitioned_PdfTranslation_AwaitsUntilTranslated) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  // Reading Mode is shown in the side panel (see SetUp()).
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());

  // Translating the PDF moves the shown Reading Mode to the other
  // presentation. The session continues, and the content waits for the
  // translation.
  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_TRUE(model().is_shown());
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // Switching presentations again keeps waiting for the translation.
  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kReadAnythingTogglePresentationButton,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  controller().OnTranslationStateChanged(/*is_translated=*/true);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest, OnReadingModeHidden_StopsAwaiting) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeHidden_TabSwitched_KeepsAwaiting) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/false,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // Returning to the tab keeps awaiting the pending translation.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kTabSwitch,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  controller().OnTranslationStateChanged(/*is_translated=*/true);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_NewPage_StopsAwaiting) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  constexpr ukm::SourceId kFirstPage = 1;
  constexpr ukm::SourceId kSecondPage = 2;
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       kFirstPage, /*is_pdf=*/true);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // Navigating to another page cancels the pending translation.
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       kSecondPage, /*is_pdf=*/false);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_SamePage_KeepsAwaiting) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  constexpr ukm::SourceId kPage = 1;
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(), kPage,
                                       /*is_pdf=*/true);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // The PDF's tree can change without the page changing.
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(), kPage,
                                       /*is_pdf=*/true);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_UnknownTree_StopsAwaiting) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  constexpr ukm::SourceId kPage = 1;
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(), kPage,
                                       /*is_pdf=*/true);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
  EXPECT_EQ(ukm::kInvalidSourceId, model().active_page_ukm_source_id());
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_NewPageAfterTreeDestroyed_StopsAwaiting) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  constexpr ukm::SourceId kFirstPage = 1;
  constexpr ukm::SourceId kSecondPage = 2;
  const ui::AXTreeID first_tree = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(first_tree, kFirstPage,
                                       /*is_pdf=*/true);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // On a navigation, the previous page's tree can be destroyed before the new
  // page's tree becomes active. The page change is still detected.
  controller().OnAXTreeDestroyed(first_tree);
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       kSecondPage, /*is_pdf=*/false);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest, OnTranslationFailed_StopsAwaiting) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  controller().OnTranslationFailed();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());
  // The content is still not translated.
  EXPECT_FALSE(model().is_content_translated());
}

TEST_F(ReadAnythingAppControllerTest, OnTranslationFailed_SetsFailed) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  FailAwaitedTranslation();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());

  // Other translation state changes keep showing the failure.
  controller().OnTranslationStateChanged(/*is_translated=*/false);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationFailed_NotAwaiting_DoesNotSetFailed) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  // Reading mode wasn't opened for the translation, so the untranslated content
  // is still shown.
  controller().OnTranslationFailed();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationFailed_AfterReadingModeClosed_DoesNotSetFailed) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  controller().OnTranslationFailed();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest, TranslationFailed_ClearedWhenTranslated) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  FailAwaitedTranslation();

  controller().OnTranslationStateChanged(/*is_translated=*/true);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslationFailed_ClearedByNewTranslationRequest) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  FailAwaitedTranslation();

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest, TranslationFailed_KeptOnTabSwitch) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  FailAwaitedTranslation();

  // Switching tabs only hides reading mode.
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/false,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kTabSwitch,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslationFailed_ClearedWhenReadingModeClosed) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  FailAwaitedTranslation();

  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslationFailed_ClearedBySelectionOnPage) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  // PDFs are distilled with Screen2x.
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});
  // Only node 2 is distilled, so a selection that ends in node 3 is outside the
  // distilled content.
  OnAXTreeDistilled(tree_id_, {2});
  FailAwaitedTranslation();
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());

  // A selection on the page replaces the translation failure message with the
  // selected content.
  SelectTextOnPage();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslationFailed_KeptBySelectionFromReadingMode) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  // PDFs are distilled with Screen2x.
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});
  // Only node 2 is distilled, so a selection that ends in node 3 is outside the
  // distilled content.
  OnAXTreeDistilled(tree_id_, {2});
  FailAwaitedTranslation();

  // A selection made in reading mode is reflected on the page, but isn't a
  // selection the user made on the page.
  EXPECT_CALL(page_handler_, OnSelectionChange).Times(1);
  controller().OnSelectionChange(2, 0, 3, 1);
  FlushPageHandlerReplies();
  SelectTextOnPage();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       AwaitingTranslation_KeptBySelectionOnPage) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  // PDFs are distilled with Screen2x.
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  SendUpdateWithNodes(
      {test::TextNode(/* id= */ 2), test::TextNode(/* id= */ 3)});
  // Only node 2 is distilled, so a selection that ends in node 3 is outside the
  // distilled content.
  OnAXTreeDistilled(tree_id_, {2});
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // Only a failure is replaced by the selection. The selected content is still
  // kept behind the loading screen until it's translated.
  SelectTextOnPage();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest, TranslationFailed_ClearedOnNewPage) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  constexpr ukm::SourceId kFirstPage = 1;
  constexpr ukm::SourceId kSecondPage = 2;
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       kFirstPage, /*is_pdf=*/true);
  FailAwaitedTranslation();

  // A tree change within the same page keeps the failure.
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       kFirstPage, /*is_pdf=*/true);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());

  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       kSecondPage, /*is_pdf=*/false);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest, TranslationFailed_ClearedOnUnknownTree) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  FailAwaitedTranslation();

  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslatedPdfRedistilled_AwaitsTranslationAgain) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  SetUpDistilledPdf();
  controller().OnTranslationStateChanged(/*is_translated=*/true);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());

  // The content drawn from a new distillation, e.g. after the PDF's layout
  // changes, isn't translated, so it's kept behind the loading screen.
  Distill();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // The browser reports that it's translated once it's translated again.
  controller().OnTranslationStateChanged(/*is_translated=*/true);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslatedPdfRedistilled_RetranslationFails_ShowsTranslationFailure) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  SetUpDistilledPdf();
  controller().OnTranslationStateChanged(/*is_translated=*/true);
  Distill();

  controller().OnTranslationFailed();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslatedPdfRedistilled_RetranslationTimesOut_KeepsTranslationFailure) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  SetUpDistilledPdf();
  controller().OnTranslationStateChanged(/*is_translated=*/true);
  Distill();

  // When re-translation fails or times out, the browser reports the failure
  // and then marks the page untranslated. The failure screen stays shown.
  controller().OnTranslationFailed();
  controller().OnTranslationStateChanged(/*is_translated=*/false);
  EXPECT_FALSE(controller().IsContentTranslated());
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslatedPdfRedistilled_RevertedWhileAwaiting_StopsAwaiting) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  SetUpDistilledPdf();
  controller().OnTranslationStateChanged(/*is_translated=*/true);
  Distill();
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  // Reverting the translation (e.g. clicking "Show original") while
  // redistilling or re-translating exits kAwaiting so Reading Mode shows the
  // untranslated content instead of staying on the loading screen.
  controller().OnTranslationStateChanged(/*is_translated=*/false);
  EXPECT_FALSE(controller().IsContentTranslated());
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       UntranslatedPdfRedistilled_DoesNotAwaitTranslation) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  SetUpDistilledPdf();

  Distill();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       TranslatedNonPdfRedistilled_DoesNotAwaitTranslation) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  SendUpdateAndDistillNodes({test::TextNode(/*id=*/2, u"Bonjour")});

  controller().OnTranslationStateChanged(/*is_translated=*/true);
  ASSERT_TRUE(controller().IsContentTranslated());

  Distill();
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       IsTranslatePdfEnabled_FeatureEnabled_ReturnsTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(translate::kEnableTranslatePdf);
  EXPECT_TRUE(controller().IsTranslatePdfEnabled());
}

TEST_F(ReadAnythingAppControllerTest,
       IsTranslatePdfEnabled_FeatureDisabled_ReturnsFalse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(translate::kEnableTranslatePdf);
  EXPECT_FALSE(controller().IsTranslatePdfEnabled());
}

TEST_F(ReadAnythingAppControllerTest, TurnedHighlightOn_SavesHighlightState) {
  EXPECT_CALL(page_handler_,
              OnHighlightGranularityChanged(
                  read_anything::mojom::HighlightGranularity::kOn))
      .Times(1);
  EXPECT_CALL(page_handler_,
              OnHighlightGranularityChanged(
                  read_anything::mojom::HighlightGranularity::kOff))
      .Times(0);

  controller().OnHighlightGranularityChanged(
      std::to_underlying(read_anything::mojom::HighlightGranularity::kOn));

  EXPECT_TRUE(controller().IsHighlightOn());
}

TEST_F(ReadAnythingAppControllerTest, TurnedHighlightOff_SavesHighlightState) {
  EXPECT_CALL(page_handler_,
              OnHighlightGranularityChanged(
                  read_anything::mojom::HighlightGranularity::kOn))
      .Times(0);
  EXPECT_CALL(page_handler_,
              OnHighlightGranularityChanged(
                  read_anything::mojom::HighlightGranularity::kOff))
      .Times(1);

  controller().OnHighlightGranularityChanged(
      std::to_underlying(read_anything::mojom::HighlightGranularity::kOff));

  EXPECT_FALSE(controller().IsHighlightOn());
}

TEST_F(ReadAnythingAppControllerTest,
       OnHighlightGranularityChanged_InvalidValue_Ignored) {
  EXPECT_CALL(page_handler_, OnHighlightGranularityChanged).Times(0);

  controller().OnHighlightGranularityChanged(-1);
  const int out_of_range =
      std::to_underlying(
          read_anything::mojom::HighlightGranularity::kMaxValue) +
      1;
  controller().OnHighlightGranularityChanged(out_of_range);

  EXPECT_TRUE(controller().IsHighlightOn());
}

TEST_F(ReadAnythingAppControllerTest, OnLineFocusChanged_SetsLineFocus) {
  auto line_focus = read_anything::mojom::LineFocus::kLineCursor;
  EXPECT_CALL(page_handler_, OnLineFocusChanged(line_focus, line_focus))
      .Times(1);

  controller().OnLineFocusChanged(static_cast<int>(line_focus),
                                  static_cast<int>(line_focus));

  ASSERT_EQ(line_focus, model().last_non_disabled_line_focus());
  ASSERT_TRUE(controller().IsLineFocusOn());
}

TEST_F(ReadAnythingAppControllerTest,
       OnLineFocusChanged_ToOff_SetsLineFocusOff) {
  auto line_focus_off = read_anything::mojom::LineFocus::kOff;
  auto line_focus = read_anything::mojom::LineFocus::kLineStatic;
  EXPECT_CALL(page_handler_, OnLineFocusChanged).Times(1);

  controller().OnLineFocusChanged(static_cast<int>(line_focus_off),
                                  static_cast<int>(line_focus));

  ASSERT_EQ(line_focus, model().last_non_disabled_line_focus());
  ASSERT_FALSE(controller().IsLineFocusOn());
}

TEST_F(ReadAnythingAppControllerTest, OnLineFocusChanged_InvalidValue_Ignored) {
  EXPECT_CALL(page_handler_, OnLineFocusChanged).Times(0);

  // Removed gap values (1..3) and out-of-range values should be rejected.
  const int valid =
      std::to_underlying(read_anything::mojom::LineFocus::kLineCursor);
  controller().OnLineFocusChanged(1, valid);
  controller().OnLineFocusChanged(valid, 2);
  controller().OnLineFocusChanged(
      -1, std::to_underlying(read_anything::mojom::LineFocus::kMaxValue) + 1);

  EXPECT_FALSE(controller().IsLineFocusOn());
}

TEST_F(ReadAnythingAppControllerTest, SetLanguageCode_UpdatesModelLanguage) {
  controller().SetLanguageForTesting("es");
  ASSERT_EQ(controller().GetLanguageCodeForSpeech(), "es");

  controller().SetLanguageForTesting("en-UK");
  ASSERT_EQ(controller().GetLanguageCodeForSpeech(), "en");

  controller().SetLanguageForTesting("zh-CN");
  ASSERT_EQ(controller().GetLanguageCodeForSpeech(), "zh");
}

TEST_F(ReadAnythingAppControllerTest,
       SetLanguageCode_EmptyCode_DoesNotUpdateModelLanguage) {
  controller().SetLanguageForTesting("es");
  ASSERT_EQ(controller().GetLanguageCodeForSpeech(), "es");
  ASSERT_FALSE(model().requires_tree_lang());

  controller().SetLanguageForTesting("");
  ASSERT_EQ(controller().GetLanguageCodeForSpeech(), "es");
  ASSERT_TRUE(model().requires_tree_lang());
}

TEST_F(ReadAnythingAppControllerTest,
       OnStringAttributeChanged_NonImageNode_DoesNothing) {
  static constexpr ui::AXNodeID kLinkNodeId = 2;
  std::string placeholder_url = "data:image/svg+xml,...";
  ui::AXNodeData link_node = test::LinkNode(kLinkNodeId, placeholder_url);
  SendUpdateAndDistillNodes({std::move(link_node)});

  std::string final_url = "https://example.com/real_image.png";
  ui::AXNodeData updated_link_node = test::LinkNode(kLinkNodeId, final_url);
  SendUpdateAndDistillNodes({std::move(updated_link_node)});

  EXPECT_CALL(page_handler_, OnImageDataRequested).Times(0);
}

TEST_F(ReadAnythingAppControllerTest,
       OnStringAttributeChanged_ReadabilityDistillation_DoesNothing) {
  model().set_current_content_distillation_method(
      read_anything::mojom::DistillationMethod::kReadability);
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kReadability);
  // Create an image node with a placeholder "data:" URL, mimicking a
  // lazy-loaded image.
  static constexpr ui::AXNodeID kImageNodeId = 2;
  std::string placeholder_src = "data:image/svg+xml,...";
  ui::AXNodeData image_node = test::ImageNode(kImageNodeId, placeholder_src);
  SendUpdateAndDistillNodes({std::move(image_node)});

  // Now update with the actual image url.
  std::string final_src = "https://example.com/real_image.png";
  ui::AXNodeData updated_image_node = test::ImageNode(kImageNodeId, final_src);
  SendUpdateAndDistillNodes({std::move(updated_image_node)});

  EXPECT_CALL(page_handler_, OnImageDataRequested).Times(0);
}

TEST_F(ReadAnythingAppControllerTest, UpdateWordsSeen_ReplacesWordsSeen) {
  controller().UpdateWordsSeen(123);
  EXPECT_EQ(123, model().words_seen());
  controller().UpdateWordsSeen(54);
  EXPECT_EQ(54, model().words_seen());
  controller().UpdateWordsSeen(746);
  EXPECT_EQ(746, model().words_seen());
}

TEST_F(ReadAnythingAppControllerTest, UpdateWordsHeard_ReplacesWordsHeard) {
  controller().UpdateWordsHeard(123);
  EXPECT_EQ(123, model().words_heard());
  controller().UpdateWordsHeard(54);
  EXPECT_EQ(54, model().words_heard());
  controller().UpdateWordsHeard(746);
  EXPECT_EQ(746, model().words_heard());
}

TEST_F(ReadAnythingAppControllerTest, OnActiveAXTreeIDChanged_LogsWordsSeen) {
  base::HistogramTester histogram_tester;
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  controller().UpdateWordsSeen(2468);

  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsSeenHistogramName, 2468, 1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_NoPreviousTree_DoesNotLogWordsSeen) {
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, false);
  controller().UpdateWordsSeen(2468);

  base::HistogramTester histogram_tester;
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  histogram_tester.ExpectTotalCount(
      ReadAnythingAppController::kWordsSeenHistogramName, 0);
}

TEST_F(ReadAnythingAppControllerTest, OnActiveAXTreeIDChanged_ResetsWordsSeen) {
  auto const id = ui::AXTreeID::CreateNewAXTreeID();

  controller().UpdateWordsSeen(123);
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  EXPECT_EQ(0, model().words_seen());
}

TEST_F(ReadAnythingAppControllerTest, OnActiveAXTreeIDChanged_LogsWordsHeard) {
  base::HistogramTester histogram_tester;
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  controller().UpdateWordsHeard(2468);

  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppController::kWordsHeardHistogramName, 2468, 1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_NoPreviousTree_DoesNotLogWordsHeard) {
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, false);
  controller().UpdateWordsHeard(2468);

  base::HistogramTester histogram_tester;
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  histogram_tester.ExpectTotalCount(
      ReadAnythingAppController::kWordsHeardHistogramName, 0);
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_ResetsWordsHeard) {
  auto const id = ui::AXTreeID::CreateNewAXTreeID();

  controller().UpdateWordsHeard(123);
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  EXPECT_EQ(0, model().words_heard());
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_StartsNewLineFocusSessionIfLineFocusOn) {
  base::HistogramTester histogram_tester;
  model().set_line_focus_enabled(true);
  StartLineFocusSession();
  const int mouse_distance = 2001;
  const int scroll_distance = 202;
  const int keyboard_lines = 405;
  const int speech_lines = 21;
  model().set_line_focus_mouse_distance(mouse_distance);
  model().set_line_focus_scroll_distance(scroll_distance);
  model().set_line_focus_keyboard_lines(keyboard_lines);
  model().set_line_focus_speech_lines(speech_lines);

  auto const new_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_id, ukm::kInvalidSourceId, false);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.LineFocusSessionMouseDistance",
      mouse_distance, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.LineFocusSessionScrollDistance",
      scroll_distance, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.LineFocusSessionKeyboardLines",
      keyboard_lines, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.LineFocusSessionSpeechLines", speech_lines,
      1);
  EXPECT_TRUE(model().line_focus_session_start_time().has_value());
  EXPECT_EQ(model().line_focus_mouse_distance(), 0);
  EXPECT_EQ(model().line_focus_scroll_distance(), 0);
  EXPECT_EQ(model().line_focus_keyboard_lines(), 0);
  EXPECT_EQ(model().line_focus_speech_lines(), 0);

  // A subsequent tree change logs the restarted session.
  auto const third_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(third_id, ukm::kInvalidSourceId, false);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 2);
  EXPECT_TRUE(model().line_focus_session_start_time().has_value());
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_DoesNotStartLineFocusSessionIfLineFocusOff) {
  model().set_line_focus_enabled(false);

  auto const new_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_id, ukm::kInvalidSourceId, false);

  EXPECT_FALSE(model().line_focus_session_start_time().has_value());
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_DoesNotStartLineFocusSessionIfHidden) {
  model().set_line_focus_enabled(true);
  CloseReadingMode();

  auto const new_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_id, ukm::kInvalidSourceId, false);

  EXPECT_FALSE(model().line_focus_session_start_time().has_value());
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_NoPreviousTree_DoesNotStartLineFocusSession) {
  model().set_line_focus_enabled(true);
  model().SetRootTreeId(ui::AXTreeIDUnknown());

  auto const new_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_id, ukm::kInvalidSourceId, false);

  EXPECT_FALSE(model().line_focus_session_start_time().has_value());
}

TEST_F(ReadAnythingAppControllerTest,
       ProcessPendingUpdatesIfAllowed_ExitsIfNoTree) {
  // Destroy existing tree created in Setup().
  controller().OnAXTreeDestroyed(tree_id_);
  ASSERT_FALSE(model().ContainsActiveTree());

  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  model().set_reset_draw_timer(true);
  model().set_requires_distillation(false);

  controller().ProcessPendingUpdatesIfAllowed();

  // Value for reset_draw_timer didn't change because of early return.
  EXPECT_TRUE(model().reset_draw_timer());
}

TEST_F(ReadAnythingAppControllerTest,
       ProcessPendingUpdatesIfAllowed_ExecutesIfTree) {
  // There's already an Active tree from Setup() so we don't need to create it.
  ASSERT_TRUE(model().ContainsActiveTree());

  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  model().set_reset_draw_timer(true);
  model().set_requires_distillation(false);

  controller().ProcessPendingUpdatesIfAllowed();

  // Value for reset_draw_timer changed because updates were processed.
  EXPECT_FALSE(model().reset_draw_timer());
}

class ReadAnythingAppControllerScreen2xTest
    : public ReadAnythingAppControllerTest {
 public:
  ReadAnythingAppControllerScreen2xTest() {
    forced_distillation_method_ =
        read_anything::mojom::DistillationMethod::kScreen2x;
  }
  ~ReadAnythingAppControllerScreen2xTest() override = default;
};

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnActiveAXTreeIDChanged_UnknownTreeSetsEmptyState) {
  SendUpdateAndDistillNodes({test::TextNode(kId1, u"Sample text")});
  ASSERT_FALSE(model().display_node_ids().empty());
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  ExpectDistill(0);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationEmpty))
      .Times(1);
  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  controller().OnNoTextContent();
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().active_tree_id(), ui::AXTreeIDUnknown());
  EXPECT_EQ(controller().RootId(), ui::kInvalidAXNodeID);
  EXPECT_TRUE(model().display_node_ids().empty());
  EXPECT_FALSE(model().screen2x_distiller_running());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnDistillationStateChanged_CalledAfterDistillationEmpty) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  model().set_distillation_state(
      read_anything::mojom::ReadAnythingDistillationState::kNotAttempted);

  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationEmpty))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {});
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnDistillationStateChanged_CalledAfterDistillationWithContent) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnAXTreeDistilled_InactiveTree_DoesNotMutateActiveTreeState) {
  // Distill active tree with leaf node 2. Display nodes will include ancestor 1
  // and node 2, but not sibling nodes 3 and 4.
  OnAXTreeDistilled(tree_id_, {2});
  EXPECT_THAT(model().content_node_ids(), ElementsAre(2));
  EXPECT_TRUE(model().display_node_ids().contains(1));
  EXPECT_TRUE(model().display_node_ids().contains(2));
  EXPECT_FALSE(model().display_node_ids().contains(3));
  EXPECT_FALSE(model().display_node_ids().contains(4));

  // A delayed distillation callback arrives for a different (inactive) tree ID.
  ui::AXTreeID inactive_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  OnAXTreeDistilled(inactive_tree_id, {3, 4});

  // Active tree state should not be mutated, cleared, or overwritten.
  EXPECT_THAT(model().content_node_ids(), ElementsAre(2));
  EXPECT_TRUE(model().display_node_ids().contains(1));
  EXPECT_TRUE(model().display_node_ids().contains(2));
  EXPECT_FALSE(model().display_node_ids().contains(3));
  EXPECT_FALSE(model().display_node_ids().contains(4));
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnActiveAXTreeIDChanged_SetsDistillationInProgress) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest, Distill_SetsDistillationInProgress) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  Distill();
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       ReadingModeHidden_UpdateProcessingPaused) {
  // Switching tabs hides Reading Mode, while the side panel keeps hosting it.
  SwitchToAnotherTab();
  EXPECT_TRUE(controller().IsUpdateProcessingPaused());

  // Returning to the tab shows it again.
  ReturnToTab();
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());

  // Closing hides it.
  CloseReadingMode();
  EXPECT_TRUE(controller().IsUpdateProcessingPaused());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnReadingModeShown_PdfTranslation_AwaitsBeforeProcessingUpdates) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  // An update that needs distilling is queued while Reading Mode is hidden.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.root_id = 1;
  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {2, 3, 4, 5};
  ui::AXNodeData new_node = test::TextNode(/*id=*/5, u"Loaded text");
  update.nodes = {std::move(root), std::move(new_node)};
  ui::AXEvent load_complete;
  load_complete.event_type = ax::mojom::Event::kLoadComplete;
  controller().AccessibilityEventReceived(tree_id_, {std::move(update)},
                                          {load_complete});
  ASSERT_FALSE(model().pending_updates_for_testing().empty());

  // Opening Reading Mode for a PDF translation awaits the translation before
  // processing the queued update, so its content isn't drawn untranslated.
  EXPECT_CALL(*distiller_, Distill).WillOnce([&]() {
    EXPECT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
              model().translation_state());
  });
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  Mock::VerifyAndClearExpectations(distiller_);
  EXPECT_TRUE(model().pending_updates_for_testing().empty());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       ImmersiveModeWithGoodDistillation_UpdateProcessingPaused) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  // Set to Immersive.
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());

  // Distillation succeeded
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();

  // Confirm that the update processing is paused when IRM with a good
  // distillation open
  EXPECT_TRUE(controller().IsUpdateProcessingPaused());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       SidePanelWithGoodDistillation_DoesNotPauseUpdateProcessing) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  // Reading Mode is in the side panel (see SetUp()).
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());

  // Distillation succeeded
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();

  // Confirm that the update processing is not paused when SP with good
  // distillation is not open.
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       ImmersiveModeWithEmptyDistillation_DoesNotPauseUpdateProcessing) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  // Set to Immersive
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());

  // Set the distillation state to empty.
  model().set_distillation_state(
      read_anything::mojom::ReadAnythingDistillationState::kNotAttempted);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationEmpty))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {});
  page_handler_.FlushForTesting();

  // Confirm that the update processing is not paused when the distillation
  // state is empty, even though the WebUI owner is the immersive overlay.
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationPausedInImmersive_ResumesOnSwitchToSidePanel) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  // Set to Immersive.
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);

  // Simulate a successful distillation.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();

  // Confirm that the update processing is paused because we had a successful
  // distillation in Immersive.
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // Request distillation. It should be blocked and queued.
  ExpectDistill(0);
  Distill();
  EXPECT_TRUE(model().requires_distillation());
  Mock::VerifyAndClearExpectations(distiller_);

  // Switch to side panel. This should trigger the queued distillation.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  ExpectDistill(1);
  CloseAndReopen(read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationPausedInImmersive_ResumesOnTreeChange) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  // Set to Immersive.
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);

  // Simulate a successful distillation.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();

  // Confirm that the update processing is paused because we had a successful
  // distillation in Immersive.
  EXPECT_TRUE(controller().IsUpdateProcessingPaused());

  // Change the tree ID. This should trigger distillation (because it's a new
  // tree).
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  ExpectDistill(1);

  // Add the new tree to the model so that we can switch to it.
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, new_tree_id);
  ui::AXNodeData root;
  root.id = 1;
  update.root_id = root.id;
  update.nodes = {std::move(root)};

  AccessibilityEventReceived({std::move(update)});
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       false);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       ImmersiveMode_UnpausesOnReopenWithPendingSelection) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  // 1. Start in immersive overlay with a good distillation.
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // 2. Close immersive view (return ownership to ReadAnythingController).
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // 3. Send a selection change event, which should be queued, setting pending
  // selection.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 1;
  update.tree_data.sel_focus_object_id = 1;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_focus_offset = 1;
  ui::AXNodeData root;
  root.id = 1;
  update.root_id = root.id;
  update.nodes = {std::move(root)};
  std::vector<ui::AXEvent> events;
  ui::AXEvent selection_event;
  selection_event.event_type = ax::mojom::Event::kDocumentSelectionChanged;
  events.push_back(selection_event);

  controller().AccessibilityEventReceived(tree_id_, {update}, events);
  EXPECT_TRUE(model().has_pending_selection());

  // 4. Reopen immersive view. It should unpause to process the pending updates.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);

  // 5. Verify pending selection is cleared and update processing pauses again.
  EXPECT_FALSE(model().has_pending_selection());
  EXPECT_TRUE(controller().IsUpdateProcessingPaused());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       ImmersiveMode_ResetsReadingModeSelectionCountOnUserSelection) {
  SetMainPageSelection(2, 0, 3, 1);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  // 1. Start in immersive overlay with a good distillation.
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();

  // 2. Collapse selection from reading mode.
  EXPECT_CALL(page_handler_, OnCollapseSelection).Times(1);
  controller().OnCollapseSelection();
  page_handler_.FlushForTesting();
  EXPECT_EQ(model().unprocessed_selections_from_reading_mode(), 1);

  // 3. Close immersive view.
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  // 4. Send a user-initiated main panel selection change event.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.event_from = ax::mojom::EventFrom::kUser;
  update.tree_data.sel_anchor_object_id = 1;
  update.tree_data.sel_focus_object_id = 1;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_focus_offset = 1;
  ui::AXNodeData root;
  root.id = 1;
  update.root_id = root.id;
  update.nodes = {std::move(root)};
  std::vector<ui::AXEvent> events;
  ui::AXEvent selection_event;
  selection_event.event_type = ax::mojom::Event::kDocumentSelectionChanged;
  selection_event.event_from = ax::mojom::EventFrom::kUser;
  events.push_back(selection_event);

  controller().AccessibilityEventReceived(tree_id_, {update}, events);

  // 5. Reopen immersive view.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);

  // 6. Verify that selections_from_reading_mode_ was reset to 0 by the user
  // event.
  EXPECT_EQ(model().unprocessed_selections_from_reading_mode(), 0);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       PdfStillLoading_DoesNotReportDistilledContent) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(0);

  // The first page is distilled and drawn, but the rest of the PDF is still
  // loading.
  SendPdfPages({test::TextNode(/*id=*/2, u"Page 1")}, /*loaded=*/false);
  OnAXTreeDistilled(tree_id_, {2});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();

  EXPECT_NE(read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent,
            model().distillation_state());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       PdfFullyLoaded_ReportsDistilledContent) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  SendPdfPages({test::TextNode(/*id=*/2, u"Page 1")}, /*loaded=*/false);
  OnAXTreeDistilled(tree_id_, {2});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(testing::AnyNumber());

  // Once the last page loads and the whole PDF is distilled, the content is
  // reported, e.g. so that a pending translation covers all of it.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  SendPdfPages({test::TextNode(/*id=*/2, u"Page 1"),
                test::TextNode(/*id=*/3, u"Page 2")},
               /*loaded=*/true);
  OnAXTreeDistilled(tree_id_, {2, 3});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();

  EXPECT_EQ(read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent,
            model().distillation_state());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       PdfStillLoading_TranslatePdfDisabled_ReportsDistilledContent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(translate::kEnableTranslatePdf);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  // Without PDF translation, the content is reported without waiting for the
  // rest of the PDF to load.
  SendPdfPages({test::TextNode(/*id=*/2, u"Page 1")}, /*loaded=*/false);
  OnAXTreeDistilled(tree_id_, {2});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();

  EXPECT_EQ(read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent,
            model().distillation_state());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       ImmersiveMode_PdfStillLoading_KeepsProcessingUpdates) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  SendPdfPages({test::TextNode(/*id=*/2, u"Page 1")}, /*loaded=*/false);
  OnAXTreeDistilled(tree_id_, {2});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();

  // The rest of the PDF can still load, rather than being queued until
  // immersive mode is reopened.
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());

  SendPdfPages({test::TextNode(/*id=*/2, u"Page 1"),
                test::TextNode(/*id=*/3, u"Page 2")},
               /*loaded=*/true);
  OnAXTreeDistilled(tree_id_, {2, 3});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();

  // Once the whole PDF is distilled, updates are paused as for other content.
  EXPECT_TRUE(controller().IsUpdateProcessingPaused());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       ImmersiveMode_PdfSelectionUpdateWithoutAXEvent_ProcessesOnReopen) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // 1. Set up a PDF in immersive overlay with a completed distillation.
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  ui::AXNodeData node1 = test::TextNode(/*id=*/2, u"Hello");
  ui::AXNodeData node2 = test::TextNode(/*id=*/3, u"World");
  SendUpdateWithNodes({std::move(node1), std::move(node2)});
  OnAXTreeDistilled(tree_id_, {2, 3});
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // 2. Simulate a stale reading-mode selection count before closing IRM.
  // Closing it before the distillation status delay ends logs the status.
  model().increment_selections_from_reading_mode();
  ASSERT_EQ(model().unprocessed_selections_from_reading_mode(), 1);
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_));
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // 3. A PDF viewport/scroll update with tree_data but unchanged selection
  // should not mark a pending selection.
  ui::AXTreeUpdate scroll_update;
  test::SetUpdateTreeID(&scroll_update, tree_id_);
  scroll_update.has_tree_data = true;
  controller().AccessibilityEventReceived(tree_id_, {scroll_update}, {});
  EXPECT_FALSE(model().has_pending_selection());

  // 4. A PDF selection update arrives in tree_data with no AXEvent.
  ui::AXTreeUpdate selection_update;
  test::SetUpdateTreeID(&selection_update, tree_id_);
  selection_update.has_tree_data = true;
  selection_update.tree_data.sel_anchor_object_id = 2;
  selection_update.tree_data.sel_focus_object_id = 3;
  selection_update.tree_data.sel_anchor_offset = 0;
  selection_update.tree_data.sel_focus_offset = 2;
  controller().AccessibilityEventReceived(tree_id_, {selection_update}, {});
  EXPECT_TRUE(model().has_pending_selection());

  // 5. Reopen immersive view and verify the selection is processed.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_FALSE(model().has_pending_selection());
  EXPECT_EQ(model().unprocessed_selections_from_reading_mode(), 0);
  EXPECT_EQ(controller().StartNodeId(), 2);
  EXPECT_EQ(controller().EndNodeId(), 3);
  EXPECT_EQ(controller().StartOffset(), 0);
  EXPECT_EQ(controller().EndOffset(), 2);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       ImmersiveMode_PdfPendingSelection_SurvivesNonActiveTreeUpdate) {
  // Set up a PDF in immersive overlay with a completed distillation, then
  // close it.
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  ui::AXNodeData node1 = test::TextNode(/*id=*/2, u"Hello");
  ui::AXNodeData node2 = test::TextNode(/*id=*/3, u"World");
  SendUpdateWithNodes({std::move(node1), std::move(node2)});
  OnAXTreeDistilled(tree_id_, {2, 3});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // A PDF selection update is queued while reading mode is closed.
  ui::AXTreeUpdate selection_update;
  test::SetUpdateTreeID(&selection_update, tree_id_);
  selection_update.has_tree_data = true;
  selection_update.tree_data.sel_anchor_object_id = 2;
  selection_update.tree_data.sel_focus_object_id = 3;
  selection_update.tree_data.sel_anchor_offset = 0;
  selection_update.tree_data.sel_focus_offset = 2;
  controller().AccessibilityEventReceived(tree_id_, {selection_update}, {});
  ASSERT_TRUE(model().has_pending_selection());

  // An update for another forwarded tree (e.g. the PDF viewer's extension host
  // frame) is applied directly and must not drop the pending selection.
  ui::AXTreeUpdate other_tree_update;
  ui::AXTreeID other_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&other_tree_update, other_tree_id);
  ui::AXNodeData other_root = test::GenericContainerNode(/*id=*/1);
  other_tree_update.root_id = other_root.id;
  other_tree_update.nodes = {std::move(other_root)};
  controller().AccessibilityEventReceived(other_tree_id, {other_tree_update},
                                          {});
  EXPECT_TRUE(model().has_pending_selection());

  // Reopen immersive view and verify the selection is processed.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_FALSE(model().has_pending_selection());
  EXPECT_EQ(controller().StartNodeId(), 2);
  EXPECT_EQ(controller().EndNodeId(), 3);
  EXPECT_EQ(controller().StartOffset(), 0);
  EXPECT_EQ(controller().EndOffset(), 2);
}

TEST_F(
    ReadAnythingAppControllerScreen2xTest,
    ImmersiveMode_OnAXTreeDistilled_ProcessesPendingPdfUpdatesBeforePausing) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  ExpectDistill(1);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  Mock::VerifyAndClearExpectations(distiller_);
  ASSERT_TRUE(model().screen2x_distiller_running());

  // Queue a second PDF page with selection while the first distillation is in
  // flight.
  ui::AXTreeUpdate page2_update;
  test::SetUpdateTreeID(&page2_update, tree_id_);
  page2_update.root_id = 1;
  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {2, 3, 4, 5};
  ui::AXNodeData page2_node = test::TextNode(/*id=*/5, u"Page 2 text");
  page2_update.nodes = {std::move(root), std::move(page2_node)};
  page2_update.has_tree_data = true;
  page2_update.tree_data.sel_anchor_object_id = 5;
  page2_update.tree_data.sel_focus_object_id = 5;
  page2_update.tree_data.sel_anchor_offset = 0;
  page2_update.tree_data.sel_focus_offset = 6;
  controller().AccessibilityEventReceived(tree_id_, {std::move(page2_update)},
                                          {});
  ASSERT_FALSE(model().pending_updates_for_testing().empty());

  // Simulate the PDF debouncer expiring while the first distillation is still
  // running.
  task_environment_.FastForwardBy(base::Milliseconds(500));
  ASSERT_FALSE(IsPdfDrawDebouncerRunning());
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // Completing the first distillation should process the queued update and
  // start the next distillation rather than setting kDistillationWithContent
  // and pausing update processing.
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);
  ExpectDistill(1);
  OnAXTreeDistilled(tree_id_, {2});
  Mock::VerifyAndClearExpectations(distiller_);
  page_handler_.FlushForTesting();
  EXPECT_TRUE(model().pending_updates_for_testing().empty());
  EXPECT_TRUE(model().screen2x_distiller_running());
  EXPECT_TRUE(model().selection_node_ids().empty());

  // Complete the second distillation and debounce to verify the selection from
  // the queued update is applied.
  OnAXTreeDistilled(tree_id_, {2, 5});
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();
  EXPECT_EQ(controller().StartNodeId(), 5);
  EXPECT_EQ(controller().EndNodeId(), 5);
  EXPECT_EQ(controller().StartOffset(), 0);
  EXPECT_EQ(controller().EndOffset(), 6);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       ImmersiveMode_OnAXTreeDistilled_WebPageKeepsPendingUpdatesPaused) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  ExpectDistill(1);
  Distill();
  Mock::VerifyAndClearExpectations(distiller_);
  ASSERT_TRUE(model().screen2x_distiller_running());

  // Queue an update that requires distillation while the first distillation is
  // in flight.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.root_id = 1;
  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {2, 3, 4, 5};
  ui::AXNodeData new_node = test::TextNode(/*id=*/5, u"Loaded text");
  update.nodes = {std::move(root), std::move(new_node)};
  ui::AXEvent load_complete;
  load_complete.event_type = ax::mojom::Event::kLoadComplete;
  controller().AccessibilityEventReceived(tree_id_, {std::move(update)},
                                          {load_complete});
  ASSERT_FALSE(model().pending_updates_for_testing().empty());
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // Completing the distillation should set kDistillationWithContent and keep
  // the queued update paused rather than re-distilling while in immersive mode.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  ExpectDistill(0);
  OnAXTreeDistilled(tree_id_, {2});
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
  EXPECT_TRUE(controller().IsUpdateProcessingPaused());
  EXPECT_FALSE(model().pending_updates_for_testing().empty());
}

TEST_F(ReadAnythingAppControllerTest,
       OnAXTreeDistilled_PdfDebouncerRunning_DoesNotSetDistillationState) {
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);

  // Set up a PDF and start the debouncer.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // Call OnAXTreeDistilled. Since the debouncer is running, distillation state
  // should NOT change.
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       OnPdfDebounceFinished_UpdatesDistillationState) {
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);

  // Set up a PDF and start the debouncer.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // Call OnAXTreeDistilled while debouncer is running -> state doesn't change.
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // Now, let the debouncer finish.
  // The distillation state should be updated to kDistillationWithContent.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();
}

TEST_F(
    ReadAnythingAppControllerTest,
    OnAXTreeDistilled_PdfDebouncerRunning_DefersDisplayNodeComputationUntilDebounceFinishes) {
  SendUpdateWithNodes({test::TextNode(/*id=*/2, u"First page."),
                       test::TextNode(/*id=*/3, u"Second page.")});

  // Set up a PDF and start the debouncer.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  ASSERT_TRUE(IsPdfDrawDebouncerRunning());

  // Display nodes aren't computed while the debouncer is running.
  OnAXTreeDistilled(tree_id_, {2, 3});
  EXPECT_TRUE(model().display_node_ids().empty());

  // Display nodes are computed once the debouncer finishes.
  task_environment_.FastForwardBy(base::Milliseconds(500));
  EXPECT_TRUE(model().display_node_ids().contains(2));
  EXPECT_TRUE(model().display_node_ids().contains(3));
}

TEST_F(ReadAnythingAppControllerTest,
       OnPdfDebounceFinished_DistillationRunning_DefersToOnAXTreeDistilled) {
  // Set up a PDF and start the debouncer. This also starts a distillation,
  // which the mock distiller doesn't complete.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  page_handler_.FlushForTesting();
  ASSERT_TRUE(model().screen2x_distiller_running());
  Mock::VerifyAndClearExpectations(&page_handler_);

  // The debouncer finishing mid-distillation doesn't draw the stale model.
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // The result is drawn once distillation completes.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       AccessibilityEventReceived_PdfDistillationRunning_ResetsDebouncer) {
  // Set up a PDF and start the debouncer. This also starts a distillation,
  // which the mock distiller doesn't complete.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  ASSERT_TRUE(model().screen2x_distiller_running());
  task_environment_.FastForwardBy(base::Milliseconds(500));
  ASSERT_FALSE(IsPdfDrawDebouncerRunning());

  // An update queued behind the running distillation restarts the debouncer.
  ui::AXNodeData node;
  node.id = 2;
  SendUpdateWithNodes({std::move(node)});
  EXPECT_FALSE(model().pending_updates_for_testing().empty());
  EXPECT_TRUE(IsPdfDrawDebouncerRunning());

  // An empty result isn't drawn before the queued update is processed.
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);
  OnAXTreeDistilled(tree_id_, {});
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_StartsDebouncerIfHidden) {
  // Close Reading Mode.
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);

  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  page_handler_.FlushForTesting();

  // The debouncer SHOULD be running.
  EXPECT_TRUE(IsPdfDrawDebouncerRunning());

  // Since it is hidden, when the debouncer fires, it should not draw or change
  // state.
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       OnPdfDebounceFinished_DoesNotDrawOrUpdateStateIfHidden) {
  // Reading Mode is shown (see SetUp()).
  ASSERT_TRUE(model().is_shown());

  static constexpr ui::AXNodeID kId = 4;
  ui::AXNodeData node;
  node.id = kId;
  SendUpdateWithNodes({std::move(node)});
  model().Reset({kId});
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);

  // Set up a PDF and start the debouncer.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // Close Reading Mode while distilling, which logs the distillation status.
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(
          read_anything::mojom::DistillationStatus::kStillRunning, testing::_));
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  // Distillation state should not be changed by OnPdfDebounceFinished if
  // hidden.
  EXPECT_CALL(
      page_handler_,
      OnDistillationStateChanged(
          read_anything::mojom::ReadAnythingDistillationState::kNotAttempted))
      .Times(1);
  controller().SetDistillationState(
      read_anything::mojom::ReadAnythingDistillationState::kNotAttempted);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // We expect NO calls to OnDistillationStateChanged when the timer fires.
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);

  // Fast forward to trigger the debouncer.
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();

  // Verification: The display nodes should still be empty (Draw wasn't called)
  // and the distillation state remains kNotAttempted.
  EXPECT_FALSE(model().display_node_ids().contains(kId));
  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::kNotAttempted);
}

class ReadAnythingAppControllerReadabilityTest
    : public ReadAnythingAppControllerTest {
 public:
  ReadAnythingAppControllerReadabilityTest() = default;
  ~ReadAnythingAppControllerReadabilityTest() override = default;

  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        {features::kReadAnythingWithReadability}, {});

    testing::Test::SetUp();
    SetUpIsolate();

    // Set the page handler for testing.
    controller_->page_handler_.reset();
    controller_->page_handler_.Bind(page_handler_.BindNewPipeAndPassRemote());
    EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(page_handler_, AckReadingModeHidden())
        .Times(testing::AnyNumber());

    // Set distiller for testing.
    auto distiller = std::make_unique<MockAXTreeDistiller>(nullptr);
    distiller_ = distiller.get();
    controller_->distiller_ = std::move(distiller);

    // Create a tree id and tell the controller it's the active one.
    tree_id_ = ui::AXTreeID::CreateNewAXTreeID();
    std::unique_ptr<ui::AXTreeUpdate> snapshot = test::CreateInitialUpdate();
    test::SetUpdateTreeID(snapshot.get(), tree_id_);
    AccessibilityEventReceived({*snapshot});
    controller().OnReadingModeShown(
        read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
        read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
    controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                         /*is_pdf=*/false);
    // Stop the distillation status logging timer started during setup to
    // prevent it from firing or logging during test cases.
    controller_->distillation_status_logging_delay_timer_.Stop();
    controller_->has_logged_distillation_status_ = false;
  }

 protected:
  static constexpr ui::AXNodeID kArticleId = 2;
  static constexpr ui::AXNodeID kSidebarId = 3;

  // Creates a page with an article paragraph and a sidebar, and distills only
  // the article paragraph with Readability. Call `MapRenderedReadabilityText()`
  // to simulate the WebUI finishing text mapping.
  void SetUpReadabilityArticlePage() {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_id_);
    ui::AXNodeData root = test::GenericContainerNode(1);
    ui::AXNodeData article =
        test::TextNode(kArticleId, u"This is the article paragraph text.");
    ui::AXNodeData sidebar =
        test::TextNode(kSidebarId, u"Unrelated sidebar text.");
    root.child_ids = {article.id, sidebar.id};
    update.root_id = root.id;
    update.nodes = {root, article, sidebar};
    AccessibilityEventReceived({update});

    controller().OnReadabilityDistillationStateChanged(
        read_anything::mojom::ReadAnythingDistillationState::
            kDistillationWithContent);
    controller().UpdateContent("Title",
                               "<p>This is the article paragraph text.</p>");
  }

  // Simulates the WebUI reporting the rendered text blocks for the article set
  // up in `SetUpReadabilityArticlePage()`, triggering AXTree mapping.
  void MapRenderedReadabilityText() {
    controller().OnRenderedTextBlocksAvailable(
        {u"Title", u"This is the article paragraph text."});
  }

  // Makes a new tree active with its Readability content already drawn, so
  // tree updates and rendered text blocks trigger mapping. Returns the new
  // tree's ID.
  ui::AXTreeID SetUpTreeForReadabilityMapping() {
    ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
    controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId,
                                         /*is_pdf=*/false);
    controller().OnReadabilityDistillationStateChanged(
        read_anything::mojom::ReadAnythingDistillationState::
            kDistillationWithContent);
    return tree_id;
  }

  // Sends a tree whose root is a single text node with `text`.
  void SendTextTree(ui::AXTreeID tree_id,
                    const std::u16string& text,
                    bool loaded = false) {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_id);
    update.tree_data.loaded = loaded;
    update.root_id = 1;
    update.nodes = {test::TextNode(1, text)};
    AccessibilityEventReceived({update});
  }
};

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_WithContent_ReadabilityUsed) {
  EXPECT_CALL(*distiller_, Distill).Times(0);

  controller().UpdateContent("Title", "Some valid content");

  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);

  EXPECT_TRUE(model().readability_distillation_complete_for_current_tree());
  EXPECT_TRUE(model().readability_content_drawn());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_EmptyContent_Screen2xUsed) {
  Mock::VerifyAndClearExpectations(distiller_);
  Mock::VerifyAndClearExpectations(&page_handler_);

  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_))
      .Times(testing::AnyNumber());

  EXPECT_CALL(*distiller_, Distill).Times(1);

  controller().UpdateContent("Title", "");

  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);

  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_FALSE(model().readability_content_drawn());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_UpdatesReadabilityContentDrawn) {
  EXPECT_FALSE(model().readability_content_drawn());

  controller().UpdateContent("Title", "Some valid content");
  EXPECT_TRUE(model().readability_content_drawn());

  controller().UpdateContent("Title", "");
  EXPECT_FALSE(model().readability_content_drawn());

  controller().UpdateContent("Title", "Some valid content");
  EXPECT_TRUE(model().readability_content_drawn());

  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  EXPECT_FALSE(model().readability_content_drawn());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnActiveAXTreeIDChanged_BeforeFirstAXUpdate_ExposesUkmSourceId) {
  // The browser announces a page's tree and UKM source ID before the tree's
  // first accessibility update. Readability doesn't wait for that update, so
  // its content can arrive first.
  const ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  const ukm::SourceId source_id = ukm::AssignNewSourceId();
  controller().OnActiveAXTreeIDChanged(tree_id, source_id, /*is_pdf=*/false);
  controller().UpdateContent("Title", "<p>Body</p>");

  EXPECT_FALSE(model().ContainsActiveTree());
  EXPECT_EQ(model().GetUkmSourceId(), source_id);

  using Distillation = ukm::builders::Accessibility_ReadAnything_Distillation;
  const auto entries =
      test_ukm_recorder_->GetEntriesByName(Distillation::kEntryName);
  ASSERT_THAT(entries, SizeIs(1));
  EXPECT_EQ(entries[0]->source_id, source_id);
  test_ukm_recorder_->ExpectEntryMetric(
      entries[0], Distillation::kDistillationStatusName,
      static_cast<int>(read_anything::mojom::DistillationStatus::kSuccess));
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_ResetsSelectionMode) {
  model().set_side_panel_distillation_mode_for_testing(
      ReadAnythingAppModel::SidePanelDistillationMode::kSelection);

  controller().UpdateContent("Title", "Some valid content");

  EXPECT_FALSE(controller().IsInSelectionMode());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       PostProcessSelection_DefersUntilRenderedTextIsMapped) {
  SetUpReadabilityArticlePage();

  // Until the rendered Readability text is mapped to the AXTree, we can't tell
  // whether the selection is inside or outside the article, so keep it pending.
  SetMainPageSelection(kSidebarId, 0, kSidebarId, 5);
  EXPECT_FALSE(controller().IsInSelectionMode());
  EXPECT_TRUE(model().requires_post_process_selection());

  // Once mapping finishes, the pending selection is processed and enters
  // selection mode because the sidebar is outside the distilled article.
  MapRenderedReadabilityText();
  EXPECT_TRUE(controller().IsInSelectionMode());
  EXPECT_TRUE(model().selection_node_ids().contains(kSidebarId));
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       PostProcessSelection_LeavingSelectionMode_RedrawsReadabilityContent) {
  SetUpReadabilityArticlePage();
  MapRenderedReadabilityText();

  // Add a link node to the tree so anchor extraction has an anchor to collect.
  ui::AXTreeUpdate link_update;
  test::SetUpdateTreeID(&link_update, tree_id_);
  ui::AXNodeData root = test::GenericContainerNode(1);
  ui::AXNodeData article =
      test::TextNode(kArticleId, u"This is the article paragraph text.");
  ui::AXNodeData sidebar =
      test::TextNode(kSidebarId, u"Unrelated sidebar text.");
  ui::AXNodeData link;
  link.id = 4;
  link.role = ax::mojom::Role::kLink;
  link.SetName("Example link");
  link.AddStringAttribute(ax::mojom::StringAttribute::kUrl,
                          "https://www.google.com");
  root.child_ids = {article.id, sidebar.id, link.id};
  link_update.root_id = root.id;
  link_update.nodes = {root, article, sidebar, link};
  AccessibilityEventReceived({link_update});

  SetMainPageSelection(kSidebarId, 0, kSidebarId, 5);
  ASSERT_TRUE(controller().IsInSelectionMode());
  // While in selection mode, the selected content is rendered from the AXTree.
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  model().ResetAXTreeAnchors();
  ASSERT_TRUE(model().ax_tree_anchors().empty());

  // Clearing the selection exits selection mode, redraws the Readability
  // article, restarts text mapping, and re-extracts anchors.
  SetMainPageSelection(kSidebarId, 0, kSidebarId, 0);
  EXPECT_FALSE(controller().IsInSelectionMode());
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_TRUE(model().is_readability_mapping_in_progress());
  EXPECT_FALSE(model().ax_tree_anchors().empty());
}

TEST_F(
    ReadAnythingAppControllerReadabilityTest,
    PostProcessSelection_ReopeningImmersiveAfterSelectionMode_ProcessesSelection) {
  SetUpReadabilityArticlePage();
  MapRenderedReadabilityText();

  // 1. Select text outside the article while hidden and open Immersive Mode in
  // selection mode. `Draw()` sets `current_content_distillation_method` to
  // `kScreen2x`, while `next_distillation_method` remains `kReadability`.
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  SetMainPageSelection(kSidebarId, 0, kSidebarId, 5);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  ASSERT_TRUE(controller().IsInSelectionMode());
  ASSERT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_TRUE(model().should_apply_accessibility_updates_for_readability());

  // 2. Close Immersive Mode, clear the selection on the main page, and reopen
  // Immersive Mode. Because `next_distillation_method` is still `kReadability`,
  // the selection update is applied via the Readability path and processed on
  // reopen rather than getting stuck queued.
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  SetMainPageSelection(kSidebarId, 0, kSidebarId, 0);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_FALSE(controller().IsInSelectionMode());
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       PostProcessSelection_WhileHidden_DefersUntilShown) {
  SetUpReadabilityArticlePage();
  MapRenderedReadabilityText();

  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  SetMainPageSelection(kSidebarId, 0, kSidebarId, 5);

  // Because the side panel cannot be redrawn while hidden, the selection
  // stays pending.
  EXPECT_FALSE(controller().IsInSelectionMode());
  EXPECT_TRUE(model().requires_post_process_selection());
  EXPECT_FALSE(model().has_selection());

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(controller().IsInSelectionMode());
  EXPECT_TRUE(model().has_selection());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       PostProcessSelection_WhileHidden_DefersUntilShownInImmersive) {
  SetUpReadabilityArticlePage();
  MapRenderedReadabilityText();

  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  SetMainPageSelection(kSidebarId, 0, kSidebarId, 5);

  EXPECT_FALSE(controller().IsInSelectionMode());
  EXPECT_TRUE(model().requires_post_process_selection());
  EXPECT_FALSE(model().has_selection());

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_TRUE(controller().IsInSelectionMode());
  EXPECT_FALSE(model().requires_post_process_selection());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_SpeechPlaying_DefersDistillation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kReadAnythingWithReadability,
                                        features::kReadAnythingImprovedUi},
                                       {});

  model().set_requires_readability_distillation(false);
  read_aloud_model().SetSpeechPlaying(true);

  controller().UpdateContent("Title", "Some valid content");

  EXPECT_TRUE(model().requires_readability_distillation());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_SpeechNotPlaying_DoesNotDeferDistillation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kReadAnythingWithReadability,
                                        features::kReadAnythingImprovedUi},
                                       {});

  model().set_requires_readability_distillation(false);
  read_aloud_model().SetSpeechPlaying(false);

  controller().UpdateContent("Title", "Some valid content");

  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_EmptyContentNoTree_SkipsDistillationAttempt) {
  Mock::VerifyAndClearExpectations(distiller_);

  // Destroy existing tree created in Setup().
  controller().OnAXTreeDestroyed(tree_id_);

  ASSERT_FALSE(model().ContainsActiveTree());

  EXPECT_CALL(*distiller_, Distill).Times(0);
  controller().UpdateContent("", "");

  EXPECT_TRUE(model().requires_distillation());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_EmptyContentWithTree_DoesDistillationAttempt) {
  Mock::VerifyAndClearExpectations(distiller_);

  // There's already an Active tree from Setup() so we don't need to create it.
  ASSERT_TRUE(model().ContainsActiveTree());

  EXPECT_CALL(*distiller_, Distill).Times(1);

  controller().UpdateContent("", "");

  EXPECT_FALSE(model().requires_distillation());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnNoTextContent_ReadabilityContentDrawn_FallsBackToScreen2x) {
  // Readability returns HTML with text, but the WebUI then reports that none of
  // it is visible (e.g. it was removed by the sanitizer).
  SetUpReadabilityArticlePage();
  ASSERT_TRUE(model().readability_content_drawn());
  ASSERT_TRUE(model().is_readability_mapping_in_progress());

  Mock::VerifyAndClearExpectations(distiller_);
  EXPECT_CALL(*distiller_, Distill).Times(1);

  controller().OnNoTextContent();

  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  // The current method is only updated once the Screen2x content is drawn.
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_FALSE(model().readability_content_drawn());
  EXPECT_FALSE(model().requires_readability_distillation());
  EXPECT_FALSE(model().requires_distillation());
  // Mapping won't complete for the discarded Readability content, so it's
  // cleared to avoid dropping side panel selection collapses on the Screen2x
  // content.
  EXPECT_FALSE(model().is_readability_mapping_in_progress());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnNoTextContent_InSelectionMode_DoesNotFallBack) {
  SetUpReadabilityArticlePage();
  MapRenderedReadabilityText();

  // Selections on Readability pages are drawn from the AXTree, so an empty
  // selection is reported through the Screen2x path.
  SetMainPageSelection(kSidebarId, 0, kSidebarId, 5);
  ASSERT_TRUE(controller().IsInSelectionMode());
  ASSERT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  Mock::VerifyAndClearExpectations(distiller_);
  EXPECT_CALL(*distiller_, Distill).Times(0);

  controller().OnNoTextContent();

  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_TRUE(model().readability_content_drawn());
  EXPECT_FALSE(model().requires_distillation());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnNoTextContent_Screen2xContent_RedistillsWithScreen2x) {
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  model().set_current_content_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  Mock::VerifyAndClearExpectations(distiller_);
  EXPECT_CALL(*distiller_, Distill).Times(1);

  controller().OnNoTextContent();

  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_FALSE(model().requires_distillation());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnActiveAXTreeIDChanged_ResetsDistillationMethod) {
  // Simulate a failure on the first page switching to Screen2x.
  model().set_current_content_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);

  // Navigate to a new tree.
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);

  // Every new navigation should start with the preferred method (Readability in
  // this test suite).
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       PhraseHighlightingEnabled_StillUsesReadability) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kReadAnythingWithReadability,
       features::kReadAnythingReadAloudPhraseHighlighting},
      {});

  EXPECT_TRUE(controller().IsReadabilityEnabled());

  model().set_current_content_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnActiveAXTreeIDChanged_UsesScreen2xForPDF) {
  // Simulate default method is readability.
  model().set_current_content_distillation_method(
      read_anything::mojom::DistillationMethod::kReadability);

  // Navigate to a new tree.
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  // Every new navigation should set screen2x as distillation method if page is
  // PDF.
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnDistilled_Readability_LogsMetric) {
  base::HistogramTester histogram_tester;
  const int word_count = 100;
  // Ensure we are using Readability.
  model().set_current_content_distillation_method(
      read_anything::mojom::DistillationMethod::kReadability);

  controller().OnDistilled(word_count);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.WordsDistilledByReadability", word_count, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.WordsDistilledOnNewPage", word_count, 1);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       IsUpdateProcessingPaused_WhenReadabilityIsNext) {
  // Navigate to a new tree.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  controller().SetDistillationState(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);

  // Distillation should be in progress because Readability is the default.
  EXPECT_TRUE(controller().IsUpdateProcessingPaused());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       IsUpdateProcessingPaused_WhenScreen2xIsNext) {
  // Set distillation state to in progress.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  controller().SetDistillationState(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);

  // Set next distillation method to Screen2x.
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);

  // Distillation state check should be skipped for Screen2x.
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       AccessibilityUpdatesApplied_WhenReadabilityIsActive) {
  // Set conditions to process the AX Tree
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  controller().SetDistillationState(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);

  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData root;
  root.id = 1;

  // Create AXTree updates
  static constexpr ui::AXNodeID kTargetNodeId = 300;
  ui::AXNodeData new_node = test::TextNode(kTargetNodeId, u"Child Node");
  root.child_ids = {kTargetNodeId};
  update.nodes = {std::move(root), std::move(new_node)};

  // Validate that the new node doesn't exist before the update
  ASSERT_EQ(model().GetAXNode(kTargetNodeId), nullptr);

  // Validate that updates are applied
  AccessibilityEventReceived({std::move(update)});
  ui::AXNode* applied_node = model().GetAXNode(kTargetNodeId);
  ASSERT_NE(applied_node, nullptr);
  EXPECT_EQ(controller().GetTextContent(kTargetNodeId), u"Child Node");
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       AccessibilityUpdatesApplied_WhenReadabilityContentIsShown) {
  // Set conditions to process the AX Tree
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  controller().SetDistillationState(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);

  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData root;
  root.id = 1;

  // Create AXTree updates
  static constexpr ui::AXNodeID kTargetNodeId = 300;
  ui::AXNodeData new_node = test::TextNode(kTargetNodeId, u"Child Node");
  root.child_ids = {kTargetNodeId};
  update.nodes = {std::move(root), std::move(new_node)};

  // Validate that the new node doesn't exist before the update
  ASSERT_EQ(model().GetAXNode(kTargetNodeId), nullptr);

  // Validate that updates are applied
  AccessibilityEventReceived({std::move(update)});
  ui::AXNode* applied_node = model().GetAXNode(kTargetNodeId);
  ASSERT_NE(applied_node, nullptr);
  EXPECT_EQ(controller().GetTextContent(kTargetNodeId), u"Child Node");
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       CurrentContentDistillationMethod_Screen2x_UpdatesUntilDrawn) {
  // Mock Readability content being the current_distillation_method, and
  // Screen2x being the next distillation method (e.g., after fallback).
  model().set_current_content_distillation_method(
      read_anything::mojom::DistillationMethod::kReadability);
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);

  // Start speech to pause updates.
  read_aloud_model().SetSpeechPlaying(true);
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // Trigger Screen2x distillation completion.
  controller().OnAXTreeDistilled(tree_id_, {1});

  // Readability should still be the current distillation method because Draw()
  // was blocked.
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);

  // Stop speech. Now that speech has stopped, the queued Screen2x distillation
  // is triggered.
  EXPECT_CALL(*distiller_, Distill).Times(1);
  controller().OnIsSpeechActiveChanged(false);

  // Once distillation finishes and Draw() is called, the method should update.
  controller().OnAXTreeDistilled(tree_id_, {1});
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       AccessibilityReceivedAfterDistillingOnSameTree_DoesNotCrash) {
  std::vector<int> child_ids = SendSimpleUpdateAndGetChildIds();
  std::vector<ui::AXTreeUpdate> updates =
      test::CreateSimpleUpdateList(child_ids, tree_id_);

  // Send update 0, which starts distillation because of the load complete.
  ExpectDistill(1);
  ui::AXEvent load_complete(1, ax::mojom::Event::kLoadComplete);
  AccessibilityEventReceived({std::move(updates[0])},
                             {std::move(load_complete)});
  Mock::VerifyAndClearExpectations(distiller_);

  // Send update 1. Since there's no event (generated or not) which triggers
  // distllation, we have no calls.
  ExpectDistill(0);
  AccessibilityEventReceived({std::move(updates[1])});
  Mock::VerifyAndClearExpectations(distiller_);

  // Ensure that there are no crashes after an accessibility event is received
  // immediately after distilling.
  ExpectDistill(0);
  OnAXTreeDistilled(tree_id_, {1});
  model().set_screen2x_distiller_running(true);
  AccessibilityEventReceived({std::move(updates[2])});
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       SelectionNodeIdsContains_SelectionAndNearbyNodes) {
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 2;
  update.tree_data.sel_focus_object_id = 3;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_focus_offset = 0;
  update.tree_data.sel_is_backward = false;

  AccessibilityEventReceived({std::move(update)});
  EXPECT_TRUE(model().selection_node_ids().contains(1));
  EXPECT_TRUE(model().selection_node_ids().contains(2));
  EXPECT_TRUE(model().selection_node_ids().contains(3));
  EXPECT_TRUE(model().selection_node_ids().contains(4));
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       SelectionNodeIdsContains_BackwardSelectionAndNearbyNodes) {
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 3;
  update.tree_data.sel_focus_object_id = 2;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_focus_offset = 0;
  update.tree_data.sel_is_backward = true;
  AccessibilityEventReceived({std::move(update)});
  EXPECT_TRUE(model().selection_node_ids().contains(1));
  EXPECT_TRUE(model().selection_node_ids().contains(2));
  EXPECT_TRUE(model().selection_node_ids().contains(3));
  EXPECT_TRUE(model().selection_node_ids().contains(4));
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DisplayNodeIdsContains_ContentNodes) {
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node;
  node.id = 3;
  update.nodes = {std::move(node)};
  // This update says the page loaded. When the controller receives it in
  // AccessibilityEventReceived, it will re-distill the tree. This is an
  // example of a non-generated event.
  ExpectDistill(1);
  ui::AXEvent load_complete(0, ax::mojom::Event::kLoadComplete);
  AccessibilityEventReceived({std::move(update)}, {std::move(load_complete)});
  OnAXTreeDistilled(tree_id_, {3});
  EXPECT_TRUE(model().display_node_ids().contains(1));
  EXPECT_FALSE(model().display_node_ids().contains(2));
  EXPECT_TRUE(model().display_node_ids().contains(3));
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationInProgress_TreeUpdateReceivedOnActiveTree) {
  std::vector<int> child_ids = SendSimpleUpdateAndGetChildIds();
  std::vector<ui::AXTreeUpdate> updates =
      test::CreateSimpleUpdateList(child_ids, tree_id_);

  // Send update 0. Data gets unserialized.
  ExpectDistill(0);
  AccessibilityEventReceived({std::move(updates[0])});
  EXPECT_EQ(u"2345", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Send update 1. This triggers distillation via a non-generated event. The
  // data is also unserialized.
  ExpectDistill(1);
  ui::AXEvent load_complete_1(1, ax::mojom::Event::kLoadComplete);
  AccessibilityEventReceived({std::move(updates[1])},
                             {std::move(load_complete_1)});
  EXPECT_EQ(u"23456", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Send update 2. Distillation is still in progress; we get a non-generated
  // event. This does not result in distillation (yet). The data is not
  // unserialized.
  ExpectDistill(0);
  ui::AXEvent load_complete_2(2, ax::mojom::Event::kLoadComplete);
  AccessibilityEventReceived({std::move(updates[2])},
                             {std::move(load_complete_2)});
  EXPECT_EQ(u"23456", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Complete distillation. The queued up tree update gets unserialized; we also
  // request distillation (deferred from above) with state
  // `requires_distillation_` from the model.
  ExpectDistill(1);
  OnAXTreeDistilled(tree_id_, {1});
  EXPECT_EQ(u"234567", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       SpeechPlaying_TreeUpdateReceivedOnActiveTree) {
  std::vector<int> child_ids = SendSimpleUpdateAndGetChildIds();
  std::vector<ui::AXTreeUpdate> updates =
      test::CreateSimpleUpdateList(child_ids, tree_id_);

  // Send update 0. Data gets unserialized.
  ExpectDistill(0);
  AccessibilityEventReceived({std::move(updates[0])});
  EXPECT_EQ(u"2345", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Send update 1. This triggers distillation via a non-generated event. The
  // data is also unserialized.
  ExpectDistill(1);
  ui::AXEvent load_complete_1(1, ax::mojom::Event::kLoadComplete);
  AccessibilityEventReceived({std::move(updates[1])},
                             {std::move(load_complete_1)});
  EXPECT_EQ(u"23456", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Send update 2. Distillation is still in progress; we get a non-generated
  // event. This does not result in distillation (yet). The data is not
  // unserialized. Speech starts playing
  ExpectDistill(0);
  ui::AXEvent load_complete_2(2, ax::mojom::Event::kLoadComplete);
  controller().OnIsSpeechActiveChanged(/*is_speech_active=*/true);
  AccessibilityEventReceived({std::move(updates[2])},
                             {std::move(load_complete_2)});
  EXPECT_EQ(u"23456", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Complete distillation with speech still playing. This does not result in
  // distillation (yet). The data is not unserialized
  ExpectDistill(0);
  OnAXTreeDistilled(tree_id_, {1});
  EXPECT_EQ(u"23456", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Speech stops. We request distillation (deferred from above).
  // The queued up tree updates ProcessPendingUpdatesIfAllowed immediately.
  ExpectDistill(1);
  controller().OnIsSpeechActiveChanged(/*is_speech_active=*/false);
  EXPECT_EQ(u"234567", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationInProgress_ActiveTreeIDChanges) {
  // Create a couple of updates which add additional nodes to the tree.
  std::vector<int> child_ids = {2, 3, 4};
  std::vector<ui::AXTreeUpdate> updates =
      test::CreateSimpleUpdateList(child_ids, tree_id_);

  ExpectDistill(0);
  AccessibilityEventReceived({std::move(updates[0])});
  Mock::VerifyAndClearExpectations(distiller_);

  ExpectDistill(1);
  ui::AXEvent load_complete(1, ax::mojom::Event::kLoadComplete);
  AccessibilityEventReceived({std::move(updates[1])},
                             {std::move(load_complete)});
  Mock::VerifyAndClearExpectations(distiller_);

  ExpectDistill(0);
  AccessibilityEventReceived({std::move(updates[2])});
  EXPECT_EQ(u"56", controller().GetTextContent(1));
  Mock::VerifyAndClearExpectations(distiller_);

  // Calling OnActiveAXTreeID updates the active AXTreeID.
  ui::AXTreeID tree_id_2 = ui::AXTreeID::CreateNewAXTreeID();
  ExpectDistill(0);
  ASSERT_EQ(tree_id_, model().active_tree_id());
  controller().OnActiveAXTreeIDChanged(tree_id_2, ukm::kInvalidSourceId, false);
  ASSERT_EQ(tree_id_2, model().active_tree_id());
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnLinkClicked_DistillationInProgress) {
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, new_tree_id);
  ui::AXNodeData node;
  node.id = 1;
  update.root_id = node.id;
  update.nodes = {std::move(node)};
  AccessibilityEventReceived({std::move(update)});

  ExpectDistill(1);
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       false);
  Mock::VerifyAndClearExpectations(distiller_);

  // If distillation is in progress, OnLinkClicked should not be called.
  EXPECT_CALL(page_handler_, OnLinkClicked).Times(0);
  controller().OnLinkClicked(2);
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       SetLanguageCode_EmptyCode_SetsRootLanguageOnceAvailable) {
  ASSERT_EQ(controller().GetLanguageCodeForSpeech(), "en");

  ui::AXTreeUpdate update;
  ui::AXTreeID id_1 = ui::AXTreeID::CreateNewAXTreeID();
  test::SetUpdateTreeID(&update, id_1);
  update.root_id = 1;

  ui::AXNodeData node;
  node.id = 1;
  node.AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "yue");
  update.nodes = {std::move(node)};
  AccessibilityEventReceived({std::move(update)});
  OnAXTreeDistilled(tree_id_, {1});

  ExpectDistill(1);
  controller().SetLanguageForTesting("");
  controller().OnActiveAXTreeIDChanged(id_1, ukm::kInvalidSourceId, false);
  ASSERT_EQ(controller().GetLanguageCodeForSpeech(), "yue");
}

TEST_F(ReadAnythingAppControllerScreen2xTest, DisplayNodes_WithMultipleTrees) {
  // Set up a parent tree and a child tree, where the child tree represents an
  // ad. The ad content should not be displayed in reading mode.
  std::u16string sentence1 = u"Trials and tribulations, I\'ve had my share. ";
  std::u16string sentence2 = u"There ain\'t nothing gonna stop me now. ";
  std::u16string sentence3 = u"\'Cause I\'m almost there. ";
  std::u16string ad_break = u"Click here to learn more! ";

  ui::AXNodeData static_text1 = test::TextNode(kId1, sentence1);
  ui::AXNodeData static_text2 = test::TextNode(kId2, sentence2);
  ui::AXNodeData static_text3 = test::TextNode(kId3, sentence3);
  // This should have the same id as one of the other text nodes.
  ui::AXNodeData static_text_with_duplicate_id = test::TextNode(kId2, ad_break);

  ui::AXNodeData ad_child_node;
  static constexpr ui::AXNodeID kAdChildNodeId = 333;
  ad_child_node.id = kAdChildNodeId;
  ui::AXNodeData ad_child_root;

  ui::AXTreeID ad_child_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeUpdate ad_child_update;
  test::SetUpdateTreeID(&ad_child_update, ad_child_tree_id);
  static constexpr ui::AXNodeID kAdChildRootId = 150;
  ad_child_root.id = kAdChildRootId;
  ad_child_root.child_ids = {kId2};
  ad_child_update.root_id = ad_child_root.id;
  ad_child_update.nodes = {std::move(ad_child_root),
                           std::move(static_text_with_duplicate_id)};
  ad_child_node.AddChildTreeId(ad_child_tree_id);

  ui::AXTreeID parent_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeUpdate parent_update;
  test::SetUpdateTreeID(&parent_update, parent_tree_id);
  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {kId1, ad_child_node.id, kId2, kId3};

  ad_child_update.tree_data.parent_tree_id = parent_tree_id;

  parent_update.root_id = root.id;
  parent_update.nodes = {std::move(root), std::move(static_text1),
                         std::move(ad_child_node), std::move(static_text2),
                         std::move(static_text3)};
  controller().OnActiveAXTreeIDChanged(ad_child_tree_id, ukm::kInvalidSourceId,
                                       false);
  AccessibilityEventReceived({std::move(ad_child_update)});
  controller().OnActiveAXTreeIDChanged(parent_tree_id, ukm::kInvalidSourceId,
                                       false);
  AccessibilityEventReceived({std::move(parent_update)});
  OnAXTreeDistilled(parent_tree_id, {kId1, ad_child_node.id, kId2, kId3});

  // Check the display nodes.
  const auto& display_node_ids = model().display_node_ids();
  EXPECT_TRUE(display_node_ids.contains(kId1));
  EXPECT_TRUE(display_node_ids.contains(kId2));
  EXPECT_TRUE(display_node_ids.contains(kId3));

  // The ad content from the child tree should not be in the display nodes.
  EXPECT_FALSE(display_node_ids.contains(kAdChildNodeId));
  EXPECT_FALSE(display_node_ids.contains(kAdChildRootId));

  // The text content for the duplicate id returns the actual content, not the
  // ad content.
  EXPECT_EQ(sentence2, controller().GetTextContent(kId2));
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnStringAttributeChanged_ImageSrcChange_RequestsImageData) {
  // Create an image node with a placeholder "data:" URL, mimicking a
  // lazy-loaded image.
  static constexpr ui::AXNodeID kImageNodeId = 2;
  std::string placeholder_src = "data:image/svg+xml,...";
  ui::AXNodeData image_node = test::ImageNode(kImageNodeId, placeholder_src);
  SendUpdateAndDistillNodes({std::move(image_node)});

  // Now update with the actual image url.
  std::string final_src = "https://example.com/real_image.png";
  ui::AXNodeData updated_image_node = test::ImageNode(kImageNodeId, final_src);
  SendUpdateAndDistillNodes({std::move(updated_image_node)});

  EXPECT_CALL(page_handler_, OnImageDataRequested(tree_id_, kImageNodeId))
      .Times(2);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnActiveAXTreeIDChanged_SendsDistilledWordCount) {
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  const int word_count = 1234;

  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, word_count))
      .Times(1);

  controller().OnDistilled(word_count);
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);
  // This delay should match `kDistillationLoggingDelayMs`.
  task_environment_.FastForwardBy(base::Seconds(5));
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       Screen2xDistillationStatus_LogsIfClosedBeforeTimer) {
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  const int word_count = 1234;

  // OnDistillationStatus should be called exactly once.
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, word_count))
      .Times(1);

  controller().OnDistilled(word_count);
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  // Close Reading Mode before the timer finishes.
  CloseReadingMode();
}

TEST_F(ReadAnythingAppControllerScreen2xTest, Draw_RecomputeDisplayNodes) {
  ui::AXNodeData node;
  node.id = 4;

  // This update changes the structure of the tree. When the controller receives
  // it in AccessibilityEventReceived, it will re-distill the tree.
  SendUpdateWithNodes({std::move(node)});
  model().Reset({3, 4});
  controller().Draw(/* recompute_display_nodes= */ true);

  EXPECT_TRUE(model().display_node_ids().contains(1));
  EXPECT_FALSE(model().display_node_ids().contains(2));
  EXPECT_TRUE(model().display_node_ids().contains(3));
  EXPECT_TRUE(model().display_node_ids().contains(4));
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       GetChildren_NoSelectionOrContentNodes) {
  ui::AXNodeData node;
  node.id = 3;
  node.role = ax::mojom::Role::kNone;
  SendUpdateWithNodes({std::move(node)});
  OnAXTreeDistilled(tree_id_, {});
  EXPECT_EQ(0u, controller().GetChildren(1).size());
  EXPECT_EQ(0u, controller().GetChildren(2).size());
  EXPECT_EQ(0u, controller().GetChildren(3).size());
  EXPECT_EQ(0u, controller().GetChildren(4).size());
}

TEST_F(ReadAnythingAppControllerScreen2xTest, GetChildren_WithContentNodes) {
  ui::AXNodeData node;
  node.id = 3;
  node.role = ax::mojom::Role::kNone;
  SendUpdateWithNodes({std::move(node)});
  OnAXTreeDistilled(tree_id_, {1, 2, 3, 4});
  EXPECT_EQ(2u, controller().GetChildren(1).size());
  EXPECT_EQ(0u, controller().GetChildren(2).size());
  EXPECT_EQ(0u, controller().GetChildren(3).size());
  EXPECT_EQ(0u, controller().GetChildren(4).size());

  EXPECT_EQ(2, controller().GetChildren(1)[0]);
  EXPECT_EQ(4, controller().GetChildren(1)[1]);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       GetChildren_WithSelection_ContainsNearbyNodes) {
  // Create selection from node 3-4.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 3;
  update.tree_data.sel_focus_object_id = 4;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_focus_offset = 0;
  update.tree_data.sel_is_backward = false;
  AccessibilityEventReceived({std::move(update)});
  EXPECT_EQ(3u, controller().GetChildren(1).size());
  EXPECT_EQ(0u, controller().GetChildren(2).size());
  EXPECT_EQ(0u, controller().GetChildren(3).size());
  EXPECT_EQ(0u, controller().GetChildren(4).size());

  EXPECT_EQ(2, controller().GetChildren(1)[0]);
  EXPECT_EQ(3, controller().GetChildren(1)[1]);
  EXPECT_EQ(4, controller().GetChildren(1)[2]);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       GetChildren_WithBackwardSelection_ContainsNearbyNodes) {
  // Create backward selection from node 4-3.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 4;
  update.tree_data.sel_focus_object_id = 3;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_focus_offset = 0;
  update.tree_data.sel_is_backward = true;
  AccessibilityEventReceived({std::move(update)});
  EXPECT_EQ(3u, controller().GetChildren(1).size());
  EXPECT_EQ(0u, controller().GetChildren(2).size());
  EXPECT_EQ(0u, controller().GetChildren(3).size());
  EXPECT_EQ(0u, controller().GetChildren(4).size());

  EXPECT_EQ(2, controller().GetChildren(1)[0]);
  EXPECT_EQ(3, controller().GetChildren(1)[1]);
  EXPECT_EQ(4, controller().GetChildren(1)[2]);
}

TEST_F(ReadAnythingAppControllerTest, Draw_DebouncesForPdf) {
  static constexpr ui::AXNodeID kId = 4;
  ui::AXNodeData node;
  node.id = kId;
  SendUpdateWithNodes({std::move(node)});
  model().Reset({kId});

  // Change to a PDF to start the debouncer.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  // Calling Draw while the debouncer is running should do nothing.
  controller().Draw(/* recompute_display_nodes= */ true);
  EXPECT_FALSE(model().display_node_ids().contains(kId));

  // Fast forward to let the debouncer finish.
  task_environment_.FastForwardBy(base::Milliseconds(500));

  // Now calling Draw should succeed.
  controller().Draw(/* recompute_display_nodes= */ true);
  EXPECT_TRUE(model().display_node_ids().contains(kId));
}

TEST_F(ReadAnythingAppControllerTest, ProcessModelUpdates_ResetsPdfDebouncer) {
  static constexpr ui::AXNodeID kId = 4;
  ui::AXNodeData node;
  node.id = kId;
  SendUpdateWithNodes({std::move(node)});
  model().Reset({kId});

  // Change to a PDF to start the debouncer.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  // Advance time by less than the debounce time.
  task_environment_.FastForwardBy(base::Milliseconds(250));

  model().set_reset_distillation_delay_timer(true);
  ProcessModelUpdates();

  // Advance time past the debounce. If the timer wasn't reset, it would have
  // fired now and be stopped. Since we reset it, it should still be running.
  task_environment_.FastForwardBy(base::Milliseconds(250));

  // We can verify it's still running by checking if Draw(true) is still
  // debounced.
  controller().Draw(/* recompute_display_nodes= */ true);
  EXPECT_FALSE(model().display_node_ids().contains(kId));

  // Advance by another 250ms to finish the reset timer (500ms total from reset)
  task_environment_.FastForwardBy(base::Milliseconds(250));

  // Now it should be done
  controller().Draw(/* recompute_display_nodes= */ true);
  EXPECT_TRUE(model().display_node_ids().contains(kId));
}

TEST_F(ReadAnythingAppControllerTest,
       ProcessModelUpdates_ResetsPdfDebouncerBeforeDistilling) {
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  OnAXTreeDistilled(tree_id_, {});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  ASSERT_FALSE(IsPdfDrawDebouncerRunning());

  // Distillation can complete synchronously, so the debouncer must already be
  // running when it starts.
  bool debouncer_running_on_distill = false;
  EXPECT_CALL(*distiller_, Distill).WillOnce([&] {
    debouncer_running_on_distill = IsPdfDrawDebouncerRunning();
  });
  model().set_requires_distillation(true);
  model().set_reset_distillation_delay_timer(true);
  ProcessModelUpdates();
  Mock::VerifyAndClearExpectations(distiller_);

  EXPECT_TRUE(debouncer_running_on_distill);
}

TEST_F(ReadAnythingAppControllerTest,
       MaybeLogAXTreeReady_LogsTimeFromActiveAXTreeIDChangedToAXTreeReady) {
  base::HistogramTester histogram_tester;
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  // Change the active tree ID. This will trigger OnActiveAXTreeIDChanged, which
  // sets ax_tree_ready_for_current_active_tree_recorded_ to false.
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       false);

  // The metric should not be logged yet because the active tree is not in the
  // model.
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.TimeFromActiveAXTreeIDChangedToAXTreeReady2",
      0);

  // Send an update for a different tree.
  ui::AXTreeID different_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeUpdate different_update;
  test::SetUpdateTreeID(&different_update, different_tree_id);
  different_update.root_id = 1;
  different_update.nodes = {test::TextNode(1, u"Hello World")};

  // Confirm that Distill hasn't been called for the active tree.
  ExpectDistill(0);

  AccessibilityEventReceived({different_update});

  // Verify that the metric still not logged.
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.TimeFromActiveAXTreeIDChangedToAXTreeReady2",
      0);

  // Update for the new active tree.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, new_tree_id);
  update.root_id = 1;
  update.nodes = {test::TextNode(1, u"Hello World")};

  // Expect Distill to not be called because there is no load complete event.
  ExpectDistill(0);

  AccessibilityEventReceived({update});

  // Verify that the metric is now logged.
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.TimeFromActiveAXTreeIDChangedToAXTreeReady2",
      1);
}

TEST_F(ReadAnythingAppControllerTest, MaybeLogAXTreeReady_RecordedOnceShown) {
  EnableReadability();
  base::HistogramTester histogram_tester;

  // Switch away from the tab. The side panel keeps hosting Reading Mode in the
  // background tab.
  SwitchToAnotherTab();

  // As in production, the browser reports that Readability is distilling
  // before the new tree, so its updates are applied while hidden.
  controller().OnReadabilityDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  AddTree(new_tree_id);
  histogram_tester.ExpectTotalCount(kAXTreeReadyHistogramName, 0);

  // Returning much later records how long the tree took to be ready, not how
  // long Reading Mode was hidden.
  task_environment_.FastForwardBy(base::Minutes(20));
  ReturnToTab();
  histogram_tester.ExpectUniqueTimeSample(kAXTreeReadyHistogramName,
                                          base::TimeDelta(), 1);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       MaybeLogAXTreeReady_QueuedWhileHidden_NotRecorded) {
  base::HistogramTester histogram_tester;

  // Switch away from the tab, which then navigates. The new tree's updates
  // wait until Reading Mode is shown.
  SwitchToAnotherTab();
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  AddTree(new_tree_id);

  // Returning much later applies the updates. The time until the tree was
  // ready would include how long Reading Mode was hidden, so it isn't
  // recorded.
  task_environment_.FastForwardBy(base::Minutes(20));
  ReturnToTab();
  histogram_tester.ExpectTotalCount(kAXTreeReadyHistogramName, 0);

  // Nothing is distilling (the tree doesn't require a distillation without a
  // load complete event), so the next update is applied, and it isn't
  // recorded either.
  ASSERT_FALSE(model().screen2x_distiller_running());
  SendUpdateWithNodes({test::TextNode(2, u"Hello World")}, new_tree_id);
  histogram_tester.ExpectTotalCount(kAXTreeReadyHistogramName, 0);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       MaybeLogAXTreeReady_TreeReadyBeforeActive_NotRecorded) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*distiller_, Distill).Times(testing::AnyNumber());

  // Close Reading Mode, then navigate. The new page's tree is ready before it
  // becomes active, so there's no time from that change to measure.
  CloseReadingMode();
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(new_tree_id);
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);

  // Opening Reading Mode much later distills the tree. Once that finishes, the
  // next update is applied, and it isn't recorded.
  task_environment_.FastForwardBy(base::Minutes(20));
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  OnAXTreeDistilled(new_tree_id, {1});
  ASSERT_FALSE(model().screen2x_distiller_running());
  SendUpdateWithNodes({test::TextNode(2, u"Hello World")}, new_tree_id);
  histogram_tester.ExpectTotalCount(kAXTreeReadyHistogramName, 0);
}

TEST_F(ReadAnythingAppControllerTest,
       MaybeLogAXTreeReady_MeasuredWhileHidden_KeptWhenLaterUpdateQueued) {
  EnableReadability();
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*distiller_, Distill).Times(testing::AnyNumber());

  // As in MaybeLogAXTreeReady_RecordedOnceShown, the background tab's new tree
  // is ready, and measured, while hidden.
  SwitchToAnotherTab();
  controller().OnReadabilityDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  AddTree(new_tree_id);

  // Readability finds no content, so the page falls back to Screen2x, and its
  // next update waits until Reading Mode is shown.
  controller().UpdateContent("", "");
  SendUpdateWithNodes({test::TextNode(2, u"Hello")}, new_tree_id);

  // Returning much later still records the earlier measurement.
  task_environment_.FastForwardBy(base::Minutes(20));
  ReturnToTab();
  histogram_tester.ExpectUniqueTimeSample(kAXTreeReadyHistogramName,
                                          base::TimeDelta(), 1);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       AccessibilityEventReceived_Readability_HandlesSelectionEvent) {
  // Setup: A selection event on the active tree.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = 2;
  update.tree_data.sel_focus_object_id = 2;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_focus_offset = 1;

  ui::AXEvent selection_event(2, ax::mojom::Event::kDocumentSelectionChanged);

  // Initially no selection.
  ASSERT_FALSE(model().has_selection());

  // Send the event.
  AccessibilityEventReceived({update}, {selection_event});

  // Verification: ProcessModelUpdates should have been called, which calls
  // PostProcessSelection, updating the selection state.
  EXPECT_TRUE(model().has_selection());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       ProcessModelUpdates_Readability_OnlyProcessesSelection) {
  // Setup: Mark Readability content as drawn and mapped so selection
  // processing can complete immediately.
  model().set_readability_content_drawn(true);
  model().set_is_readability_mapping_in_progress(false);
  model().set_requires_post_process_selection(true);
  model().set_requires_distillation(false);

  // Calling ProcessModelUpdates shouldn't change other states.
  ProcessModelUpdates();

  // Verification: The selection request was processed and cleared.
  EXPECT_FALSE(model().requires_post_process_selection());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnRenderedTextBlocksAvailable_UpdatesModel) {
  std::vector<std::u16string> blocks = {u"The quick brown fox", u"jumps over",
                                        u"the lazy dog"};

  // Simulate the call from the WebUI.
  controller().OnRenderedTextBlocksAvailable(blocks);

  // Verify the model now holds the correct data.
  EXPECT_EQ(model().readability_text_blocks(), blocks);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       MapRenderedText_Success_ResetsFlagsAndStoresMap) {
  ui::AXTreeID tree_id = SetUpTreeForReadabilityMapping();
  controller().OnRenderedTextBlocksAvailable({u"block1", u"block2"});
  model().set_is_readability_mapping_in_progress(true);

  SendTextTree(tree_id, u"block1");

  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
  EXPECT_FALSE(model().is_readability_mapping_in_progress());
  ASSERT_EQ(model().text_to_ax_map().size(), 2u);
  EXPECT_FALSE(model().text_to_ax_map()[0].empty());
  EXPECT_TRUE(model().text_to_ax_map()[1].empty());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       MapRenderedText_DefersUntilTreeHasEnoughText) {
  base::HistogramTester histograms;
  ui::AXTreeID tree_id = SetUpTreeForReadabilityMapping();
  std::vector<std::u16string> blocks = {
      u"Article Title - Header",
      u"This is the full body paragraph of the distilled article content."};
  controller().OnRenderedTextBlocksAvailable(blocks);

  // Too little of the text matches while the page is loading.
  SendTextTree(tree_id, u"Header");
  EXPECT_TRUE(model().should_map_rendered_text_to_tree_for_readability());

  SendTextTree(tree_id,
               u"Header and unrelated navigation links before body loads");
  EXPECT_TRUE(model().should_map_rendered_text_to_tree_for_readability());
  EXPECT_TRUE(model().text_to_ax_map().empty());
  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.ReadabilityMapping.SuccessRate", 0);

  // Once the full tree arrives, mapping succeeds and stops retrying.
  SendTextTree(tree_id, blocks[1]);
  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
  ASSERT_EQ(model().text_to_ax_map().size(), 2u);
  EXPECT_FALSE(model().text_to_ax_map()[1].empty());
  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.ReadabilityMapping.SuccessRate", 1);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       MapRenderedText_AcceptsLowMatchRateWhenPageFinishedLoading) {
  base::HistogramTester histograms;
  ui::AXTreeID tree_id = SetUpTreeForReadabilityMapping();
  model().set_page_finished_loading(true);
  controller().OnRenderedTextBlocksAvailable(
      {u"Article Title - Header",
       u"This is the full body paragraph of the distilled article content."});

  SendTextTree(tree_id, u"Header");

  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
  histograms.ExpectUniqueSample(
      "Accessibility.ReadAnything.ReadabilityMapping.SuccessRate", 6, 1);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       MapRenderedText_AcceptsLowMatchRateWhenTreeLoaded) {
  base::HistogramTester histograms;
  ui::AXTreeID tree_id = SetUpTreeForReadabilityMapping();
  controller().OnRenderedTextBlocksAvailable(
      {u"Article Title - Header",
       u"This is the full body paragraph of the distilled article content."});

  SendTextTree(tree_id, u"Header", /*loaded=*/true);

  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
  histograms.ExpectUniqueSample(
      "Accessibility.ReadAnything.ReadabilityMapping.SuccessRate", 6, 1);
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       MapRenderedText_StopsRetryingWhenLoadedTreeHasNoText) {
  ui::AXTreeID tree_id = SetUpTreeForReadabilityMapping();
  controller().OnRenderedTextBlocksAvailable({u"block1"});
  model().set_is_readability_mapping_in_progress(true);
  ui::AXTreeUpdate empty_update;
  test::SetUpdateTreeID(&empty_update, tree_id);
  empty_update.root_id = 1;
  empty_update.nodes = {test::GenericContainerNode(1)};

  // While still loading, an empty tree keeps mapping pending.
  AccessibilityEventReceived({empty_update});
  EXPECT_TRUE(model().should_map_rendered_text_to_tree_for_readability());
  EXPECT_TRUE(model().is_readability_mapping_in_progress());

  // Once loaded, an empty tree stops further retries.
  model().set_page_finished_loading(true);
  AccessibilityEventReceived({empty_update});
  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
  EXPECT_FALSE(model().is_readability_mapping_in_progress());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_ResetsReadabilitySelectTextState) {
  // Dirty the model state with data from a previous distillation.
  model().set_readability_text_blocks({u"stale block 1", u"stale block 2"});
  model().set_should_map_rendered_text_to_tree_for_readability(true);
  model().SetTextToAXMap(
      {{{.id = 1, .start = 0, .end = 5, .ax_node_offset = 0}}});

  // 3. Call UpdateContent
  controller().UpdateContent("New Title", "New Content");

  // 4. Verify that the state was properly reset.
  EXPECT_TRUE(model().readability_text_blocks().empty());
  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
  EXPECT_TRUE(model().text_to_ax_map().empty());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       OnActiveAXTreeIDChanged_ResetsReadabilityAnchorsAndMappingState) {
  SendUpdateWithNodes({test::LinkNode(kId1, "https://www.google.com")});
  model().set_should_extract_anchors_from_tree_for_readability(true);
  ASSERT_TRUE(model().ProcessAXTreeAnchors());
  ASSERT_FALSE(model().ax_tree_anchors().empty());
  model().set_should_extract_anchors_from_tree_for_readability(true);
  model().set_should_map_rendered_text_to_tree_for_readability(true);

  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);

  EXPECT_TRUE(model().ax_tree_anchors().empty());
  EXPECT_FALSE(model().should_extract_anchors_from_tree_for_readability());
  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       MappingTriggered_OnTreeUpdate_IfBlocksAlreadyAvailable) {
  // Setup a new tree ID to simulate a navigation/new distillation pass.
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       false);

  // Simulate the WebUI finishing "rendering".
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  controller().OnReadabilityDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);
  controller().OnRenderedTextBlocksAvailable({u"block1", u"block2"});

  // Verify that the flag is set to true (waiting for the tree).
  // The mapping couldn't run because the tree is missing.
  EXPECT_TRUE(model().should_map_rendered_text_to_tree_for_readability());

  // Simulate an initial incomplete AXTree update with no text.
  ui::AXTreeUpdate empty_update;
  test::SetUpdateTreeID(&empty_update, new_tree_id);
  empty_update.root_id = 1;
  empty_update.nodes = {test::GenericContainerNode(1)};
  AccessibilityEventReceived({empty_update});

  // Mapping should remain pending until the tree has matching text.
  EXPECT_TRUE(model().should_map_rendered_text_to_tree_for_readability());

  // Simulate the populated AXTree update arriving and triggering an AX event.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, new_tree_id);
  update.root_id = 1;
  update.nodes = {test::TextNode(1, u"block1")};
  AccessibilityEventReceived({update});

  // Verify that the mapping was triggered and the flag was reset.
  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       MappingTriggered_OnBlocksAvailable_IfTreeAlreadyReady) {
  // Setup a new tree ID and make it active.
  ui::AXTreeID new_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(new_tree_id, ukm::kInvalidSourceId,
                                       false);

  // Simulate the AXTree update arriving first and triggering an AX event
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, new_tree_id);
  update.root_id = 1;
  update.nodes = {test::TextNode(1, u"block1")};
  AccessibilityEventReceived({update});

  // Verify that the flag is still false because blocks haven't arrived.
  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());

  // Simulate the WebUI finishing "rendering".
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  controller().OnReadabilityDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);
  controller().OnRenderedTextBlocksAvailable({u"block1", u"block2"});

  // Verify that the mapping was triggered and the flag was reset to false.
  EXPECT_FALSE(model().should_map_rendered_text_to_tree_for_readability());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       AccessibilityEventReceived_Readability_ProcessesSelectionIfRequired) {
  // Set conditions to process readability accessibility updates
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  controller().SetDistillationState(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);

  // Set up: requires_post_process_selection is true.
  model().set_requires_post_process_selection(true);

  // Call AccessibilityEventReceived with a main page selection.
  SetMainPageSelection(2, 0, 2, 1);

  // Verification: `PostProcessSelection()` updated the selection endpoints,
  // but kept the selection pending because Readability content has not been
  // drawn and mapped yet.
  EXPECT_TRUE(model().has_selection());
  EXPECT_TRUE(model().requires_post_process_selection());
}

TEST_F(
    ReadAnythingAppControllerReadabilityTest,
    AccessibilityEventReceived_Readability_DoesNotProcessSelectionWhenSpeechPlaying) {
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  controller().SetDistillationState(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);
  model().set_readability_content_drawn(true);
  controller().OnIsSpeechActiveChanged(true);

  model().set_requires_post_process_selection(true);

  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  AccessibilityEventReceived({update});

  EXPECT_TRUE(model().requires_post_process_selection());

  controller().OnIsSpeechActiveChanged(false);
  EXPECT_FALSE(model().requires_post_process_selection());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       ProcessModelUpdates_Readability_RequiresDistillation) {
  // Provide  "stale" content.
  std::string stale_content = "<div>Old stale article content</div>";
  controller().UpdateContent("Old Title", stale_content);
  model().set_requires_readability_distillation(true);
  model().set_readability_distillation_complete_for_current_tree(false);

  // Sanity check: Ensure content is actually there before we start.
  ASSERT_EQ(controller().GetReadabilityContentHtml(), stale_content);

  EXPECT_CALL(
      page_handler_,
      RequestReadabilityDistillation(
          read_anything::mojom::ReadabilityDistillationReason::kRedistill,
          testing::_))
      .Times(1);

  ProcessModelUpdates();

  EXPECT_FALSE(model().requires_readability_distillation());
  EXPECT_TRUE(controller().GetReadabilityContentHtml().empty());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       ProcessModelUpdates_Readability_AvoidsRedundantDistillation) {
  // Set up an active tree with a valid URL.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.AddStringAttribute(ax::mojom::StringAttribute::kUrl,
                          "https://example.com/page");
  update.root_id = root.id;
  update.nodes = {std::move(root)};
  AccessibilityEventReceived({std::move(update)});

  // Complete a readability distillation on this tree.
  controller().UpdateContent("Title", "<div>Some distilled content</div>");
  ASSERT_TRUE(model().readability_distillation_complete_for_current_tree());

  // Now, request readability distillation again (mimicking kLoadComplete).
  model().set_requires_readability_distillation(true);

  // Since the URL of the active tree is still "https://example.com/page",
  // RequestReadabilityDistillation() should NOT be called.
  EXPECT_CALL(page_handler_,
              RequestReadabilityDistillation(testing::_, testing::_))
      .Times(0);

  ProcessModelUpdates();

  // The model's completed flag remains true.
  EXPECT_TRUE(model().readability_distillation_complete_for_current_tree());
}

TEST_F(
    ReadAnythingAppControllerReadabilityTest,
    ProcessModelUpdates_Readability_SameDocumentNavigationTriggersDistillation) {
  // Set up an active tree with URL Page 1.
  ui::AXTreeUpdate update1;
  test::SetUpdateTreeID(&update1, tree_id_);
  ui::AXNodeData root1;
  root1.id = 1;
  root1.role = ax::mojom::Role::kRootWebArea;
  root1.AddStringAttribute(ax::mojom::StringAttribute::kUrl,
                           "https://example.com/page1");
  update1.root_id = root1.id;
  update1.nodes = {std::move(root1)};
  AccessibilityEventReceived({std::move(update1)});

  // Complete a readability distillation on Page 1.
  controller().UpdateContent("Title 1", "<div>Page 1 content</div>");
  ASSERT_TRUE(model().readability_distillation_complete_for_current_tree());

  // Simulate a same-document / SPA navigation to Page 2.
  // The AXTree ID (tree_id_) remains the same, but the URL on the root node is
  // updated.
  ui::AXTreeUpdate update2;
  test::SetUpdateTreeID(&update2, tree_id_);
  ui::AXNodeData root2;
  root2.id = 1;
  root2.role = ax::mojom::Role::kRootWebArea;
  root2.AddStringAttribute(ax::mojom::StringAttribute::kUrl,
                           "https://example.com/page2");
  update2.root_id = root2.id;
  update2.nodes = {std::move(root2)};
  AccessibilityEventReceived({std::move(update2)});

  // Set readability distillation to required again (e.g.,
  // kDocumentTitleChanged/etc).
  model().set_requires_readability_distillation(true);

  // Since the URL changed to "https://example.com/page2",
  // RequestReadabilityDistillation() SHOULD be called, tagged as a
  // re-distillation so it is excluded from tree-change latency metrics.
  EXPECT_CALL(
      page_handler_,
      RequestReadabilityDistillation(
          read_anything::mojom::ReadabilityDistillationReason::kRedistill,
          testing::_))
      .Times(1);

  ProcessModelUpdates();

  // The model requires_readability_distillation should be reset back to false.
  EXPECT_FALSE(model().requires_readability_distillation());
}

TEST_F(ReadAnythingAppControllerTest,
       OnIsSpeechActiveChanged_LogsPlaybackContext) {
  base::HistogramTester histograms;
  const char* histogram_name =
      "Accessibility.ReadAnything.ReadAloud.PlaybackContext";

  // Test Side Panel (see SetUp()).
  controller().OnIsSpeechActiveChanged(true);
  histograms.ExpectUniqueSample(
      histogram_name,
      ReadAloudAppModel::ReadAnythingPlaybackContext::kSidePanel, 1);
  controller().OnIsSpeechActiveChanged(false);

  // Test Immersive
  CloseAndReopen(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  controller().OnIsSpeechActiveChanged(true);
  histograms.ExpectBucketCount(
      histogram_name,
      ReadAloudAppModel::ReadAnythingPlaybackContext::kImmersive, 1);
  histograms.ExpectTotalCount(histogram_name, 2);
}

TEST_F(ReadAnythingAppControllerTest, LogPageDuration_PdfInSidePanel) {
  base::HistogramTester histograms;

  model().SetIsPdf(true);
  model().set_web_ui_owner(
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  model().set_page_start_time(base::TimeTicks::Now() - base::Seconds(15));

  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);

  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.PdfInSidePanel", 1);
  EXPECT_FALSE(model().page_start_time().has_value());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeHidden_AppliesStateAfterSessionMetrics) {
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  model().SetIsPdf(false);
  model().set_page_start_time(base::TimeTicks::Now() - base::Seconds(30));
  base::HistogramTester histograms;

  // Closing the overlay records its page duration before updating the WebUI
  // owner, so the sample names the overlay.
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.WebPageInFullPage", 1);
  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.WebPageInSidePanel", 0);
  EXPECT_EQ(model().web_ui_owner(),
            read_anything::mojom::ReadAnythingWebUiOwner::kController);
}

TEST_F(ReadAnythingAppControllerTest, LogPageDuration_WebPageInFullPage) {
  base::HistogramTester histograms;

  model().SetIsPdf(false);
  model().set_web_ui_owner(
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  model().set_page_start_time(base::TimeTicks::Now() - base::Seconds(30));

  controller().OnTabWillDetach();

  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.WebPageInFullPage", 1);
  EXPECT_FALSE(model().page_start_time().has_value());
  EXPECT_EQ(model().web_ui_owner(),
            read_anything::mojom::ReadAnythingWebUiOwner::kController);
}

TEST_F(ReadAnythingAppControllerTest, LogPageDuration_NoStartTimeNoLog) {
  base::HistogramTester histograms;

  EXPECT_FALSE(model().page_start_time().has_value());

  controller().OnTabWillDetach();

  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.PdfInSidePanel", 0);
  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.WebPageInFullPage", 0);
}

TEST_F(ReadAnythingAppControllerTest,
       PresentationSwitchWhileShown_SplitsPageDuration) {
  base::HistogramTester histograms;

  model().SetIsPdf(false);
  model().set_distillation_state(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);
  model().set_page_start_time(base::TimeTicks::Now() - base::Seconds(20));

  // Moving Reading Mode from the side panel to the immersive overlay records
  // the side panel's duration and starts the immersive overlay's.
  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kReadAnythingTogglePresentationButton,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  histograms.ExpectUniqueTimeSample(
      "Accessibility.ReadAnything.PageDuration.WebPageInSidePanel",
      base::Seconds(20), 1);
  EXPECT_TRUE(model().page_start_time().has_value());
  // The session continues, so its metrics aren't recorded at the switch.
  histograms.ExpectTotalCount(
      ReadAnythingAppController::kWordsSeenHistogramName, 0);

  task_environment_.FastForwardBy(base::Seconds(10));
  controller().OnTabWillDetach();
  histograms.ExpectUniqueTimeSample(
      "Accessibility.ReadAnything.PageDuration.WebPageInFullPage",
      base::Seconds(10), 1);
  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.WebPageInSidePanel", 1);
  histograms.ExpectTotalCount(
      ReadAnythingAppController::kWordsSeenHistogramName, 1);
}

TEST_F(ReadAnythingAppControllerTest,
       PresentationSwitchBeforeContent_DoesNotStartPageDuration) {
  base::HistogramTester histograms;
  // Reading Mode is shown in the side panel (see SetUp()), before it has
  // content.
  ASSERT_FALSE(model().page_start_time().has_value());

  // Moving it to the immersive overlay doesn't start a page duration.
  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kReadAnythingTogglePresentationButton,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_FALSE(model().page_start_time().has_value());
  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.WebPageInSidePanel", 0);
  histograms.ExpectTotalCount(
      "Accessibility.ReadAnything.PageDuration.WebPageInFullPage", 0);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       OnPresentationTransitioned_ToSidePanel_ProcessesUpdatesPausedInOverlay) {
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // Reading Mode moves to the immersive overlay and draws content there, which
  // pauses updates.
  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kReadAnythingTogglePresentationButton,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  OnAXTreeDistilled(tree_id_, {1});
  page_handler_.FlushForTesting();
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // An update that needs distilling is queued meanwhile.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.root_id = 1;
  ui::AXNodeData root;
  root.id = 1;
  root.child_ids = {2, 3, 4, 5};
  ui::AXNodeData new_node = test::TextNode(/*id=*/5, u"Loaded text");
  update.nodes = {std::move(root), std::move(new_node)};
  ui::AXEvent load_complete;
  load_complete.event_type = ax::mojom::Event::kLoadComplete;
  controller().AccessibilityEventReceived(tree_id_, {std::move(update)},
                                          {load_complete});
  ASSERT_FALSE(model().pending_updates_for_testing().empty());
  page_handler_.FlushForTesting();
  Mock::VerifyAndClearExpectations(&page_handler_);

  // The side panel doesn't pause updates, so moving there processes the queued
  // update.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  ExpectDistill(1);
  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kReadAnythingTogglePresentationButton,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  Mock::VerifyAndClearExpectations(distiller_);
  EXPECT_TRUE(model().pending_updates_for_testing().empty());
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       Screen2xDistillationStatus_NotLoggedWhenHidden) {
  // Close Reading Mode.
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  const int word_count = 1234;

  // OnDistillationStatus should NOT be called.
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);

  controller().OnDistilled(word_count);
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);
  task_environment_.FastForwardBy(base::Seconds(5));
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       Screen2xDistillationStatus_DoesNotRelogOnReopenWithoutRedistillation) {
  // 1. Reading Mode is open (see SetUp()).
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  const int word_count = 1234;

  // Expect OnDistillationStatus to be called only once
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, word_count))
      .Times(1);

  controller().OnDistilled(word_count);
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);
  RecordScreen2xDistillationStatus();  // First log happens here

  // 2. Close RM
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  // 3. Reopen RM
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  RecordScreen2xDistillationStatus();  // Nothing should log here
}

TEST_F(ReadAnythingAppControllerTest,
       ReadabilityDistillationStatus_LogsWhenHasContent) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kReadAnythingWithReadability);

  // Expect OnDistillationStatus with Success
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_))
      .Times(1);

  controller().UpdateContent("Coolest website ever", "best content ever");
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       ReadabilityDistillationStatus_FallsBackToScreen2xWhenNoContent) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kReadAnythingWithReadability);

  // Expect OnDistillationStatus to be called once with the Screen2x fallback
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(1);

  controller().UpdateContent("Empty page", "");
  RecordScreen2xDistillationStatus();
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       Screen2xDistillationStatus_LogsOnReopenOnNewPage) {
  // 1. Reading Mode is open on the first page (Page A, see SetUp()).
  auto const id1 = ui::AXTreeID::CreateNewAXTreeID();
  const int word_count1 = 100;

  // Create tree for Page A so that ContainsActiveTree() is true
  std::unique_ptr<ui::AXTreeUpdate> snapshot1 = test::CreateInitialUpdate();
  test::SetUpdateTreeID(snapshot1.get(), id1);
  AccessibilityEventReceived({*snapshot1});

  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, word_count1))
      .Times(1);
  ExpectDistill(1);

  controller().OnDistilled(word_count1);
  controller().OnActiveAXTreeIDChanged(id1, ukm::kInvalidSourceId, false);
  RecordScreen2xDistillationStatus();  // First log happens here
  OnAXTreeDistilled(id1, {1});
  VerifyAndClearPageHandlerExpectations();
  Mock::VerifyAndClearExpectations(distiller_);

  // 2. Close RM
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  // 3. Go to new page (Page B) while RM is closed
  auto const id2 = ui::AXTreeID::CreateNewAXTreeID();
  const int word_count2 = 200;

  // Create tree for Page B so that ContainsActiveTree() is true
  std::unique_ptr<ui::AXTreeUpdate> snapshot2 = test::CreateInitialUpdate();
  test::SetUpdateTreeID(snapshot2.get(), id2);
  AccessibilityEventReceived({*snapshot2});

  // Expect OnDistillationStatus NOT to be called while hidden
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);

  controller().OnDistilled(word_count2);
  controller().OnActiveAXTreeIDChanged(id2, ukm::kInvalidSourceId, false);
  RecordScreen2xDistillationStatus();  // Should not log while hidden
  VerifyAndClearPageHandlerExpectations();

  // 4. Reopen Reading Mode. Page B is distilled once Reading Mode is
  // shown, and its status is recorded.
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, word_count2))
      .Times(1);
  ExpectDistill(1);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  RecordScreen2xDistillationStatus();  // Let the reopened status log
}

TEST_F(ReadAnythingAppControllerTest,
       ReadabilityDistillationStatus_LogsOnlyOnceWhenCalledMultipleTimes) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kReadAnythingWithReadability);

  // Expect OnDistillationStatus with Success to be called EXACTLY once
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_))
      .Times(1);

  controller().UpdateContent("Best title", "HTML-ing");
  controller().UpdateContent("Better title", "HTML-er");
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       ReadabilityDistillationStatus_LogsOnlyOnceOnReopenOnNewPage) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kReadAnythingWithReadability);

  // 1. Reading Mode is open on Page A (see SetUp()).

  // Expect success logged once for Page A
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_))
      .Times(1);
  controller().UpdateContent("Title", "Content");
  VerifyAndClearPageHandlerExpectations();

  // 2. Close RM (hidden)
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);

  // 3. Navigate to Page B (resets logged status)
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  // 4. UpdateContent runs while RM is hidden (should NOT log)
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);
  controller().UpdateContent("Better title", "Better content");
  VerifyAndClearPageHandlerExpectations();

  // 5. Reopen RM (should log kSuccess once, when shown)
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_))
      .Times(1);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  VerifyAndClearPageHandlerExpectations();

  // 6. UpdateContent runs again on reopening (should NOT log)
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);
  controller().UpdateContent("Better title", "Better content");
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationStatus_NotRecordedIfHiddenBeforeShown) {
  // Close Reading Mode.
  CloseReadingMode();
  base::HistogramTester histograms;
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);

  // A new page isn't distilled until Reading Mode is shown.
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(id);
  ExpectDistill(0);
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);

  // Reading Mode closes before it's shown.
  CloseReadingMode();
  task_environment_.FastForwardBy(base::Seconds(5));
  page_handler_.FlushForTesting();

  // The session wasn't shown, so its metrics aren't recorded either.
  histograms.ExpectTotalCount(
      ReadAnythingAppController::kWordsSeenHistogramName, 0);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationStatus_PageLoadedBeforeShown_DistilledWhenShown) {
  // Switch to another tab. The side panel keeps hosting Reading Mode, but it
  // isn't shown.
  SwitchToAnotherTab();

  // The background tab loads a new page, which isn't distilled yet.
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);
  ui::AXEvent load_complete;
  load_complete.event_type = ax::mojom::Event::kLoadComplete;
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);
  ExpectDistill(0);
  AddTree(id, /*url=*/"", {load_complete});
  task_environment_.FastForwardBy(base::Seconds(5));
  VerifyAndClearPageHandlerExpectations();
  Mock::VerifyAndClearExpectations(distiller_);

  // Returning to the tab distills the page, and its status is recorded 5
  // seconds later.
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);
  ExpectDistill(1);
  ReturnToTab();
  OnAXTreeDistilled(id, {1});
  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_))
      .Times(1);
  task_environment_.FastForwardBy(base::Seconds(5));
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationStatus_ShownBeforePageLoaded_RecordsAfterDelay) {
  // Close Reading Mode, then navigate to a new page.
  CloseReadingMode();
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);

  // The page's updates arrive, but it hasn't finished loading, so it isn't
  // distilled when Reading Mode is shown.
  ExpectDistill(0);
  AddTree(id);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  Mock::VerifyAndClearExpectations(distiller_);

  // Its status is still recorded 5 seconds after Reading Mode is shown.
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(
          read_anything::mojom::DistillationStatus::kStillRunning, testing::_))
      .Times(1);
  task_environment_.FastForwardBy(base::Seconds(5));
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationStatus_TreeDestroyedWhileHidden_NotRecordedWhenShown) {
  // Close Reading Mode, then navigate to a new page whose tree is destroyed
  // before Reading Mode is shown again.
  CloseReadingMode();
  auto const id_a = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(id_a, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  controller().OnAXTreeDestroyed(id_a);
  ASSERT_EQ(model().active_tree_id(), ui::AXTreeIDUnknown());

  // Showing Reading Mode doesn't start a status delay for the destroyed tree.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);
  task_environment_.FastForwardBy(base::Seconds(6));
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationStatus_NavigatedWhileClosed_DelayStartsWhenShown) {
  // Close Reading Mode.
  CloseReadingMode();

  // Navigate while Reading Mode is closed. Neither Screen2x nor the status
  // delay starts while it's closed.
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(id);
  ExpectDistill(0);
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(4500));
  Mock::VerifyAndClearExpectations(distiller_);

  // Reopening distills the page. Screen2x finishes a second later, and the
  // status is sampled 5 seconds after reopening rather than after navigating.
  ExpectDistill(1);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  task_environment_.FastForwardBy(base::Seconds(1));
  VerifyAndClearPageHandlerExpectations();

  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_))
      .Times(1);
  OnAXTreeDistilled(id, {1});
  task_environment_.FastForwardBy(base::Seconds(4));
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       ReadabilityDistillationStatus_ColdStart_RecordedWhenShown) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kReadAnythingWithReadability);

  // SetUp() shows Reading Mode. Hide it, then simulate a new WebUI that
  // hasn't received a lifecycle message yet.
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  model().set_web_ui_owner(std::nullopt);

  // Content drawn while a cold host loads isn't recorded until Reading Mode is
  // shown, so the browser has the open trigger by then.
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);
  controller().UpdateContent("Title", "Content");
  VerifyAndClearPageHandlerExpectations();

  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_))
      .Times(1);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       DistillationStatus_BackgroundSidePanel_RecordedWhenShownAgain) {
  EnableReadability();

  // Switching tabs hides the side panel, which keeps hosting Reading Mode.
  SwitchToAnotherTab();

  // The background tab navigates and Readability distills the new page.
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);
  auto const id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(id, ukm::kInvalidSourceId, false);
  controller().UpdateContent("Title", "Content");
  VerifyAndClearPageHandlerExpectations();

  // Switching back to the tab shows Reading Mode again.
  EXPECT_CALL(
      page_handler_,
      OnDistillationStatus(read_anything::mojom::DistillationStatus::kSuccess,
                           testing::_))
      .Times(1);
  ReturnToTab();
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       OnScroll_BackgroundSidePanelTab_DoesNotLog) {
  base::HistogramTester histogram_tester;

  // Switch to another tab. The side panel keeps hosting Reading Mode, but it
  // isn't shown.
  SwitchToAnotherTab();
  model().OnScroll(/*on_selection=*/false, /*from_reading_mode=*/false);
  histogram_tester.ExpectTotalCount("Accessibility.ReadAnything.ScrollEvent",
                                    0);

  // Scrolls are logged again once Reading Mode is shown.
  ReturnToTab();
  model().OnScroll(/*on_selection=*/false, /*from_reading_mode=*/false);
  histogram_tester.ExpectTotalCount("Accessibility.ReadAnything.ScrollEvent",
                                    1);
}

TEST_F(ReadAnythingAppControllerTest,
       LogEmptyState_BackgroundSidePanelTab_DoesNotLog) {
  base::HistogramTester histogram_tester;

  // Switch to another tab. The side panel keeps hosting Reading Mode, but it
  // isn't shown.
  SwitchToAnotherTab();
  controller().LogEmptyState();
  histogram_tester.ExpectTotalCount(
      ReadAnythingAppModel::kEmptyStateHistogramName, 0);

  // The empty state is logged again once Reading Mode is shown.
  ReturnToTab();
  controller().LogEmptyState();
  histogram_tester.ExpectUniqueSample(
      ReadAnythingAppModel::kEmptyStateHistogramName,
      ReadAnythingAppModel::EmptyState::kShown, 1);
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       DistillationStatus_HiddenNavigation_DoesNotFireForNextPage) {
  // Close Reading Mode.
  CloseReadingMode();
  EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
      .Times(0);

  // Navigate to a Screen2x page A.
  auto const id_a = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(id_a);
  ExpectDistill(0);
  controller().OnActiveAXTreeIDChanged(id_a, ukm::kInvalidSourceId, false);

  // Navigate to a Readability page B before page A's delay passes.
  ClearForcedDistillationMethod();
  auto const id_b = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(id_b, ukm::kInvalidSourceId, false);
  ASSERT_TRUE(model().is_readability_next_distillation_method());

  // Page A's delay doesn't record a Screen2x status for page B.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  task_environment_.FastForwardBy(base::Seconds(5));
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerTest,
       PdfDebounceEndsWhileHidden_DistillsAgainWhenShown) {
  // A PDF's distillation finishes while its draw is debounced.
  EXPECT_CALL(*distiller_, Distill).Times(1);
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  ASSERT_TRUE(IsPdfDrawDebouncerRunning());
  OnAXTreeDistilled(tree_id_, {1});
  Mock::VerifyAndClearExpectations(distiller_);

  // Reading Mode is hidden before the debounce ends, so nothing is drawn.
  SwitchToAnotherTab();
  task_environment_.FastForwardBy(base::Milliseconds(500));
  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationInProgress);

  // Showing it again distills the PDF again, which draws its content.
  EXPECT_CALL(*distiller_, Distill).Times(1);
  ReturnToTab();
  Mock::VerifyAndClearExpectations(distiller_);
  OnAXTreeDistilled(tree_id_, {1});
  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent);
}

TEST_F(ReadAnythingAppControllerTest,
       PdfNavigatedWhileHidden_DistillsWhenShownWithoutEmptyState) {
  // An empty state is never drawn (it would move an immersive overlay to the
  // side panel).
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationEmpty))
      .Times(0);

  // The background tab navigates to a PDF. Its updates wait until Reading Mode
  // is shown, and its draw debounce ends while hidden.
  SwitchToAnotherTab();
  const ui::AXTreeID pdf_id = ui::AXTreeID::CreateNewAXTreeID();
  EXPECT_CALL(*distiller_, Distill).Times(0);
  controller().OnActiveAXTreeIDChanged(pdf_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  AddTree(pdf_id);
  task_environment_.FastForwardBy(base::Milliseconds(500));
  Mock::VerifyAndClearExpectations(distiller_);

  // Showing Reading Mode distills the PDF.
  EXPECT_CALL(*distiller_, Distill).Times(1);
  ReturnToTab();
  Mock::VerifyAndClearExpectations(distiller_);
  OnAXTreeDistilled(pdf_id, {1});

  // Applying the updates restarts the debounce, after which the content is
  // drawn.
  task_environment_.FastForwardBy(base::Milliseconds(500));
  page_handler_.FlushForTesting();
  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent);
}

TEST_F(ReadAnythingAppControllerTest,
       PdfNavigatedWhileHidden_NoUpdates_ShowsEmptyStateWhenShown) {
  // Close Reading Mode, then navigate to a PDF whose updates don't arrive. Its
  // draw debounce ends while hidden.
  CloseReadingMode();
  const ui::AXTreeID pdf_id = ui::AXTreeID::CreateNewAXTreeID();
  controller().OnActiveAXTreeIDChanged(pdf_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_FALSE(IsPdfDrawDebouncerRunning());
  // The PDF has no tree yet, so it isn't marked for distillation.
  EXPECT_FALSE(model().requires_distillation());

  // Showing Reading Mode restarts the debounce, as when a PDF is announced
  // while shown, and then shows the empty state.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(IsPdfDrawDebouncerRunning());
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(
      read_anything::mojom::ReadAnythingDistillationState::kDistillationEmpty,
      model().distillation_state());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       PostUserEntryRedraw_DueWhileHidden_RestartsWhenShown) {
  // The user types on the page, which delays a redraw.
  model().set_reset_draw_timer(true);
  ProcessModelUpdates();
  ASSERT_TRUE(IsPostUserEntryDrawTimerRunning());

  // The user switches tabs before the redraw is due, so it waits for Reading
  // Mode to be shown again.
  SwitchToAnotherTab();
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(IsPostUserEntryDrawTimerRunning());
  EXPECT_TRUE(model().reset_draw_timer());

  // Returning to the tab restarts the delay.
  ReturnToTab();
  EXPECT_TRUE(IsPostUserEntryDrawTimerRunning());
  EXPECT_FALSE(model().reset_draw_timer());
}

TEST_F(ReadAnythingAppControllerScreen2xTest,
       PostUserEntryRedraw_WaitingWhileHidden_CanceledByNewPage) {
  // Switch to another tab.
  SwitchToAnotherTab();

  // A redraw after the user typed waits for Reading Mode to be shown.
  model().set_reset_draw_timer(true);

  // A new page cancels it, like a running redraw timer.
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  EXPECT_FALSE(model().reset_draw_timer());
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       UpdateContent_AfterRedrawDueWhileHidden_ClearsScreen2xWork) {
  // Readability finds no content, so the page falls back to Screen2x. Then the
  // user types on it, which delays a redraw.
  Mock::VerifyAndClearExpectations(distiller_);
  EXPECT_CALL(*distiller_, Distill).Times(1);
  controller().UpdateContent("", "");
  controller().OnAXTreeDistilled(tree_id_, {2});
  model().set_reset_draw_timer(true);
  ProcessModelUpdates();
  ASSERT_TRUE(IsPostUserEntryDrawTimerRunning());

  // The user switches tabs, and the redraw comes due while hidden.
  SwitchToAnotherTab();
  task_environment_.FastForwardBy(base::Seconds(2));
  ASSERT_TRUE(model().reset_draw_timer());

  // Readability's content replaces the pending Screen2x redraw.
  controller().UpdateContent("Title", "<p>Content</p>");
  EXPECT_FALSE(model().reset_draw_timer());
  EXPECT_FALSE(IsPostUserEntryDrawTimerRunning());

  // Returning to the tab processes the queued updates for Readability.
  ReturnToTab();
}

TEST_F(ReadAnythingAppControllerTest,
       SessionMetrics_SidePanelCloseThenTabDetach_RecordedOnce) {
  base::HistogramTester histograms;

  // Closing a tab with the side panel open closes the side panel first.
  CloseReadingMode();
  controller().OnTabWillDetach();

  histograms.ExpectTotalCount(
      ReadAnythingAppController::kWordsSeenHistogramName, 1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_AllowsLogSpeechStopAfterHidden) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(page_handler_, AckReadingModeHidden()).Times(1);
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);
  EXPECT_FALSE(model().is_shown());

  // While hidden, LogSpeechStop should be suppressed.
  LogSpeechStop(
      static_cast<int>(ReadAloudAppModel::ReadAloudStopSource::kButton));
  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));

  // Once Reading Mode is shown again, LogSpeechStop should log.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(model().is_shown());

  // LogSpeechStop should now log properly.
  LogSpeechStop(
      static_cast<int>(ReadAloudAppModel::ReadAloudStopSource::kButton));
  histogram_tester.ExpectUniqueSample(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kButton, 1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_StartsNewLineFocusSessionIfLineFocusOn) {
  base::HistogramTester histogram_tester;
  model().set_line_focus_enabled(true);
  StartLineFocusSession();

  EXPECT_CALL(page_handler_, AckReadingModeHidden()).Times(2);
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 1);
  ASSERT_FALSE(model().line_focus_session_start_time().has_value());

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(model().line_focus_session_start_time().has_value());

  // The session from the reopened Reading Mode is logged on the next hide.
  controller().OnReadingModeHidden(
      true, read_anything::mojom::ReadAnythingWebUiOwner::kController);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.LineFocusSessionLength", 2);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_DoesNotStartLineFocusSessionIfLineFocusOff) {
  model().set_line_focus_enabled(false);

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  EXPECT_FALSE(model().line_focus_session_start_time().has_value());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_PreservesExistingLineFocusSessionIfAlreadyActive) {
  model().set_line_focus_enabled(true);
  StartLineFocusSession();

  ASSERT_TRUE(model().line_focus_session_start_time().has_value());
  auto const initial_start_time =
      model().line_focus_session_start_time().value();

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  EXPECT_TRUE(model().line_focus_session_start_time().has_value());
  EXPECT_EQ(model().line_focus_session_start_time().value(),
            initial_start_time);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_AllowsLogSpeechStopAfterTabWillDetach) {
  base::HistogramTester histogram_tester;

  controller().OnTabWillDetach();
  EXPECT_FALSE(model().is_shown());

  LogSpeechStop(
      static_cast<int>(ReadAloudAppModel::ReadAloudStopSource::kButton));
  EXPECT_EQ(0, histogram_tester.GetTotalSum(
                   ReadAloudAppModel::kSpeechStopSourceHistogramName));

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(model().is_shown());

  LogSpeechStop(
      static_cast<int>(ReadAloudAppModel::ReadAloudStopSource::kButton));
  histogram_tester.ExpectUniqueSample(
      ReadAloudAppModel::kSpeechStopSourceHistogramName,
      ReadAloudAppModel::ReadAloudStopSource::kButton, 1);
}

TEST_F(ReadAnythingAppControllerTest,
       OnNodeWillBeDeleted_InactiveTree_Ignored) {
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  // Create an inactive tree.
  ui::AXTreeID inactive_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  // Create a node with ID 2 in the active tree, and mark it as visible.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node_active = test::TextNode(/* id= */ 2);
  update.nodes = {std::move(node_active)};
  AccessibilityEventReceived({std::move(update)});

  // Set display node list to contain node ID 2.
  model().Reset({2});
  model().ComputeDisplayNodeIdsForDistilledTree();
  ASSERT_TRUE(model().GetCurrentlyVisibleNodes()->contains(2));

  // Now, construct a node with ID 2 in the inactive tree.
  ui::AXTreeUpdate inactive_update;
  test::SetUpdateTreeID(&inactive_update, inactive_tree_id);
  inactive_update.root_id = 2;
  ui::AXNodeData node_inactive = test::TextNode(/* id= */ 2);
  inactive_update.nodes = {std::move(node_inactive)};

  std::vector<ui::AXEvent> events;
  std::vector<ui::AXTreeUpdate> inactive_updates = {inactive_update};
  model().ApplyAccessibilityUpdates(inactive_tree_id, inactive_updates, events);

  const auto& tree_infos = model().tree_infos_for_testing();
  auto it = tree_infos.find(inactive_tree_id);
  ASSERT_NE(it, tree_infos.end());
  ui::AXTree* inactive_tree = it->second->manager->ax_tree();

  ui::AXNode* inactive_node = inactive_tree->GetFromId(2);
  ASSERT_NE(inactive_node, nullptr);

  // Call OnNodeWillBeDeleted for node 2 on the inactive tree.
  controller().OnNodeWillBeDeleted(inactive_tree, inactive_node);

  // Verify that the node ID 2 was NOT added to
  // displayed_nodes_pending_deletion_ because the tree ID didn't match the
  // active tree ID.
  EXPECT_FALSE(IsNodePendingDeletion(2));
}

TEST_F(ReadAnythingAppControllerTest,
       OnNodeWillBeDeleted_ActiveTree_Processed) {
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  // Create a node with ID 2 in the active tree, and mark it as visible.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node_active = test::TextNode(/* id= */ 2);
  update.nodes = {std::move(node_active)};
  AccessibilityEventReceived({std::move(update)});

  // Set display node list to contain node ID 2.
  model().Reset({2});
  model().ComputeDisplayNodeIdsForDistilledTree();
  ASSERT_TRUE(model().GetCurrentlyVisibleNodes()->contains(2));

  // Get active tree pointer.
  const auto& tree_infos = model().tree_infos_for_testing();
  auto it = tree_infos.find(tree_id_);
  ASSERT_NE(it, tree_infos.end());
  ui::AXTree* active_tree = it->second->manager->ax_tree();

  ui::AXNode* active_node = active_tree->GetFromId(2);
  ASSERT_NE(active_node, nullptr);

  // Call OnNodeWillBeDeleted for node 2 on the active tree.
  controller().OnNodeWillBeDeleted(active_tree, active_node);

  // Verify that node ID 2 WAS added to displayed_nodes_pending_deletion_.
  EXPECT_TRUE(IsNodePendingDeletion(2));
}

TEST_F(ReadAnythingAppControllerTest, OnNodeWillBeDeleted_Pdf_Ignored) {
  // Same setup as OnNodeWillBeDeleted_ActiveTree_Processed, but for a PDF.
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  model().SetIsPdf(true);
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  update.nodes = {test::TextNode(/* id= */ 2)};
  AccessibilityEventReceived({std::move(update)});

  model().Reset({2});
  model().ComputeDisplayNodeIdsForDistilledTree();
  ASSERT_TRUE(model().GetCurrentlyVisibleNodes()->contains(2));

  const auto& tree_infos = model().tree_infos_for_testing();
  auto it = tree_infos.find(tree_id_);
  ASSERT_NE(it, tree_infos.end());
  ui::AXTree* active_tree = it->second->manager->ax_tree();
  ui::AXNode* active_node = active_tree->GetFromId(2);
  ASSERT_NE(active_node, nullptr);

  // PDF nodes can be temporarily removed from the tree, e.g. while the PDF
  // viewer shows a modal menu. The displayed node should not be marked for
  // deletion, which would remove it from the side panel.
  controller().OnNodeWillBeDeleted(active_tree, active_node);

  EXPECT_FALSE(IsNodePendingDeletion(2));
  EXPECT_TRUE(model().GetCurrentlyVisibleNodes()->contains(2));
}

TEST_F(ReadAnythingAppControllerTest,
       Pdf_DisplayedNodesTemporarilyRemoved_KeepsContentAndRedistills) {
  SendUpdateWithNodes({test::TextNode(kId1, u"First page."),
                       test::TextNode(kId2, u"Second page."),
                       test::TextNode(kId3, u"Third page.")});

  // Set up a PDF and display its content once the debouncer finishes.
  controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  OnAXTreeDistilled(tree_id_, {kId1, kId2, kId3});
  task_environment_.FastForwardBy(base::Milliseconds(500));
  ASSERT_THAT(model().display_node_ids(),
              testing::IsSupersetOf({kId1, kId2, kId3}));

  // Simulate the PDF viewer opening a modal menu, which removes the PDF
  // content from the tree. The displayed content is kept, and no distillation
  // is triggered because the tree shrank.
  ExpectDistill(0);
  ui::AXNodeData empty_root;
  empty_root.id = 1;
  SendUpdateWithNodes({std::move(empty_root)});
  EXPECT_THAT(model().display_node_ids(),
              testing::IsSupersetOf({kId1, kId2, kId3}));
  Mock::VerifyAndClearExpectations(distiller_);

  // Simulate the menu closing, which restores the PDF content. The tree grew,
  // so the content is redistilled.
  ExpectDistill(1);
  ui::AXNodeData restored_root;
  restored_root.id = 1;
  restored_root.child_ids = {kId1, kId2, kId3};
  SendUpdateWithNodes({std::move(restored_root),
                       test::TextNode(kId1, u"First page."),
                       test::TextNode(kId2, u"Second page."),
                       test::TextNode(kId3, u"Third page.")});
  Mock::VerifyAndClearExpectations(distiller_);
}

TEST_F(ReadAnythingAppControllerTest, OnNodeDeleted_InactiveTree_Ignored) {
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  // Create an inactive tree.
  ui::AXTreeID inactive_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  // Create a node with ID 2 in the active tree, and mark it as visible.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node_active = test::TextNode(/* id= */ 2);
  update.nodes = {std::move(node_active)};
  AccessibilityEventReceived({std::move(update)});

  // Set display node list to contain node ID 2.
  model().Reset({2});
  model().ComputeDisplayNodeIdsForDistilledTree();
  ASSERT_TRUE(model().GetCurrentlyVisibleNodes()->contains(2));

  // Get active tree pointer.
  const auto& tree_infos = model().tree_infos_for_testing();
  auto it = tree_infos.find(tree_id_);
  ASSERT_NE(it, tree_infos.end());
  ui::AXTree* active_tree = it->second->manager->ax_tree();

  ui::AXNode* active_node = active_tree->GetFromId(2);
  ASSERT_NE(active_node, nullptr);

  // Call OnNodeWillBeDeleted for node 2 on the active tree.
  controller().OnNodeWillBeDeleted(active_tree, active_node);
  EXPECT_TRUE(IsNodePendingDeletion(2));

  // Now, construct a node with ID 2 in the inactive tree.
  ui::AXTreeUpdate inactive_update;
  test::SetUpdateTreeID(&inactive_update, inactive_tree_id);
  inactive_update.root_id = 2;
  ui::AXNodeData node_inactive = test::TextNode(/* id= */ 2);
  inactive_update.nodes = {std::move(node_inactive)};

  std::vector<ui::AXEvent> events;
  std::vector<ui::AXTreeUpdate> inactive_updates = {inactive_update};
  model().ApplyAccessibilityUpdates(inactive_tree_id, inactive_updates, events);

  auto inactive_it = tree_infos.find(inactive_tree_id);
  ASSERT_NE(inactive_it, tree_infos.end());
  ui::AXTree* inactive_tree = inactive_it->second->manager->ax_tree();

  // Call OnNodeDeleted for node 2 on the inactive tree.
  controller().OnNodeDeleted(inactive_tree, 2);

  // Verify that node ID 2 was NOT deleted from
  // displayed_nodes_pending_deletion_ because the tree ID didn't match the
  // active tree ID.
  EXPECT_TRUE(IsNodePendingDeletion(2));

  // Call OnNodeDeleted for node 2 on the active tree.
  controller().OnNodeDeleted(active_tree, 2);

  // Verify that node ID 2 was deleted from displayed_nodes_pending_deletion_.
  EXPECT_FALSE(IsNodePendingDeletion(2));
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_ClearsDisplayedNodesPendingDeletion) {
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  // Create a node with ID 2 in the active tree, and mark it as visible.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node_active = test::TextNode(/* id= */ 2);
  update.nodes = {std::move(node_active)};
  AccessibilityEventReceived({std::move(update)});

  // Set display node list to contain node ID 2.
  model().Reset({2});
  model().ComputeDisplayNodeIdsForDistilledTree();
  ASSERT_TRUE(model().GetCurrentlyVisibleNodes()->contains(2));

  // Get active tree pointer.
  const auto& tree_infos = model().tree_infos_for_testing();
  auto it = tree_infos.find(tree_id_);
  ASSERT_NE(it, tree_infos.end());
  ui::AXTree* active_tree = it->second->manager->ax_tree();

  ui::AXNode* active_node = active_tree->GetFromId(2);
  ASSERT_NE(active_node, nullptr);

  // Call OnNodeWillBeDeleted for node 2 on the active tree.
  controller().OnNodeWillBeDeleted(active_tree, active_node);
  EXPECT_TRUE(IsNodePendingDeletion(2));

  // Change active tree ID.
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, false);

  // Verify that displayed_nodes_pending_deletion_ is cleared.
  EXPECT_FALSE(IsNodePendingDeletion(2));
}

TEST_F(ReadAnythingAppControllerTest,
       OnAXTreeDestroyed_ActiveTree_ClearsDisplayedNodesPendingDeletion) {
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  // Create a node with ID 2 in the active tree, and mark it as visible.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node_active = test::TextNode(/* id= */ 2);
  update.nodes = {std::move(node_active)};
  AccessibilityEventReceived({std::move(update)});

  // Set display node list to contain node ID 2.
  model().Reset({2});
  model().ComputeDisplayNodeIdsForDistilledTree();
  ASSERT_TRUE(model().GetCurrentlyVisibleNodes()->contains(2));

  // Get active tree pointer.
  const auto& tree_infos = model().tree_infos_for_testing();
  auto it = tree_infos.find(tree_id_);
  ASSERT_NE(it, tree_infos.end());
  ui::AXTree* active_tree = it->second->manager->ax_tree();

  ui::AXNode* active_node = active_tree->GetFromId(2);
  ASSERT_NE(active_node, nullptr);

  // Call OnNodeWillBeDeleted for node 2 on the active tree.
  controller().OnNodeWillBeDeleted(active_tree, active_node);
  EXPECT_TRUE(IsNodePendingDeletion(2));

  // Destroy the active tree.
  controller().OnAXTreeDestroyed(tree_id_);

  // Verify that displayed_nodes_pending_deletion_ is cleared.
  EXPECT_FALSE(IsNodePendingDeletion(2));
}

TEST_F(
    ReadAnythingAppControllerTest,
    OnAXTreeDestroyed_InactiveTree_DoesNotClearDisplayedNodesPendingDeletion) {
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);
  // Create a node with ID 2 in the active tree, and mark it as visible.
  ui::AXTreeUpdate update;
  test::SetUpdateTreeID(&update, tree_id_);
  ui::AXNodeData node_active = test::TextNode(/* id= */ 2);
  update.nodes = {std::move(node_active)};
  AccessibilityEventReceived({std::move(update)});

  // Set display node list to contain node ID 2.
  model().Reset({2});
  model().ComputeDisplayNodeIdsForDistilledTree();
  ASSERT_TRUE(model().GetCurrentlyVisibleNodes()->contains(2));

  // Get active tree pointer.
  const auto& tree_infos = model().tree_infos_for_testing();
  auto it = tree_infos.find(tree_id_);
  ASSERT_NE(it, tree_infos.end());
  ui::AXTree* active_tree = it->second->manager->ax_tree();

  ui::AXNode* active_node = active_tree->GetFromId(2);
  ASSERT_NE(active_node, nullptr);

  // Call OnNodeWillBeDeleted for node 2 on the active tree.
  controller().OnNodeWillBeDeleted(active_tree, active_node);
  EXPECT_TRUE(IsNodePendingDeletion(2));

  // Register and destroy an inactive tree.
  ui::AXTreeID inactive_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeUpdate inactive_update;
  test::SetUpdateTreeID(&inactive_update, inactive_tree_id);
  ui::AXNodeData inactive_node;
  inactive_node.id = 1;
  inactive_update.root_id = inactive_node.id;
  inactive_update.nodes = {std::move(inactive_node)};
  std::vector<ui::AXEvent> events;
  std::vector<ui::AXTreeUpdate> inactive_updates = {std::move(inactive_update)};
  model().ApplyAccessibilityUpdates(inactive_tree_id, inactive_updates, events);
  ASSERT_TRUE(model().ContainsTree(inactive_tree_id));

  controller().OnAXTreeDestroyed(inactive_tree_id);

  // Verify that displayed_nodes_pending_deletion_ still contains node 2.
  EXPECT_TRUE(IsNodePendingDeletion(2));
}

TEST_F(ReadAnythingAppControllerTest, ScreenAIServiceReady_UpdatesModel) {
  EXPECT_FALSE(model().is_screen_ai_service_ready());
  controller().ScreenAIServiceReady();
  EXPECT_TRUE(model().is_screen_ai_service_ready());
}

// Runs the controller with kReadAnythingDistillerRefactor and its real
// distiller factory. Without ScreenAI, Screen2x finishes synchronously.
class ReadAnythingAppControllerDistillerRefactorTest
    : public ReadAnythingAppControllerTest {
 public:
  using ReadabilityReply = MockReadAnythingUntrustedPageHandler::
      RequestReadabilityDistillationCallback;

  ReadAnythingAppControllerDistillerRefactorTest() = default;
  ~ReadAnythingAppControllerDistillerRefactorTest() override = default;

  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        {features::kReadAnythingDistillerRefactor,
         features::kReadAnythingWithReadability},
        {});
    forced_distillation_method_ =
        read_anything::mojom::DistillationMethod::kScreen2x;
    ReadAnythingAppControllerTest::SetUp();
  }

  void TearDown() override {
    // Answer any reply a test left unanswered (e.g. after a failed assertion).
    // Destroying an unrun mojo reply while the pipe is open would DCHECK and
    // hide the real failure. ReadabilityDistiller ignores kCancelled.
    for (ReadabilityReply& reply : pending_replies_) {
      if (reply) {
        std::move(reply).Run(
            read_anything::mojom::ReadabilityDistillationResult::kCancelled, "",
            "");
      }
    }
    FlushPageHandlerReplies();
    ReadAnythingAppControllerTest::TearDown();
  }

  void DoInitialDistillation() override {
    std::unique_ptr<ui::AXTreeUpdate> snapshot = test::CreateInitialUpdate();
    test::SetUpdateTreeID(snapshot.get(), tree_id_);
    AccessibilityEventReceived({*snapshot});
    controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                         false);
  }

  // Clears the fixture's forced Screen2x method so the controller uses its
  // real Readability-first selection logic (Readability for web pages, Screen2x
  // for PDFs and Google Docs).
  void UseReadability() { ClearForcedDistillationMethod(); }

  // Expects the controller to send one Readability request to the browser.
  // Instead of answering right away, saves the answer callback in the returned
  // reply so the test can answer later with Reply(). Call
  // page_handler_.FlushForTesting() after triggering the request so the mock
  // receives it.
  ReadabilityReply& ExpectReadabilityRequest(
      read_anything::mojom::ReadabilityDistillationReason reason =
          read_anything::mojom::ReadabilityDistillationReason::kTreeChanged) {
    ReadabilityReply& reply = pending_replies_.emplace_back();
    EXPECT_CALL(page_handler_,
                RequestReadabilityDistillation(reason, testing::_))
        .WillOnce([&reply](read_anything::mojom::ReadabilityDistillationReason,
                           ReadabilityReply callback) {
          reply = std::move(callback);
        });
    return reply;
  }

  // Sends a kLoadComplete event on `tree_id`.
  void SendLoadComplete(const ui::AXTreeID& tree_id) {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_id);
    ui::AXEvent load_complete(1, ax::mojom::Event::kLoadComplete);
    AccessibilityEventReceived({std::move(update)}, {std::move(load_complete)});
  }

  // Sends the browser's reply to a stored Readability request and waits for
  // the controller to handle it.
  void Reply(ReadabilityReply& reply,
             read_anything::mojom::ReadabilityDistillationResult result,
             const std::string& title = "",
             const std::string& html = "") {
    ASSERT_TRUE(reply);
    std::move(reply).Run(result, title, html);
    FlushPageHandlerReplies();
  }

 private:
  // Owned by the fixture so unanswered replies can be cancelled in TearDown().
  // std::deque keeps references stable as replies are added.
  std::deque<ReadabilityReply> pending_replies_;
};

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       OnActiveAXTreeIDChanged_SetsDistillationInProgress) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(tree_id);
  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);

  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       OnDistillationStateChanged_CalledAfterDistillationEmpty) {
  // AddTree's nodes have no main/article role, so rules-based Screen2x finds
  // no content.
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(tree_id);
  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationEmpty))
      .Times(1);

  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  EXPECT_TRUE(model().content_node_ids().empty());
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       OnDistillationStateChanged_CalledAfterDistillationWithContent) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  std::unique_ptr<ui::AXTreeUpdate> update = test::CreateInitialUpdate();
  test::SetUpdateTreeID(update.get(), tree_id);
  // Use roles the rules-based Screen2x picks as content (nodes 2-4).
  update->nodes[0].role = ax::mojom::Role::kMain;
  for (size_t i = 1; i < update->nodes.size(); ++i) {
    update->nodes[i].role = ax::mojom::Role::kParagraph;
  }
  AccessibilityEventReceived({*update});
  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);

  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  EXPECT_THAT(model().content_node_ids(), ElementsAre(2, 3, 4));
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       Distill_SameMethod_ReusesDistiller) {
  // The fixture forces Screen2x, so SetUp already created a Screen2x
  // distiller and Distill() below asks for Screen2x again.
  ReadAnythingDistiller* distiller = active_distiller();
  ASSERT_TRUE(distiller);

  Distill();

  EXPECT_EQ(active_distiller(), distiller);
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       ScreenAIServiceReady_UpdatesModel) {
  EXPECT_FALSE(model().is_screen_ai_service_ready());
  controller().ScreenAIServiceReady();
  EXPECT_TRUE(model().is_screen_ai_service_ready());
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       UpdateContent_WithContent_ReadabilityUsed) {
  UseReadability();
  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationInProgress);

  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kSuccess,
        "Title", "<p>Content</p>");
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent);
  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_TRUE(model().readability_distillation_complete_for_current_tree());
  EXPECT_EQ(controller().GetReadabilityTitle(), "Title");
  EXPECT_EQ(controller().GetReadabilityContentHtml(), "<p>Content</p>");
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       UpdateContent_WithContent_ProcessesPendingSelection) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  std::unique_ptr<ui::AXTreeUpdate> snapshot = test::CreateInitialUpdate();
  test::SetUpdateTreeID(snapshot.get(), tree_id);
  snapshot->has_tree_data = true;
  snapshot->tree_data.sel_anchor_object_id = 2;
  snapshot->tree_data.sel_anchor_offset = 0;
  snapshot->tree_data.sel_focus_object_id = 3;
  snapshot->tree_data.sel_focus_offset = 1;
  AccessibilityEventReceived({*snapshot});

  UseReadability();
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
  ASSERT_FALSE(model().has_selection());

  // UpdateContent() must set kDistillationWithContent before checking
  // IsUpdateProcessingPaused(), otherwise PostProcessSelection() is skipped.
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kSuccess,
        "Title", "<p>Content</p>");

  EXPECT_TRUE(model().has_selection());
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       UpdateContent_IneligibleFallbackToScreen2x_DoesNotEmitPrematureEmpty) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  std::unique_ptr<ui::AXTreeUpdate> update = test::CreateInitialUpdate();
  test::SetUpdateTreeID(update.get(), tree_id);
  update->nodes[0].role = ax::mojom::Role::kMain;
  for (size_t i = 1; i < update->nodes.size(); ++i) {
    update->nodes[i].role = ax::mojom::Role::kParagraph;
  }
  AccessibilityEventReceived({*update});

  UseReadability();
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
  VerifyAndClearPageHandlerExpectations();

  // Falling back to Screen2x must not send kDistillationEmpty before Screen2x
  // finishes; Screen2x finds content and transitions straight to WithContent.
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationEmpty))
      .Times(0);
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);

  Reply(reply,
        read_anything::mojom::ReadabilityDistillationResult::kIneligible);
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent);
  EXPECT_THAT(model().content_node_ids(), ElementsAre(2, 3, 4));
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       ReplyCancelled_DoesNotChangeDistillationState) {
  UseReadability();
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);

  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kCancelled);
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationInProgress);
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       UpdateContent_EmptyContent_Screen2xUsed) {
  // Give the page a tree so Screen2x has something to fall back to.
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(tree_id);
  UseReadability();
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  // An empty Readability result should switch to Screen2x.
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kEmpty);

  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_FALSE(model().requires_distillation());
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       UpdateContent_EmptyContentNoTree_SkipsDistillationAttempt) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  UseReadability();
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
  ASSERT_FALSE(model().ContainsActiveTree());

  // Without an active tree, falling back to Screen2x defers instantiating and
  // running Screen2xDistiller until the tree arrives, keeping distillation in
  // progress rather than prematurely reporting kDistillationEmpty.
  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_)).Times(0);
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kEmpty);
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationInProgress);
  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_TRUE(model().requires_distillation());
  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kReadability);

  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationEmpty))
      .Times(1);
  AddTree(tree_id);
  page_handler_.FlushForTesting();

  EXPECT_EQ(
      model().distillation_state(),
      read_anything::mojom::ReadAnythingDistillationState::kDistillationEmpty);
  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_FALSE(model().requires_distillation());
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       OnActiveAXTreeIDChanged_ResetsDistillationMethod) {
  // SetUp distilled with Screen2x. Navigating to a standard web page should
  // replace Screen2xDistiller with ReadabilityDistiller.
  ASSERT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  ASSERT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kScreen2x);

  UseReadability();
  ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kReadability);
  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kReadability);
}

namespace {

// A Screen2x distiller whose result never arrives, like one still waiting on
// the ScreenAI service.
class PendingScreen2xDistiller : public ReadAnythingDistiller {
 public:
  void Distill(const DistillationRequest& request) override {}
  void Reset() override {}
  bool IsDistillationInProgress() const override { return true; }
  read_anything::mojom::DistillationMethod GetDistillationMethod()
      const override {
    return read_anything::mojom::DistillationMethod::kScreen2x;
  }
};

// Creates PendingScreen2xDistiller for Screen2x, and the real distillers
// otherwise.
class PendingScreen2xDistillerFactory : public ReadAnythingDistillerFactory {
 public:
  using ReadAnythingDistillerFactory::ReadAnythingDistillerFactory;

  std::unique_ptr<ReadAnythingDistiller> CreateDistiller(
      read_anything::mojom::DistillationMethod method,
      ReadAnythingDistiller::DistillationCompleteCallback callback) override {
    if (method == read_anything::mojom::DistillationMethod::kScreen2x) {
      return std::make_unique<PendingScreen2xDistiller>();
    }
    return ReadAnythingDistillerFactory::CreateDistiller(method,
                                                         std::move(callback));
  }
};

}  // namespace

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       NavigatingDuringScreen2xDistillation_DoesNotStayPaused) {
  SetDistillerFactory<PendingScreen2xDistillerFactory>();

  // Start a Screen2x distillation on a PDF.
  ui::AXTreeID pdf_tree = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(pdf_tree);
  controller().OnActiveAXTreeIDChanged(pdf_tree, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  ASSERT_TRUE(controller().IsUpdateProcessingPaused());

  // Before it finishes, navigate to a page that uses Readability. This
  // replaces the Screen2x distiller, so its result never arrives.
  UseReadability();
  ui::AXTreeID web_tree = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(web_tree);
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(web_tree, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  page_handler_.FlushForTesting();
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kSuccess,
        "Title", "<p>Body</p>");
  EXPECT_FALSE(controller().IsUpdateProcessingPaused());

  // Link clicks reach the browser.
  EXPECT_CALL(page_handler_, OnLinkClicked(web_tree, 2)).Times(1);
  controller().OnLinkClicked(2);
  page_handler_.FlushForTesting();

  // A later PDF starts distilling.
  ui::AXTreeID next_pdf_tree = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(next_pdf_tree);
  controller().OnActiveAXTreeIDChanged(next_pdf_tree, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);
  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_FALSE(model().requires_distillation());
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       OnActiveAXTreeIDChanged_UsesScreen2xForPDF) {
  UseReadability();
  ReadabilityReply& stale_reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);
  page_handler_.FlushForTesting();
  ASSERT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kReadability);

  // Navigating to a PDF switches to Screen2xDistiller and destroys the
  // in-flight ReadabilityDistiller.
  ui::AXTreeID pdf_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(pdf_tree_id);
  controller().OnActiveAXTreeIDChanged(pdf_tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/true);

  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kScreen2x);

  Reply(stale_reply,
        read_anything::mojom::ReadabilityDistillationResult::kSuccess, "Stale",
        "<p>Stale</p>");
  EXPECT_TRUE(controller().GetReadabilityContentHtml().empty());
}

TEST_F(
    ReadAnythingAppControllerDistillerRefactorTest,
    AccessibilityEventReceived_DocsUrlWhileReadabilityInFlight_SwitchesToScreen2x) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  UseReadability();
  ReadabilityReply& stale_reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId,
                                       /*is_pdf=*/false);
  page_handler_.FlushForTesting();
  ASSERT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kReadability);

  // Discovering the active tree is a Google Doc while Readability is in flight
  // switches to Screen2xDistiller and destroys the in-flight
  // ReadabilityDistiller.
  AddTree(tree_id, DOCS_URL);

  EXPECT_EQ(model().current_content_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_FALSE(model().requires_distillation());

  Reply(stale_reply,
        read_anything::mojom::ReadabilityDistillationResult::kSuccess, "Stale",
        "<p>Stale</p>");
  EXPECT_TRUE(controller().GetReadabilityContentHtml().empty());
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       TreeChange_StaleReadabilityReply_IsIgnored) {
  UseReadability();
  ReadabilityReply& stale_reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  // Navigating again supersedes the first request.
  ReadabilityReply& fresh_reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  // The first request's late reply must not show stale content.
  Reply(stale_reply,
        read_anything::mojom::ReadabilityDistillationResult::kSuccess, "Stale",
        "<p>Stale</p>");
  EXPECT_FALSE(model().readability_distillation_complete_for_current_tree());
  EXPECT_TRUE(controller().GetReadabilityContentHtml().empty());

  Reply(fresh_reply,
        read_anything::mojom::ReadabilityDistillationResult::kSuccess, "Fresh",
        "<p>Fresh</p>");
  EXPECT_EQ(controller().GetReadabilityContentHtml(), "<p>Fresh</p>");
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       OnDestruct_PendingReadabilityReply_IsDropped) {
  UseReadability();
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(ui::AXTreeID::CreateNewAXTreeID(),
                                       ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  // The reply arrives after the controller is torn down and must be dropped.
  controller().OnDestruct();
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kSuccess,
        "Title", "<p>Content</p>");

  EXPECT_TRUE(controller().GetReadabilityContentHtml().empty());
}

class ReadAnythingAppControllerDistillerRefactorSelectTextTest
    : public ReadAnythingAppControllerDistillerRefactorTest {
 public:
  void SetUp() override {
    ReadAnythingAppControllerDistillerRefactorTest::SetUp();

    // Start every test from a page that Readability already distilled. The URL
    // is what decides whether a later request is redundant.
    tree_id_ = ui::AXTreeID::CreateNewAXTreeID();
    AddTree(tree_id_, "https://example.com/page");
    UseReadability();
    ReadabilityReply& reply = ExpectReadabilityRequest();
    controller().OnActiveAXTreeIDChanged(tree_id_, ukm::kInvalidSourceId,
                                         false);
    page_handler_.FlushForTesting();
    Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kSuccess,
          "Title", "<p>Content</p>");
    ASSERT_TRUE(model().readability_distillation_complete_for_current_tree());
    VerifyAndClearPageHandlerExpectations();
  }
};

TEST_F(ReadAnythingAppControllerDistillerRefactorSelectTextTest,
       ProcessModelUpdates_Readability_RequiresDistillation) {
  // Simulate a page event (e.g. kLoadComplete) that asks for a re-distill.
  model().set_readability_distillation_complete_for_current_tree(false);
  model().set_requires_readability_distillation(true);
  ReadabilityReply& reply = ExpectReadabilityRequest(
      read_anything::mojom::ReadabilityDistillationReason::kRedistill);

  ProcessModelUpdates();
  page_handler_.FlushForTesting();

  EXPECT_FALSE(model().requires_readability_distillation());
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kSuccess,
        "Title", "<p>New content</p>");
  EXPECT_EQ(controller().GetReadabilityContentHtml(), "<p>New content</p>");
}

TEST_F(ReadAnythingAppControllerDistillerRefactorSelectTextTest,
       ProcessModelUpdates_Readability_AvoidsRedundantDistillation) {
  // The URL hasn't changed since SetUp's distillation, so no new request.
  model().set_requires_readability_distillation(true);
  EXPECT_CALL(page_handler_,
              RequestReadabilityDistillation(testing::_, testing::_))
      .Times(0);

  ProcessModelUpdates();
  page_handler_.FlushForTesting();

  EXPECT_TRUE(model().readability_distillation_complete_for_current_tree());
}

TEST_F(
    ReadAnythingAppControllerDistillerRefactorSelectTextTest,
    ProcessModelUpdates_Readability_SameDocumentNavigationTriggersDistillation) {
  // Simulate an SPA navigation that changes the root URL on the same tree.
  AddTree(tree_id_, "https://example.com/page2");
  model().set_requires_readability_distillation(true);
  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationInProgress))
      .Times(1);
  ReadabilityReply& reply = ExpectReadabilityRequest(
      read_anything::mojom::ReadabilityDistillationReason::kRedistill);

  ProcessModelUpdates();
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationInProgress);
  EXPECT_FALSE(model().requires_readability_distillation());

  VerifyAndClearPageHandlerExpectations();
  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationWithContent))
      .Times(1);
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kSuccess,
        "Title 2", "<p>Page 2 content</p>");
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent);
  EXPECT_EQ(controller().GetReadabilityContentHtml(), "<p>Page 2 content</p>");
}

TEST_F(ReadAnythingAppControllerDistillerRefactorSelectTextTest,
       UpdateContent_SpeechPlaying_DefersDistillation) {
  base::test::ScopedFeatureList improved_ui_feature_list{
      features::kReadAnythingImprovedUi};
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(tree_id);
  ReadabilityReply& deferred_reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  // Speech is playing when the reply arrives, so completing distillation is
  // deferred until speech stops, while distillation state transitions to
  // kDistillationWithContent so stopping speech is not blocked.
  controller().OnIsSpeechActiveChanged(true);
  Reply(deferred_reply,
        read_anything::mojom::ReadabilityDistillationResult::kSuccess, "Title",
        "<p>Content</p>");

  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent);
  EXPECT_TRUE(model().requires_readability_distillation());
  EXPECT_FALSE(model().readability_distillation_complete_for_current_tree());

  // Stopping speech triggers a re-distillation.
  ReadabilityReply& redistill_reply = ExpectReadabilityRequest(
      read_anything::mojom::ReadabilityDistillationReason::kRedistill);
  controller().OnIsSpeechActiveChanged(false);
  page_handler_.FlushForTesting();

  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationInProgress);
  EXPECT_FALSE(model().requires_readability_distillation());
  Reply(redistill_reply,
        read_anything::mojom::ReadabilityDistillationResult::kSuccess, "Title",
        "<p>Content</p>");
  EXPECT_EQ(model().distillation_state(),
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationWithContent);
  EXPECT_TRUE(model().readability_distillation_complete_for_current_tree());
}

TEST_F(
    ReadAnythingAppControllerDistillerRefactorTest,
    LoadCompleteWhileReadabilityInFlight_SetsRequiresReadabilityDistillation) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(tree_id);
  UseReadability();
  ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  SendLoadComplete(tree_id);

  // Update processing is paused while Readability is in flight, so the flag
  // stays set instead of starting a re-distill.
  EXPECT_TRUE(model().requires_readability_distillation());
}

TEST_F(
    ReadAnythingAppControllerDistillerRefactorTest,
    UpdateContent_EmptyContentWithPendingLoadComplete_ClearsReadabilityFlag) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(tree_id);
  UseReadability();
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
  SendLoadComplete(tree_id);

  // Falls back to Screen2x, which finishes synchronously and processes model
  // updates. The leftover flag must not reach the Screen2x distiller.
  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kEmpty);

  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kScreen2x);
  EXPECT_FALSE(model().requires_readability_distillation());
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       ProcessModelUpdates_NextMethodScreen2x_IgnoresReadabilityFlag) {
  // The fixture starts on Screen2x.
  ASSERT_EQ(model().next_distillation_method(),
            read_anything::mojom::DistillationMethod::kScreen2x);

  // A leftover Readability flag must not be sent to the Screen2x distiller,
  // which requires a tree. The strict page handler mock fails on any
  // Readability request.
  model().set_requires_readability_distillation(true);
  ProcessModelUpdates();
  page_handler_.FlushForTesting();

  EXPECT_EQ(active_distiller()->GetDistillationMethod(),
            read_anything::mojom::DistillationMethod::kScreen2x);
}

TEST_F(ReadAnythingAppControllerDistillerRefactorTest,
       OnActiveAXTreeIDChanged_UnknownTreeCancelsReadability) {
  ui::AXTreeID tree_id = ui::AXTreeID::CreateNewAXTreeID();
  AddTree(tree_id);
  UseReadability();
  ReadabilityReply& reply = ExpectReadabilityRequest();
  controller().OnActiveAXTreeIDChanged(tree_id, ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();
  VerifyAndClearPageHandlerExpectations();

  EXPECT_CALL(page_handler_,
              OnDistillationStateChanged(
                  read_anything::mojom::ReadAnythingDistillationState::
                      kDistillationEmpty))
      .Times(1);
  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, false);
  page_handler_.FlushForTesting();

  Reply(reply, read_anything::mojom::ReadabilityDistillationResult::kSuccess,
        "Old Title", "<p>Old content</p>");
  EXPECT_TRUE(model().readability_content_html().empty());
  EXPECT_EQ(
      model().distillation_state(),
      read_anything::mojom::ReadAnythingDistillationState::kDistillationEmpty);
}

TEST_F(ReadAnythingAppControllerTest, IsInSelectionMode) {
  model().set_side_panel_distillation_mode_for_testing(
      ReadAnythingAppModel::SidePanelDistillationMode::kMainContent);
  EXPECT_FALSE(controller().IsInSelectionMode());

  model().set_side_panel_distillation_mode_for_testing(
      ReadAnythingAppModel::SidePanelDistillationMode::kSelection);
  EXPECT_TRUE(controller().IsInSelectionMode());

  model().set_side_panel_distillation_mode_for_testing(
      ReadAnythingAppModel::SidePanelDistillationMode::kMainContent);
  EXPECT_FALSE(controller().IsInSelectionMode());
}
