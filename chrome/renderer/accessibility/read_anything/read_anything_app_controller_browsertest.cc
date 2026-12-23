// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/accessibility/read_anything/read_anything_app_controller.h"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/common/read_anything/read_anything.mojom-shared.h"
#include "chrome/common/read_anything/read_anything_util.h"
#include "chrome/common/read_anything/read_anything_webui_enums.mojom-shared.h"
#include "chrome/renderer/accessibility/ax_tree_distiller.h"
#include "chrome/renderer/accessibility/read_anything/read_aloud_app_model.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_test_utils.h"
#include "chrome/test/base/chrome_render_view_test.h"
#include "components/translate/core/common/translate_features.h"
#include "content/public/renderer/render_frame.h"
#include "gin/converter.h"
#include "gin/dictionary.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/strings/grit/services_strings.h"
#include "testing/gmock/include/gmock/gmock.h"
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
#include "v8/include/v8-context.h"
#include "v8/include/v8-microtask-queue.h"

namespace {}  // namespace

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
using testing::IsEmpty;
using testing::Mock;

class ReadAnythingAppControllerTest : public ChromeRenderViewTest {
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

  void SetUp() override {
    ChromeRenderViewTest::SetUp();
    content::RenderFrame* render_frame =
        content::RenderFrame::FromWebFrame(GetMainFrame());
    controller_ = ReadAnythingAppController::Install(render_frame);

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

    // Set distiller for testing.
    auto distiller = std::make_unique<MockAXTreeDistiller>(render_frame);
    distiller_ = distiller.get();
    controller_->distiller_ = std::move(distiller);

    // Create a tree id.
    tree_id_ = ui::AXTreeID::CreateNewAXTreeID();

    // Open Reading Mode so distillation is not paused.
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
    // `controller_` owns `distiller_` and RenderFrame (indirectly) owns
    // `controller_`: it is a garbage-collected object owned by Oilpan and its
    // lifetime is tied to the RenderFrame's lifetime.
    controller_ = nullptr;
    distiller_ = nullptr;
    ChromeRenderViewTest::TearDown();
  }

  ReadAnythingAppController& controller() { return *controller_; }
  ReadAnythingAppModel& model() { return controller_->model_; }
  ReadAloudAppModel& read_aloud_model() {
    return controller_->read_aloud_model_;
  }

  void Distill() { controller_->Distill(); }
  void LogSpeechStop(int source) { controller_->LogSpeechStop(source); }
  void ProcessModelUpdates() { controller_->ProcessModelUpdates(); }
  bool IsPdfDrawDebouncerRunning() const {
    return controller_->pdf_draw_debouncer_->IsRunning();
  }
  bool IsNodePendingDeletion(ui::AXNodeID node_id) {
    return model().displayed_nodes_pending_deletion().contains(node_id);
  }
  void VerifyAndClearPageHandlerExpectations() {
    page_handler_.FlushForTesting();
    Mock::VerifyAndClearExpectations(&page_handler_);
    EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
        .Times(testing::AnyNumber());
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

  void SendUpdateWithNodes(std::vector<ui::AXNodeData> nodes) {
    ui::AXTreeUpdate update;
    test::SetUpdateTreeID(&update, tree_id_);
    update.nodes = nodes;
    AccessibilityEventReceived({std::move(update)});
  }

  void EnableReadAnythingTranslation() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitAndEnableFeature(
        features::kReadAnythingTranslation);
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

  struct V8Environment {
    explicit V8Environment(blink::WebLocalFrame* frame)
        : isolate(frame->GetAgentGroupScheduler()->Isolate()),
          handle_scope(isolate),
          context(frame->MainWorldScriptContext()),
          context_scope(context) {}

    raw_ptr<v8::Isolate> isolate;
    v8::HandleScope handle_scope;
    v8::Local<v8::Context> context;
    v8::Context::Scope context_scope;
  };

  std::unique_ptr<V8Environment> SetUpV8Environment() {
    return std::make_unique<V8Environment>(GetMainFrame());
  }

  static constexpr ui::AXNodeID kId1 = 2;
  static constexpr ui::AXNodeID kId2 = 3;
  static constexpr ui::AXNodeID kId3 = 4;
  static constexpr ui::AXNodeID kId4 = 12;
  static constexpr ui::AXNodeID kId5 = 100;

  std::optional<read_anything::mojom::DistillationMethod>
      forced_distillation_method_;

  ui::AXTreeID tree_id_;
  raw_ptr<MockAXTreeDistiller> distiller_ = nullptr;
  testing::StrictMock<MockReadAnythingUntrustedPageHandler> page_handler_;
  // TODO(crbug.com/571979322): Migrate these tests off the legacy `distiller_`
  // hook and remove this override once kReadAnythingDistillerRefactor is
  // removed.
  base::test::ScopedFeatureList distiller_refactor_feature_list_{
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kReadAnythingDistillerRefactor}};
  base::test::ScopedFeatureList scoped_feature_list_;

  // ReadAnythingAppController constructor and destructor are protected so
  // it's not accessible by std::make_unique.
  raw_ptr<ReadAnythingAppController> controller_ = nullptr;
};

TEST_F(ReadAnythingAppControllerTest, GetImageBitmap_ValidNode) {
  ui::AXNodeData node;
  node.id = 2;
  node.role = ax::mojom::Role::kImage;
  node.relative_bounds.bounds = gfx::RectF(0, 0, 100, 100);
  SendUpdateWithNodes({std::move(node)});

  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);
  controller().OnImageDataDownloaded(tree_id_, 2, bitmap);

  auto v8_env = SetUpV8Environment();

  v8::Local<v8::Value> result = controller().GetImageBitmap(2);
  EXPECT_FALSE(result->IsUndefined());
  EXPECT_TRUE(result->IsObject());
}

class ReadAnythingAppControllerReadabilityTest
    : public ReadAnythingAppControllerTest {
 public:
  ReadAnythingAppControllerReadabilityTest() = default;
  ~ReadAnythingAppControllerReadabilityTest() override = default;

  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        {features::kReadAnythingWithReadability}, {});

    ChromeRenderViewTest::SetUp();
    content::RenderFrame* render_frame =
        content::RenderFrame::FromWebFrame(GetMainFrame());
    controller_ = ReadAnythingAppController::Install(render_frame);

    // Set the page handler for testing.
    controller_->page_handler_.reset();
    controller_->page_handler_.Bind(page_handler_.BindNewPipeAndPassRemote());
    EXPECT_CALL(page_handler_, OnDistillationStateChanged(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(page_handler_, OnDistillationStatus(testing::_, testing::_))
        .Times(testing::AnyNumber());

    // Set distiller for testing.
    auto distiller = std::make_unique<MockAXTreeDistiller>(render_frame);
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
  }
};

TEST_F(ReadAnythingAppControllerReadabilityTest,
       GetReadabilityAnchors_ReturnsCorrectMapping) {
  std::string url = "https://www.google.com";
  std::string link_text = "Google Homepage";
  std::string title_text = "Google Search Tooltip";
  std::string text_before = "Visit ";
  std::string text_after = " now.";

  ui::AXNodeData text_prev;
  text_prev.id = 2;
  text_prev.role = ax::mojom::Role::kStaticText;
  text_prev.SetName(text_before);

  ui::AXNodeData link_node;
  link_node.id = 3;
  link_node.role = ax::mojom::Role::kLink;
  link_node.SetName(link_text);
  link_node.AddStringAttribute(ax::mojom::StringAttribute::kUrl, url);
  link_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlId,
                               "link-id-1");
  link_node.AddStringAttribute(ax::mojom::StringAttribute::kLinkTarget,
                               "_blank");
  link_node.AddStringAttribute(ax::mojom::StringAttribute::kTooltip,
                               title_text);

  ui::AXNodeData text_next;
  text_next.id = 4;
  text_next.role = ax::mojom::Role::kStaticText;
  text_next.SetName(text_after);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {text_prev.id, link_node.id, text_next.id};

  SendUpdateWithNodes({std::move(root), std::move(text_prev),
                       std::move(link_node), std::move(text_next)});
  model().set_should_extract_anchors_from_tree_for_readability(true);
  model().ProcessAXTreeAnchors();
  auto v8_env = SetUpV8Environment();
  v8::MicrotasksScope microtasks_scope(
      v8_env->isolate, v8_env->context->GetMicrotaskQueue(),
      v8::MicrotasksScope::kDoNotRunMicrotasks);

  v8::Local<v8::Value> result = controller().GetReadabilityAnchors();

  // Verify that the result is a V8 object mapping URLs to arrays of anchor
  // objects extracted from the active accessibility tree.
  ASSERT_TRUE(result->IsObject());
  v8::Local<v8::Object> result_obj = result.As<v8::Object>();
  gin::Dictionary result_dict(v8_env->isolate, result_obj);
  v8::Local<v8::Value> array_val;

  // Verify that the object contains an entry for the anchor URL.
  EXPECT_TRUE(result_dict.Get(url, &array_val));
  ASSERT_TRUE(array_val->IsArray());
  v8::Local<v8::Array> array = array_val.As<v8::Array>();
  EXPECT_EQ(array->Length(), 1u);

  // Verify that the link object properties match the AX node data.
  v8::Local<v8::Value> item = array->Get(v8_env->context, 0).ToLocalChecked();
  ASSERT_TRUE(item->IsObject());
  v8::Local<v8::Object> link_obj = item.As<v8::Object>();
  gin::Dictionary link_dict(v8_env->isolate, link_obj);
  int axId;
  EXPECT_TRUE(link_dict.Get("axId", &axId));
  EXPECT_EQ(axId, 3);
  std::string htmlId, target, title, name, textBefore, textAfter;
  EXPECT_TRUE(link_dict.Get("htmlId", &htmlId));
  EXPECT_EQ(htmlId, "link-id-1");
  EXPECT_TRUE(link_dict.Get("target", &target));
  EXPECT_EQ(target, "_blank");
  EXPECT_TRUE(link_dict.Get("title", &title));
  EXPECT_EQ(title, title_text);
  EXPECT_TRUE(link_dict.Get("name", &name));
  EXPECT_EQ(name, link_text);
  EXPECT_TRUE(link_dict.Get("textBefore", &textBefore));
  EXPECT_EQ(textBefore, text_before);
  EXPECT_TRUE(link_dict.Get("textAfter", &textAfter));
  EXPECT_EQ(textAfter, text_after);

  // Keys must match `AxTreeAnchorMetadata` in read_anything.d.ts, so adding or
  // renaming a key also needs a matching change there.
  std::vector<std::string> keys;
  ASSERT_TRUE(gin::ConvertFromV8(
      v8_env->isolate,
      link_obj->GetOwnPropertyNames(v8_env->context).ToLocalChecked(), &keys));
  EXPECT_THAT(keys,
              testing::UnorderedElementsAre("axId", "htmlId", "target", "title",
                                            "name", "textBefore", "textAfter"));
}

TEST_F(ReadAnythingAppControllerReadabilityTest,
       GetAXMapping_ReturnsCorrectMapping) {
  ui::AXNodeData node;
  node.id = 2;
  node.role = ax::mojom::Role::kStaticText;
  node.SetName("Hello world");
  SendUpdateWithNodes({std::move(node)});

  controller().OnRenderedTextBlocksAvailable({u"Hello world"});

  auto v8_env = SetUpV8Environment();

  v8::MicrotasksScope microtasks_scope(
      v8_env->isolate, v8_env->context->GetMicrotaskQueue(),
      v8::MicrotasksScope::kDoNotRunMicrotasks);

  v8::Local<v8::Value> result = controller().GetAXMapping(0);

  ASSERT_TRUE(result->IsArray());
  v8::Local<v8::Array> array = result.As<v8::Array>();
  EXPECT_EQ(array->Length(), 1u);

  // Verify the dictionary contents
  v8::Local<v8::Value> item = array->Get(v8_env->context, 0).ToLocalChecked();
  ASSERT_TRUE(item->IsObject());
  v8::Local<v8::Object> obj = item.As<v8::Object>();
  gin::Dictionary dict(v8_env->isolate, obj);
  int axNodeId, start, end, axNodeOffset;
  EXPECT_TRUE(dict.Get("axNodeId", &axNodeId));
  EXPECT_TRUE(dict.Get("start", &start));
  EXPECT_TRUE(dict.Get("end", &end));
  EXPECT_TRUE(dict.Get("axNodeOffset", &axNodeOffset));
  EXPECT_EQ(axNodeId, 2);
  EXPECT_EQ(start, 0);
  EXPECT_EQ(end, 11);
  EXPECT_EQ(axNodeOffset, 0);
}

// Like speech_controller.ts, stops speech when Reading Mode closes, which
// synchronously reports that speech stopped.
constexpr char kReadingModeWillCloseStopsSpeech[] =
    "chrome.readingMode.readingModeWillClose = () => {"
    "  chrome.readingMode.onIsSpeechActiveChanged(false);"
    "};";

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeHidden_WhileSpeaking_DoesNotDistill) {
  ExecuteJavaScriptForTests(kReadingModeWillCloseStopsSpeech);
  // Screen2x distills the page, so an update can require a distillation.
  model().set_next_distillation_method(
      read_anything::mojom::DistillationMethod::kScreen2x);

  // An update that needs a distillation arrives while speech plays.
  controller().OnIsSpeechActiveChanged(true);
  model().set_requires_distillation(true);

  // Closing Reading Mode stops speech after it's hidden, so it doesn't
  // distill.
  EXPECT_CALL(*distiller_, Distill).Times(0);
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/true,
      read_anything::mojom::ReadAnythingWebUiOwner::kController);
  EXPECT_FALSE(read_aloud_model().speech_playing());
}

TEST_F(ReadAnythingAppControllerTest,
       OnPresentationTransitioned_WhileSpeaking_KeepsSpeaking) {
  ExecuteJavaScriptForTests(kReadingModeWillCloseStopsSpeech);
  controller().OnIsSpeechActiveChanged(true);

  // Moving Reading Mode to the other presentation doesn't close it, so speech
  // keeps playing.
  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kReadAnythingTogglePresentationButton,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);
  EXPECT_TRUE(read_aloud_model().speech_playing());
  EXPECT_TRUE(model().is_shown());
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShownAndHidden_NotifiesSetIsShown) {
  ExecuteJavaScriptForTests(
      "var isShownCalls = [];"
      "chrome.readingMode.setIsShown = (shown) => { isShownCalls.push(shown); "
      "};");

  // Backgrounding a side-panel tab hides Reading Mode while keeping kSidePanel.
  EXPECT_CALL(page_handler_, AckReadingModeHidden());
  controller().OnReadingModeHidden(
      /*tab_active=*/false,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  int call_count = 0;
  EXPECT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"isShownCalls.length", &call_count));
  EXPECT_EQ(2, call_count);
  int first_call = 1;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"isShownCalls[0] ? 1 : 0",
                                                 &first_call));
  EXPECT_EQ(0, first_call);
  int second_call = 0;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"isShownCalls[1] ? 1 : 0",
                                                 &second_call));
  EXPECT_EQ(1, second_call);
}

TEST_F(ReadAnythingAppControllerTest, OnTabWillDetach_NotifiesSetIsShownFalse) {
  ExecuteJavaScriptForTests(
      "var isShownCalls = [];"
      "chrome.readingMode.setIsShown = (shown) => { isShownCalls.push(shown); "
      "};");

  controller().OnTabWillDetach();

  int call_count = 0;
  EXPECT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"isShownCalls.length", &call_count));
  EXPECT_EQ(1, call_count);
  int first_call = 1;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"isShownCalls[0] ? 1 : 0",
                                                 &first_call));
  EXPECT_EQ(0, first_call);
}

TEST_F(ReadAnythingAppControllerTest,
       OnPresentationTransitioned_DoesNotNotifySetIsShown) {
  ExecuteJavaScriptForTests(
      "var isShownCalls = [];"
      "chrome.readingMode.setIsShown = (shown) => { isShownCalls.push(shown); "
      "};");

  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kReadAnythingTogglePresentationButton,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);

  int call_count = 0;
  EXPECT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"isShownCalls.length", &call_count));
  EXPECT_EQ(0, call_count);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_ListenTrigger_ExecutesSetPlayOnOpen) {
  ExecuteJavaScriptForTests(
      "var setPlayOnOpenCalledCount = 0;"
      "chrome.readingMode.setPlayOnOpen = () => { setPlayOnOpenCalledCount++; "
      "};");

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kListenToThisPageContextMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  int set_play_on_open_called_count = 0;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"setPlayOnOpenCalledCount", &set_play_on_open_called_count));
  EXPECT_EQ(1, set_play_on_open_called_count);
}

TEST_F(ReadAnythingAppControllerTest,
       OnPresentationTransitioned_ListenTrigger_ExecutesSetPlayOnOpen) {
  ExecuteJavaScriptForTests(
      "var setPlayOnOpenCalledCount = 0;"
      "chrome.readingMode.setPlayOnOpen = () => { setPlayOnOpenCalledCount++; "
      "};");

  // A switch applies its open trigger like opening does, so a "Listen to
  // this page" trigger plays on open.
  controller().OnPresentationTransitioned(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kListenToThisPageContextMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kImmersiveOverlay);

  int set_play_on_open_called_count = 0;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"setPlayOnOpenCalledCount", &set_play_on_open_called_count));
  EXPECT_EQ(1, set_play_on_open_called_count);
}

TEST_F(ReadAnythingAppControllerTest,
       OnReadingModeShown_OtherTrigger_DoesNotExecutePlayOnOpen) {
  ExecuteJavaScriptForTests(
      "var playOnOpenCalledCount = 0;"
      "chrome.readingMode.playOnOpen = () => { playOnOpenCalledCount++; };");

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);

  int play_on_open_called_count = 0;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"playOnOpenCalledCount",
                                                 &play_on_open_called_count));
  EXPECT_EQ(0, play_on_open_called_count);
}

TEST_F(
    ReadAnythingAppControllerTest,
    OnReadingModeShown_DuplicateCalls_PreservesAudioPlaybackState_WhenPlaying) {
  ExecuteJavaScriptForTests(
      "var setPlayOnOpenCalledCount = 0;"
      "chrome.readingMode.setPlayOnOpen = () => { setPlayOnOpenCalledCount++; "
      "};");

  EXPECT_CALL(page_handler_, OnReadAloudAudioStateChange(true)).Times(1);
  controller().OnIsSpeechActiveChanged(true);
  controller().OnIsAudioCurrentlyPlayingChanged(true);
  ASSERT_TRUE(read_aloud_model().speech_playing());
  ASSERT_TRUE(read_aloud_model().audio_currently_playing());

  // Duplicate calls with non-listen triggers should preserve playing audio
  // state and not execute setPlayOnOpen.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(read_aloud_model().speech_playing());
  EXPECT_TRUE(read_aloud_model().audio_currently_playing());
  EXPECT_TRUE(model().is_shown());

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(read_aloud_model().speech_playing());
  EXPECT_TRUE(read_aloud_model().audio_currently_playing());
  EXPECT_TRUE(model().is_shown());

  int set_play_on_open_called_count = 0;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"setPlayOnOpenCalledCount", &set_play_on_open_called_count));
  EXPECT_EQ(0, set_play_on_open_called_count);

  // Duplicate calls with the listen trigger should preserve playing audio state
  // and execute setPlayOnOpen each time.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kListenToThisPageContextMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(read_aloud_model().speech_playing());
  EXPECT_TRUE(read_aloud_model().audio_currently_playing());
  EXPECT_TRUE(model().is_shown());
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"setPlayOnOpenCalledCount", &set_play_on_open_called_count));
  EXPECT_EQ(1, set_play_on_open_called_count);

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kListenToThisPageContextMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(read_aloud_model().speech_playing());
  EXPECT_TRUE(read_aloud_model().audio_currently_playing());
  EXPECT_TRUE(model().is_shown());
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"setPlayOnOpenCalledCount", &set_play_on_open_called_count));
  EXPECT_EQ(2, set_play_on_open_called_count);
}

TEST_F(
    ReadAnythingAppControllerTest,
    OnReadingModeShown_DuplicateCalls_PreservesAudioPlaybackState_WhenPaused) {
  ExecuteJavaScriptForTests(
      "var setPlayOnOpenCalledCount = 0;"
      "chrome.readingMode.setPlayOnOpen = () => { setPlayOnOpenCalledCount++; "
      "};");

  // Simulate audio having been started and then stopped/paused.
  EXPECT_CALL(page_handler_, OnReadAloudAudioStateChange(true)).Times(1);
  EXPECT_CALL(page_handler_, OnReadAloudAudioStateChange(false)).Times(1);
  controller().OnIsSpeechActiveChanged(true);
  controller().OnIsAudioCurrentlyPlayingChanged(true);
  controller().OnIsSpeechActiveChanged(false);
  controller().OnIsAudioCurrentlyPlayingChanged(false);
  ASSERT_FALSE(read_aloud_model().speech_playing());
  ASSERT_FALSE(read_aloud_model().audio_currently_playing());

  // Duplicate calls with non-listen triggers should preserve paused audio state
  // and not execute setPlayOnOpen.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_FALSE(read_aloud_model().speech_playing());
  EXPECT_FALSE(read_aloud_model().audio_currently_playing());
  EXPECT_TRUE(model().is_shown());

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kAppMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_FALSE(read_aloud_model().speech_playing());
  EXPECT_FALSE(read_aloud_model().audio_currently_playing());
  EXPECT_TRUE(model().is_shown());

  int set_play_on_open_called_count = 0;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"setPlayOnOpenCalledCount", &set_play_on_open_called_count));
  EXPECT_EQ(0, set_play_on_open_called_count);

  // Duplicate calls with the listen trigger should preserve paused audio state
  // and execute setPlayOnOpen each time.
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kListenToThisPageContextMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_FALSE(read_aloud_model().speech_playing());
  EXPECT_FALSE(read_aloud_model().audio_currently_playing());
  EXPECT_TRUE(model().is_shown());
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"setPlayOnOpenCalledCount", &set_play_on_open_called_count));
  EXPECT_EQ(1, set_play_on_open_called_count);

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::
          kListenToThisPageContextMenu,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_FALSE(read_aloud_model().speech_playing());
  EXPECT_FALSE(read_aloud_model().audio_currently_playing());
  EXPECT_TRUE(model().is_shown());
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"setPlayOnOpenCalledCount", &set_play_on_open_called_count));
  EXPECT_EQ(2, set_play_on_open_called_count);
}

TEST_F(ReadAnythingAppControllerTest,
       OnPhraseBoundariesComputed_ForwardsBoundariesToJavaScript) {
  ExecuteJavaScriptForTests(
      "var receivedRequestId = -1;"
      "var receivedBoundaries = null;"
      "chrome.readingMode.onPhraseBoundariesReady ="
      "    (requestId, boundaries) => {"
      "  receivedRequestId = requestId;"
      "  receivedBoundaries = boundaries;"
      "};");

  controller().OnPhraseBoundariesComputed(/*request_id=*/7, {{0, 12}, {}});

  int received_request_id = -1;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"receivedRequestId",
                                                 &received_request_id));
  EXPECT_EQ(7, received_request_id);
  int boundaries_match = 0;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"JSON.stringify(receivedBoundaries) === '[[0,12],[]]' ? 1 : 0",
      &boundaries_match));
  EXPECT_EQ(1, boundaries_match);
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationStateChanged_ExecutesOnTranslationStateChanged) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  // Record how often the callback runs and the translation state that the
  // WebUI reads from inside it.
  ExecuteJavaScriptForTests(
      "var onTranslationStateChangedCalledCount = 0;"
      "var isContentTranslatedInCallback = -1;"
      "chrome.readingMode.onTranslationStateChanged = () => {"
      "  onTranslationStateChangedCalledCount++;"
      "  isContentTranslatedInCallback ="
      "      chrome.readingMode.isContentTranslated ? 1 : 0;"
      "};");
  int called_count = 0;
  int is_content_translated = -1;

  controller().OnTranslationStateChanged(/*is_translated=*/true);
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"onTranslationStateChangedCalledCount", &called_count));
  EXPECT_EQ(1, called_count);
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"isContentTranslatedInCallback", &is_content_translated));
  EXPECT_EQ(1, is_content_translated);

  controller().OnTranslationStateChanged(/*is_translated=*/false);
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"onTranslationStateChangedCalledCount", &called_count));
  EXPECT_EQ(2, called_count);
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"isContentTranslatedInCallback", &is_content_translated));
  EXPECT_EQ(0, is_content_translated);
}

// TODO(crbug.com/597333580): Re-enable once `base::test::RunUntil` under
// `MOCK_TIME` no longer times out on ASan builds.
#if defined(ADDRESS_SANITIZER)
#define MAYBE_RequestCanTranslate_ExecutesOnCanTranslateChanged \
  DISABLED_RequestCanTranslate_ExecutesOnCanTranslateChanged
#else
#define MAYBE_RequestCanTranslate_ExecutesOnCanTranslateChanged \
  RequestCanTranslate_ExecutesOnCanTranslateChanged
#endif
TEST_F(ReadAnythingAppControllerTest,
       MAYBE_RequestCanTranslate_ExecutesOnCanTranslateChanged) {
  EnableReadAnythingTranslation();
  ExecuteJavaScriptForTests(
      "var onCanTranslateChangedCalledCount = 0;"
      "var lastCanTranslateArg = -1;"
      "chrome.readingMode.onCanTranslateChanged = (canTranslate) => {"
      "  onCanTranslateChangedCalledCount++;"
      "  lastCanTranslateArg = canTranslate ? 1 : 0;"
      "};");
  int called_count = 0;
  int last_arg = -1;

  EXPECT_CALL(page_handler_, CanManuallyTranslate)
      .WillOnce(base::test::RunOnceCallback<0>(true));
  controller().RequestCanTranslate();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ExecuteJavaScriptAndReturnIntValue(
               u"onCanTranslateChangedCalledCount", &called_count) &&
           called_count == 1;
  }));
  EXPECT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"lastCanTranslateArg", &last_arg));
  EXPECT_EQ(1, last_arg);

  EXPECT_CALL(page_handler_, CanManuallyTranslate)
      .WillOnce(base::test::RunOnceCallback<0>(false));
  controller().RequestCanTranslate();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ExecuteJavaScriptAndReturnIntValue(
               u"onCanTranslateChangedCalledCount", &called_count) &&
           called_count == 2;
  }));
  EXPECT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"lastCanTranslateArg", &last_arg));
  EXPECT_EQ(0, last_arg);
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationFailed_WhileAwaiting_NotifiesFailureOnce) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  // Record the translation state each time the WebUI is notified. Going from
  // awaiting straight to failed means the content hidden while awaiting is
  // never shown.
  ExecuteJavaScriptForTests(
      "var translationStates = [];"
      "chrome.readingMode.onTranslationStateChanged = () => {"
      "  translationStates.push(chrome.readingMode.translationState);"
      "};");
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  controller().OnTranslationFailed();

  int count = -1;
  EXPECT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"translationStates.length", &count));
  EXPECT_EQ(2, count);
  int last_state = -1;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"translationStates[translationStates.length - 1]", &last_state));
  EXPECT_EQ(static_cast<int>(ReadAnythingAppModel::TranslationState::kFailed),
            last_state);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationFailed_NotAwaiting_DoesNotNotify) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  ExecuteJavaScriptForTests(
      "var notifiedCount = 0;"
      "chrome.readingMode.onTranslationStateChanged = () => {"
      "  notifiedCount++;"
      "};");
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());

  // Reading mode wasn't opened for the translation, so the untranslated
  // content that's already shown stays shown.
  controller().OnTranslationFailed();

  int notified_count = -1;
  EXPECT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"notifiedCount", &notified_count));
  EXPECT_EQ(0, notified_count);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationStateChanged_Translated_NotifiesFailureCleared) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  ExecuteJavaScriptForTests(
      "var translationState = -1;"
      "chrome.readingMode.onTranslationStateChanged = () => {"
      "  translationState = chrome.readingMode.translationState;"
      "};");
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  controller().OnTranslationFailed();
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kFailed,
            model().translation_state());

  controller().OnTranslationStateChanged(/*is_translated=*/true);

  int translation_state = -1;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"translationState",
                                                 &translation_state));
  EXPECT_EQ(static_cast<int>(ReadAnythingAppModel::TranslationState::kNone),
            translation_state);
  EXPECT_EQ(ReadAnythingAppModel::TranslationState::kNone,
            model().translation_state());
}

TEST_F(ReadAnythingAppControllerTest,
       OnTranslationStateChanged_TranslatedWhileAwaiting_NotifiesOnce) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());
  // Record the state the WebUI reads each time it's notified.
  ExecuteJavaScriptForTests(
      "var notifications = [];"
      "chrome.readingMode.onTranslationStateChanged = () => {"
      "  notifications.push([chrome.readingMode.isContentTranslated ? 1 : 0,"
      "                      chrome.readingMode.translationState]);"
      "};");

  controller().OnTranslationStateChanged(/*is_translated=*/true);

  // The WebUI is notified once, with the content translated and no longer
  // awaiting, so it never sees one without the other.
  int count = -1;
  EXPECT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"notifications.length", &count));
  EXPECT_EQ(1, count);
  int is_content_translated = -1;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"notifications[0][0]",
                                                 &is_content_translated));
  EXPECT_EQ(1, is_content_translated);
  int translation_state = -1;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"notifications[0][1]",
                                                 &translation_state));
  EXPECT_EQ(static_cast<int>(ReadAnythingAppModel::TranslationState::kNone),
            translation_state);
}

TEST_F(ReadAnythingAppControllerTest,
       OnActiveAXTreeIDChanged_UnknownTree_ClearsTranslationBeforeEmpty) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  ASSERT_EQ(ReadAnythingAppModel::TranslationState::kAwaiting,
            model().translation_state());

  ExecuteJavaScriptForTests(
      "var events = [];"
      "chrome.readingMode.showLoading = () => events.push('showLoading');"
      "chrome.readingMode.onTranslationStateChanged = () => "
      "  events.push('translationState=' + "
      "chrome.readingMode.translationState);"
      "chrome.readingMode.showEmpty = () => events.push('showEmpty');");

  controller().OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                       ukm::kInvalidSourceId, /*is_pdf=*/false);

  auto v8_env = SetUpV8Environment();
  std::vector<std::string> events;
  ASSERT_TRUE(gin::Dictionary(v8_env->isolate, v8_env->context->Global())
                  .Get("events", &events));
  const std::string cleared_state =
      "translationState=" + base::NumberToString(static_cast<int>(
                                ReadAnythingAppModel::TranslationState::kNone));
  EXPECT_THAT(events,
              testing::ElementsAre("showLoading", cleared_state, "showEmpty"));
}

TEST_F(ReadAnythingAppControllerTest, TranslationState_ExposedToJavaScript) {
  base::test::ScopedFeatureList feature_list(translate::kEnableTranslatePdf);
  int translation_state = -1;
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"chrome.readingMode.translationState", &translation_state));
  EXPECT_EQ(static_cast<int>(ReadAnythingAppModel::TranslationState::kNone),
            translation_state);

  controller().OnReadingModeShown(
      read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation,
      read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel);
  EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"chrome.readingMode.translationState", &translation_state));
  EXPECT_EQ(static_cast<int>(ReadAnythingAppModel::TranslationState::kAwaiting),
            translation_state);
}

TEST_F(ReadAnythingAppControllerTest,
       IsTranslatePdfEnabled_ExposedToJavaScript) {
  int enabled = -1;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(translate::kEnableTranslatePdf);
    EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
        u"chrome.readingMode.isTranslatePdfEnabled ? 1 : 0", &enabled));
    EXPECT_EQ(1, enabled);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(translate::kEnableTranslatePdf);
    EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
        u"chrome.readingMode.isTranslatePdfEnabled ? 1 : 0", &enabled));
    EXPECT_EQ(0, enabled);
  }
}

TEST_F(ReadAnythingAppControllerTest,
       IsReadAnythingSendFeedbackEnabled_ExposedToJavaScript) {
  int enabled = -1;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kReadAnythingSendFeedback);
    EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
        u"chrome.readingMode.isReadAnythingSendFeedbackEnabled ? 1 : 0",
        &enabled));
    EXPECT_EQ(1, enabled);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kReadAnythingSendFeedback);
    EXPECT_TRUE(ExecuteJavaScriptAndReturnIntValue(
        u"chrome.readingMode.isReadAnythingSendFeedbackEnabled ? 1 : 0",
        &enabled));
    EXPECT_EQ(0, enabled);
  }
}

TEST_F(ReadAnythingAppControllerTest, OnSendFeedback_ExposedToJavaScript) {
  base::test::ScopedFeatureList feature_list(
      features::kReadAnythingSendFeedback);
  EXPECT_CALL(page_handler_, OnSendFeedback()).Times(1);
  ExecuteJavaScriptForTests("chrome.readingMode.onSendFeedback();");
  page_handler_.FlushForTesting();
}

class ReadAnythingAppControllerAiPlaybackFeedbackEnabledTest
    : public ReadAnythingAppControllerTest {
 public:
  explicit ReadAnythingAppControllerAiPlaybackFeedbackEnabledTest(
      std::vector<base::test::FeatureRef> enabled_features =
          {features::kReadAnythingReadAloudExperimentalPlaybackUi},
      std::vector<base::test::FeatureRef> disabled_features = {
          features::kReadAnythingAiPlaybackFeedbackOther}) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }
};

TEST_F(ReadAnythingAppControllerAiPlaybackFeedbackEnabledTest,
       SendAiPlaybackFeedback_ForwardsMappedNegativeReasons) {
  // Other free-text is stripped while kReadAnythingAiPlaybackFeedbackOther is
  // disabled by default.
  auto expected = read_anything::mojom::AiPlaybackFeedback::NewNegative(
      read_anything::mojom::AiPlaybackNegativeFeedbackReasons::New(
          /*not_factually_correct=*/true, /*bad_voice=*/true,
          /*not_engaging=*/true, /*offensive_content=*/true,
          /*technical_issue=*/true, /*other_text=*/std::nullopt));
  EXPECT_CALL(page_handler_,
              OnAiPlaybackFeedback(testing::Eq(std::ref(expected))))
      .Times(1);

  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback("
      "  false,"
      "  ['not-factually-correct', 'bad-voice', 'bad-voice', 'not-engaging',"
      "   'offensive-content', 'technical-issue', 'unknown-key'],"
      "  '  Needs clearer\\0 pacing  ');");
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerAiPlaybackFeedbackEnabledTest,
       SendAiPlaybackFeedback_IgnoresEmptyOrUnknownNegativeReasons) {
  EXPECT_CALL(page_handler_, OnAiPlaybackFeedback).Times(0);
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(false, [], '');");
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(false, ['unknown-key'], '');");
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(false, [], 'text');");
  page_handler_.FlushForTesting();
}

class ReadAnythingAppControllerAiPlaybackFeedbackOtherEnabledTest
    : public ReadAnythingAppControllerAiPlaybackFeedbackEnabledTest {
 public:
  ReadAnythingAppControllerAiPlaybackFeedbackOtherEnabledTest()
      : ReadAnythingAppControllerAiPlaybackFeedbackEnabledTest(
            {features::kReadAnythingReadAloudExperimentalPlaybackUi,
             features::kReadAnythingAiPlaybackFeedbackOther},
            /*disabled_features=*/{}) {}
};

TEST_F(ReadAnythingAppControllerAiPlaybackFeedbackOtherEnabledTest,
       SendAiPlaybackFeedback_ForwardsSanitizedOtherText) {
  auto expected_sanitized =
      read_anything::mojom::AiPlaybackFeedback::NewNegative(
          read_anything::mojom::AiPlaybackNegativeFeedbackReasons::New(
              /*not_factually_correct=*/false, /*bad_voice=*/false,
              /*not_engaging=*/false, /*offensive_content=*/false,
              /*technical_issue=*/false,
              /*other_text=*/"Needs \xEF\xBF\xBE clearer pacing"));
  auto expected_surrogate =
      read_anything::mojom::AiPlaybackFeedback::NewNegative(
          read_anything::mojom::AiPlaybackNegativeFeedbackReasons::New(
              /*not_factually_correct=*/false, /*bad_voice=*/false,
              /*not_engaging=*/false, /*offensive_content=*/false,
              /*technical_issue=*/false,
              /*other_text=*/"\xEF\xBF\xBD"));
  auto expected_truncated =
      read_anything::mojom::AiPlaybackFeedback::NewNegative(
          read_anything::mojom::AiPlaybackNegativeFeedbackReasons::New(
              /*not_factually_correct=*/false, /*bad_voice=*/false,
              /*not_engaging=*/false, /*offensive_content=*/false,
              /*technical_issue=*/false,
              /*other_text=*/
              std::string(kMaxAiPlaybackFeedbackOtherTextBytes, 'a')));
  EXPECT_CALL(page_handler_,
              OnAiPlaybackFeedback(testing::Eq(std::ref(expected_sanitized))))
      .Times(1);
  EXPECT_CALL(page_handler_,
              OnAiPlaybackFeedback(testing::Eq(std::ref(expected_surrogate))))
      .Times(1);
  EXPECT_CALL(page_handler_,
              OnAiPlaybackFeedback(testing::Eq(std::ref(expected_truncated))))
      .Times(1);

  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback("
      "  false, [], '  Needs \\uFFFE clearer\\0 pacing  ');");
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(false, [], '   ');");
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(false, [], '  \\0  ');");
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(false, [], '\\uD800');");
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback("
      "  false, [], 'a'.repeat(" +
      base::NumberToString(kMaxAiPlaybackFeedbackOtherTextBytes + 100) + "));");
  page_handler_.FlushForTesting();
}

TEST_F(ReadAnythingAppControllerAiPlaybackFeedbackEnabledTest,
       SendAiPlaybackFeedback_ForwardsPositiveFeedback) {
  auto expected = read_anything::mojom::AiPlaybackFeedback::NewPositive({});
  EXPECT_CALL(page_handler_,
              OnAiPlaybackFeedback(testing::Eq(std::ref(expected))))
      .Times(1);
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(true, ['bad-voice'], "
      "'text');");
  page_handler_.FlushForTesting();
}

class ReadAnythingAppControllerAiPlaybackFeedbackDisabledTest
    : public ReadAnythingAppControllerTest {
 public:
  ReadAnythingAppControllerAiPlaybackFeedbackDisabledTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kReadAnythingReadAloudExperimentalPlaybackUi);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ReadAnythingAppControllerAiPlaybackFeedbackDisabledTest,
       SendAiPlaybackFeedback_DoesNotForwardWhenFlagDisabled) {
  EXPECT_CALL(page_handler_, OnAiPlaybackFeedback).Times(0);

  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(true, [], '');");
  ExecuteJavaScriptForTests(
      "chrome.readingMode.sendAiPlaybackFeedback(false, ['bad-voice'], '');");
  page_handler_.FlushForTesting();
}
