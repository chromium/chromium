// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/accessibility/annotations/ax_image_annotator.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_discardable_memory_allocator.h"
#include "content/common/frame.mojom.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_frame_observer.h"
#include "content/public/test/frame_load_waiter.h"
#include "content/public/test/test_content_client.h"
#include "content/renderer/accessibility/annotations/ax_annotators_manager.h"
#include "content/renderer/accessibility/render_accessibility_impl.h"
#include "content/renderer/accessibility/render_accessibility_impl_test.h"
#include "content/renderer/accessibility/render_accessibility_manager.h"
#include "content/renderer/render_frame_impl.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/image_annotation/public/mojom/image_annotation.mojom.h"
#include "services/metrics/public/cpp/mojo_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/mojom/ukm_interface.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/scroll/scroll_enums.mojom-shared.h"
#include "third_party/blink/public/web/web_ax_context.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/gfx/geometry/size.h"

namespace content {

using blink::WebAXObject;
using blink::WebDocument;
using testing::ElementsAre;

namespace {

constexpr char kImage1[] =
    "data:image/png;base64,"
    "iVBORw0KGgoAAAANSUhEUgAAAAUAAAAFCAYAAACNbyblAAAAHElEQVQI12P4//8/"
    "w38GIAXDIBKE0DHxgljNBAAO9TXL0Y4OHwAAAABJRU5ErkJggg==";
constexpr char kImage2[] =
    "data:image/png;base64,"
    "iVBORw0KGgoAAAANSUhEUgAAAAoAAAAKCAIAAAACUFjqAAAACXBIWXMAAAsTAAALEwEAmpwYAA"
    "AAB3RJTUUH4gcVABQvx8CBmAAAAB1pVFh0Q29tbWVudAAAAAAAQ3JlYXRlZCB3aXRoIEdJTVBk"
    "LmUHAAAAFUlEQVQY02P8//8/A27AxIAXjFRpAKXjAxH/0Dm5AAAAAElFTkSuQmCC";

// Runs a one-shot callback when layout updates the frame's scroll offset
// synchronously inside UpdateAXForAllDocuments(), quitting via RunLoop rather
// than base::test::RunUntil so RenderViewTest's MOCK_TIME does not advance.
class ScrollOffsetObserver : public RenderFrameObserver {
 public:
  ScrollOffsetObserver(RenderFrame* render_frame, base::OnceClosure callback)
      : RenderFrameObserver(render_frame), callback_(std::move(callback)) {}
  ~ScrollOffsetObserver() override = default;

  void Wait() {
    if (!did_scroll_) {
      run_loop_.Run();
    }
  }

  // RenderFrameObserver:
  void DidChangeScrollOffset(blink::mojom::ScrollType) override {
    did_scroll_ = true;
    base::OnceClosure quit = run_loop_.QuitClosure();
    if (callback_) {
      std::move(callback_).Run();
    }
    std::move(quit).Run();
  }
  void OnDestruct() override {}

 private:
  base::OnceClosure callback_;
  bool did_scroll_ = false;
  base::RunLoop run_loop_;
};

class TestAXImageAnnotator : public AXImageAnnotator {
 public:
  TestAXImageAnnotator(RenderAccessibilityImpl* const render_accessibility)
      : AXImageAnnotator(render_accessibility) {}
  TestAXImageAnnotator(const TestAXImageAnnotator&) = delete;
  TestAXImageAnnotator& operator=(const TestAXImageAnnotator&) = delete;
  ~TestAXImageAnnotator() override = default;

 private:
  std::string GenerateImageSourceId(
      const blink::WebAXObject& image) const override {
    std::string image_id;
    if (image.IsDetached() || image.IsNull() || image.GetNode().IsNull() ||
        image.GetNode().To<blink::WebElement>().IsNull()) {
      ADD_FAILURE() << "Unable to retrieve the image src.";
      return image_id;
    }

    image_id =
        image.GetNode().To<blink::WebElement>().GetAttribute("SRC").Utf8();
    return image_id;
  }
};

class MockImageAnnotationService : public image_annotation::mojom::Annotator {
 public:
  MockImageAnnotationService() = default;
  MockImageAnnotationService(const MockImageAnnotationService&) = delete;
  MockImageAnnotationService& operator=(const MockImageAnnotationService&) =
      delete;
  ~MockImageAnnotationService() override = default;

  mojo::PendingRemote<image_annotation::mojom::Annotator> GetRemote() {
    mojo::PendingRemote<image_annotation::mojom::Annotator> remote;
    receivers_.Add(this, remote.InitWithNewPipeAndPassReceiver());
    return remote;
  }

  void AnnotateImage(
      const std::string& image_id,
      const std::string& /* description_language_tag */,
      mojo::PendingRemote<image_annotation::mojom::ImageProcessor>
          image_processor,
      AnnotateImageCallback callback) override {
    image_ids_.push_back(image_id);
    image_processors_.push_back(
        mojo::Remote<image_annotation::mojom::ImageProcessor>(
            std::move(image_processor)));
    image_processors_.back().set_disconnect_handler(
        base::BindOnce(&MockImageAnnotationService::ResetImageProcessor,
                       base::Unretained(this), image_processors_.size() - 1));
    callbacks_.push_back(std::move(callback));
    if (quit_on_expected_calls_ && callbacks_.size() >= expected_call_count_) {
      std::move(quit_on_expected_calls_).Run();
    }
  }

  // Waits until `callbacks_` contains at least `expected_count` pending
  // requests, quitting via RunLoop::QuitClosure so RenderViewTest's MOCK_TIME
  // does not advance.
  void WaitForCalls(size_t expected_count) {
    if (callbacks_.size() >= expected_count) {
      return;
    }
    expected_call_count_ = expected_count;
    base::RunLoop run_loop;
    quit_on_expected_calls_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void FlushForTesting() { receivers_.FlushForTesting(); }

  // Tests should not delete entries in these lists.
  std::vector<std::string> image_ids_;
  std::vector<mojo::Remote<image_annotation::mojom::ImageProcessor>>
      image_processors_;
  std::vector<AnnotateImageCallback> callbacks_;

 private:
  void ResetImageProcessor(const size_t index) {
    image_processors_[index].reset();
  }

  size_t expected_call_count_ = 0;
  base::OnceClosure quit_on_expected_calls_;
  mojo::ReceiverSet<image_annotation::mojom::Annotator> receivers_;
};

class TestMojoUkmRecorder : public ukm::MojoUkmRecorder {
 public:
  explicit TestMojoUkmRecorder(ukm::mojom::UkmRecorderFactory& factory)
      : MojoUkmRecorder(factory) {}
  ~TestMojoUkmRecorder() override = default;

  void AddEntry(ukm::mojom::UkmEntryPtr entry) override {
    entries_.push_back(std::move(entry));
  }

  const std::vector<ukm::mojom::UkmEntryPtr>& entries() const {
    return entries_;
  }

 private:
  std::vector<ukm::mojom::UkmEntryPtr> entries_;
};

class TestImageAnnotationContentClient : public TestContentClient {
 public:
  using TestContentClient::GetLocalizedString;

  std::u16string GetLocalizedString(
      int /*message_id*/,
      const std::u16string& replacement) override {
    return replacement;
  }
};

image_annotation::mojom::AnnotateImageResultPtr MakeLabelResult(
    const std::string& label) {
  std::vector<image_annotation::mojom::AnnotationPtr> annotations;
  annotations.push_back(image_annotation::mojom::Annotation::New(
      image_annotation::mojom::AnnotationType::kLabel, /*score=*/1.0, label));
  return image_annotation::mojom::AnnotateImageResult::NewAnnotations(
      std::move(annotations));
}

bool HasSucceededAnnotation(const std::vector<ui::AXTreeUpdate>& updates,
                            ui::AXNodeID node_id) {
  for (const ui::AXTreeUpdate& update : updates) {
    for (const ui::AXNodeData& node : update.nodes) {
      if (node.id == node_id &&
          node.GetImageAnnotationStatus() ==
              ax::mojom::ImageAnnotationStatus::kAnnotationSucceeded) {
        return true;
      }
    }
  }
  return false;
}

std::optional<ui::AXNodeData> FindLastNodeData(
    const std::vector<ui::AXTreeUpdate>& updates,
    ui::AXNodeID node_id) {
  std::optional<ui::AXNodeData> found;
  for (const ui::AXTreeUpdate& update : updates) {
    for (const ui::AXNodeData& node : update.nodes) {
      if (node.id == node_id) {
        found = node;
      }
    }
  }
  return found;
}

}  // namespace

class AXImageAnnotatorTest : public RenderAccessibilityImplTest {
 public:
  AXImageAnnotatorTest() = default;
  AXImageAnnotatorTest(const AXImageAnnotatorTest&) = delete;
  AXImageAnnotatorTest& operator=(const AXImageAnnotatorTest&) = delete;
  ~AXImageAnnotatorTest() override = default;

 protected:
  ContentClient* CreateContentClient() override {
    return new TestImageAnnotationContentClient();
  }

  void InstallTestImageAnnotator(RenderAccessibilityImpl* render_accessibility,
                                 MockImageAnnotationService& service) {
    auto annotator =
        std::make_unique<TestAXImageAnnotator>(render_accessibility);
    annotator->BindAnnotatorForTesting(service.GetRemote());
    render_accessibility->ax_annotators_manager_for_testing()
        ->AddAnnotatorForTesting(std::move(annotator));
  }

  TestMojoUkmRecorder* InstallTestUkmRecorder() {
    std::ignore = ukm_factory_.BindNewPipeAndPassReceiver();
    auto recorder = std::make_unique<TestMojoUkmRecorder>(*ukm_factory_);
    TestMojoUkmRecorder* recorder_ptr = recorder.get();
    GetRenderAccessibilityImpl()->ukm_recorder_ = std::move(recorder);
    return recorder_ptr;
  }

  void SetUp() override {
    RenderAccessibilityImplTest::SetUp();
    // TODO(nektar): Add the ability to test the AX action that labels images
    // only once.
    ui::AXMode mode = ui::kAXModeComplete;
    mode.set_mode(ui::AXMode::kLabelImages, true);
    SetMode(mode);
    InstallTestImageAnnotator(GetRenderAccessibilityImpl(),
                              mock_annotator_service());
    AXImageAnnotator::IgnoreProtocolChecksForTesting();
    base::DiscardableMemoryAllocator::SetInstance(
        &discardable_memory_allocator);

    task_environment_.RunUntilIdle();
  }

  void TearDown() override {
    base::DiscardableMemoryAllocator::SetInstance(nullptr);
    GetRenderAccessibilityImpl()
        ->ax_annotators_manager_for_testing()
        ->ClearAnnotatorsForTesting();
    task_environment_.RunUntilIdle();
    RenderAccessibilityImplTest::TearDown();
  }

  MockImageAnnotationService& mock_annotator_service() {
    return mock_annotator_service_;
  }

 private:
  MockImageAnnotationService mock_annotator_service_;
  mojo::Remote<ukm::mojom::UkmRecorderFactory> ukm_factory_;
  base::TestDiscardableMemoryAllocator discardable_memory_allocator;
};

TEST_F(AXImageAnnotatorTest, OnImageAdded) {
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <p>Test document</p>
        <img id="A" src="%s"
            style="width: 200px; height: 150px;">
        <img id="B" src="%s"
            style="visibility: hidden; width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1, kImage2)
                                          .c_str());

  // Every time we call a method on a Mojo interface, a message is posted to the
  // current task queue. We need to ask the queue to drain itself before we
  // check test expectations.
  task_environment_.RunUntilIdle();

  EXPECT_THAT(mock_annotator_service().image_ids_, ElementsAre(kImage1));
  ASSERT_EQ(1u, mock_annotator_service().image_processors_.size());
  EXPECT_TRUE(mock_annotator_service().image_processors_[0].is_bound());
  EXPECT_EQ(1u, mock_annotator_service().callbacks_.size());

  WebDocument document = GetMainFrame()->GetDocument();
  WebAXObject root_obj = WebAXObject::FromWebDocument(document);
  ASSERT_FALSE(root_obj.IsNull());

  // Show node "B".
  ExecuteJavaScriptForTests(
      "document.getElementById('B').style.visibility = 'visible';");
  SendPendingAccessibilityEvents();
  ClearHandledUpdates();

  // This should update the annotations of all images on the page, including the
  // already visible one.
  MarkSubtreeDirty(root_obj);
  SendPendingAccessibilityEvents();

  EXPECT_THAT(mock_annotator_service().image_ids_,
              ElementsAre(kImage1, kImage2, kImage1, kImage2));
  ASSERT_EQ(4u, mock_annotator_service().image_processors_.size());
  EXPECT_TRUE(mock_annotator_service().image_processors_[0].is_bound());
  EXPECT_TRUE(mock_annotator_service().image_processors_[1].is_bound());
  EXPECT_TRUE(mock_annotator_service().image_processors_[2].is_bound());
  EXPECT_TRUE(mock_annotator_service().image_processors_[3].is_bound());
  EXPECT_EQ(4u, mock_annotator_service().callbacks_.size());
}

TEST_F(AXImageAnnotatorTest, OnImageUpdated) {
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <p>Test document</p>
        <img src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1)
                                          .c_str());

  // Every time we call a method on a Mojo interface, a message is posted to the
  // current task queue. We need to ask the queue to drain itself before we
  // check test expectations.
  task_environment_.RunUntilIdle();

  EXPECT_THAT(mock_annotator_service().image_ids_, ElementsAre(kImage1));
  ASSERT_EQ(1u, mock_annotator_service().image_processors_.size());
  EXPECT_TRUE(mock_annotator_service().image_processors_[0].is_bound());
  EXPECT_EQ(1u, mock_annotator_service().callbacks_.size());

  ClearHandledUpdates();
  WebDocument document = GetMainFrame()->GetDocument();
  WebAXObject root_obj = WebAXObject::FromWebDocument(document);
  ASSERT_FALSE(root_obj.IsNull());

  // This should update the annotations of all images on the page.
  MarkSubtreeDirty(root_obj);
  SendPendingAccessibilityEvents();

  EXPECT_THAT(mock_annotator_service().image_ids_,
              ElementsAre(kImage1, kImage1));
  ASSERT_EQ(2u, mock_annotator_service().image_processors_.size());
  EXPECT_TRUE(mock_annotator_service().image_processors_[0].is_bound());
  EXPECT_TRUE(mock_annotator_service().image_processors_[1].is_bound());
  EXPECT_EQ(2u, mock_annotator_service().callbacks_.size());

  // Update node "A".
  ExecuteJavaScriptForTests(
      base::StringPrintf("document.querySelector('img').src = '%s';", kImage2));
  SendPendingAccessibilityEvents();

  ClearHandledUpdates();
  // This should update the annotations of all images on the page, including the
  // now updated image src.
  SendPendingAccessibilityEvents();

  EXPECT_THAT(mock_annotator_service().image_ids_,
              ElementsAre(kImage1, kImage1, kImage2));
  ASSERT_EQ(3u, mock_annotator_service().image_processors_.size());
  EXPECT_TRUE(mock_annotator_service().image_processors_[0].is_bound());
  EXPECT_TRUE(mock_annotator_service().image_processors_[1].is_bound());
  EXPECT_TRUE(mock_annotator_service().image_processors_[2].is_bound());
  EXPECT_EQ(3u, mock_annotator_service().callbacks_.size());
}

class AXImageAnnotatorAsyncActionsTest : public AXImageAnnotatorTest {
 public:
  AXImageAnnotatorAsyncActionsTest() {
    feature_list_.InitAndEnableFeature(features::kAccessibilityAsyncActions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that OnImageAnnotated defers work until layout cleans and safely
// drops the queued callback if the annotator is destroyed when layout updates
// during SendPendingAccessibilityEvents() (tested with both error and
// annotation-result replies).
TEST_F(AXImageAnnotatorAsyncActionsTest,
       OnImageAnnotatedAnnotatorDestroyedDuringUpdate) {
  Resize(gfx::Size(800, 600), /*is_fullscreen=*/false);
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <div id="above" style="height: 200px;"></div>
        <div id="anchor" style="height: 2000px;">Test document</div>
        <img id="A" src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1)
                                          .c_str());
  mock_annotator_service().WaitForCalls(1u);
  ASSERT_EQ(1u, mock_annotator_service().callbacks_.size());

  // Case 1: Annotator destroyed during an error-code reply.
  // Scroll onto #anchor, then grow #above without flushing layout. With
  // kAccessibilityAsyncActions enabled, OnImageAnnotated() defers until
  // SendPendingAccessibilityEvents() flushes layout, triggering scroll
  // anchoring's DidChangeScrollOffset and destroying the annotators before the
  // queued callback drains.
  ExecuteJavaScriptForTests("window.scrollTo(0, 300);");
  SendPendingAccessibilityEvents();

  bool destroyed_on_error = false;
  {
    ScrollOffsetObserver observer(frame(), base::BindLambdaForTesting([&]() {
                                    destroyed_on_error = true;
                                    GetRenderAccessibilityImpl()
                                        ->ax_annotators_manager_for_testing()
                                        ->ClearAnnotatorsForTesting();
                                  }));
    ExecuteJavaScriptForTests(
        "document.getElementById('above').style.height = '500px';");
    EXPECT_FALSE(destroyed_on_error);
    std::move(mock_annotator_service().callbacks_[0])
        .Run(image_annotation::mojom::AnnotateImageResult::NewErrorCode(
            image_annotation::mojom::AnnotateImageError::kFailure));
    mock_annotator_service().FlushForTesting();
    // Verify OnImageAnnotated does not force synchronous layout/re-entrancy.
    EXPECT_FALSE(destroyed_on_error);
    SendPendingAccessibilityEvents();
    observer.Wait();
    EXPECT_TRUE(destroyed_on_error);
  }

  // Case 2: Annotator destroyed during a successful kLabel reply.
  MockImageAnnotationService second_service;
  InstallTestImageAnnotator(GetRenderAccessibilityImpl(), second_service);
  GetRenderAccessibilityImpl()->GetAXContext()->MarkDocumentDirty();
  SendPendingAccessibilityEvents();
  second_service.WaitForCalls(1u);
  ASSERT_EQ(1u, second_service.callbacks_.size());

  bool destroyed_on_success = false;
  {
    ScrollOffsetObserver observer(frame(), base::BindLambdaForTesting([&]() {
                                    destroyed_on_success = true;
                                    GetRenderAccessibilityImpl()
                                        ->ax_annotators_manager_for_testing()
                                        ->ClearAnnotatorsForTesting();
                                  }));
    ExecuteJavaScriptForTests(
        "document.getElementById('above').style.height = '800px';");
    EXPECT_FALSE(destroyed_on_success);

    std::vector<image_annotation::mojom::AnnotationPtr> annotations;
    annotations.push_back(image_annotation::mojom::Annotation::New(
        image_annotation::mojom::AnnotationType::kLabel, /*score=*/1.0,
        "Sample label"));
    std::move(second_service.callbacks_[0])
        .Run(image_annotation::mojom::AnnotateImageResult::NewAnnotations(
            std::move(annotations)));
    second_service.FlushForTesting();
    EXPECT_FALSE(destroyed_on_success);
    SendPendingAccessibilityEvents();
    observer.Wait();
    EXPECT_TRUE(destroyed_on_success);
  }
}

// Regression test for crbug.com/580869107: OnImageAnnotated in a child <iframe>
// defers instead of promoting a synchronous lifecycle update to the parent
// LocalFrameRoot(); when SendPendingAccessibilityEvents() later updates layout
// and detaches the child frame, the queued callback is safely dropped.
TEST_F(AXImageAnnotatorAsyncActionsTest,
       OnImageAnnotatedChildFrameDetachedDuringUpdate) {
  Resize(gfx::Size(800, 600), /*is_fullscreen=*/false);
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <div id="above" style="height: 200px;"></div>
        <div id="anchor" style="height: 2000px;">Anchor text</div>
        <iframe id="victim"
            srcdoc="<p>Child</p><img id='A' src='%s' width='200' height='150'>">
        </iframe>
      </body>
      )HTML",
                                                         kImage1)
                                          .c_str());

  ASSERT_NE(nullptr, GetMainFrame()->FirstChild());
  blink::WebLocalFrame* child_web_frame =
      GetMainFrame()->FirstChild()->ToWebLocalFrame();
  ASSERT_NE(nullptr, child_web_frame);
  auto* child_render_frame =
      static_cast<RenderFrameImpl*>(RenderFrame::FromWebFrame(child_web_frame));
  ASSERT_NE(nullptr, child_render_frame);
  if (child_web_frame->IsLoading()) {
    FrameLoadWaiter(child_render_frame).Wait();
  }
  ASSERT_FALSE(child_web_frame->GetDocument().GetElementById("A").IsNull());

  // Enable accessibility + image labeling on the child RenderFrame and install
  // a TestAXImageAnnotator bound to its own MockImageAnnotationService.
  ui::AXMode mode = ui::kAXModeComplete;
  mode.set_mode(ui::AXMode::kLabelImages, true);
  child_render_frame->GetRenderAccessibilityManager()->SetMode(
      mode,
      /*reset_token=*/1);
  RenderAccessibilityImpl* child_ra =
      child_render_frame->GetRenderAccessibilityManager()
          ->GetRenderAccessibilityImpl();
  ASSERT_NE(nullptr, child_ra);
  child_ra->ax_annotators_manager_for_testing()->ClearAnnotatorsForTesting();

  MockImageAnnotationService child_service;
  InstallTestImageAnnotator(child_ra, child_service);
  child_ra->GetAXContext()->MarkDocumentDirty();
  child_ra->GetAXContext()->UpdateAXForAllDocuments();
  child_service.WaitForCalls(1u);
  ASSERT_EQ(1u, child_service.callbacks_.size());

  // Scroll the parent frame onto #anchor, then grow #above without flushing
  // layout so that scroll anchoring on the parent LocalFrameRoot() fires
  // DidChangeScrollOffset during SendPendingAccessibilityEvents() and detaches
  // the child frame via FrameDetached before the deferred callback drains.
  ExecuteJavaScriptForTests("window.scrollTo(0, 300);");
  SendPendingAccessibilityEvents();

  bool child_detached = false;
  ScrollOffsetObserver parent_observer(
      frame(), base::BindLambdaForTesting([&]() {
        child_detached = true;
        // Clear local pointers before Delete(), which runs FrameDetached() ->
        // render_accessibility_manager_.reset() and deletes child_render_frame.
        RenderFrameImpl* victim = std::exchange(child_render_frame, nullptr);
        child_web_frame = nullptr;
        child_ra = nullptr;
        static_cast<mojom::Frame*>(victim)->Delete(
            mojom::FrameDeleteIntention::kNotMainFrame);
      }));

  ExecuteJavaScriptForTests(
      "document.getElementById('above').style.height = '500px';");
  EXPECT_FALSE(child_detached);

  std::move(child_service.callbacks_[0])
      .Run(image_annotation::mojom::AnnotateImageResult::NewErrorCode(
          image_annotation::mojom::AnnotateImageError::kFailure));
  child_service.FlushForTesting();
  EXPECT_FALSE(child_detached);
  SendPendingAccessibilityEvents();
  parent_observer.Wait();
  EXPECT_TRUE(child_detached);

  EXPECT_EQ(nullptr, GetMainFrame()->FirstChild());
}

// Verifies that hiding an <img> via visibility:hidden before OnImageAnnotated
// runs (leaving the AXObject attached with IsIncludedInTree() == false) does
// not trip DCHECK(obj.IsIncludedInTree()) in MarkDirty().
TEST_F(AXImageAnnotatorTest, OnImageAnnotatedImageHiddenBeforeReply) {
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <p>Test document</p>
        <img id="A" src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1)
                                          .c_str());
  mock_annotator_service().WaitForCalls(1u);
  ASSERT_EQ(1u, mock_annotator_service().callbacks_.size());

  ExecuteJavaScriptForTests(
      "document.getElementById('A').style.visibility = 'hidden';");
  std::move(mock_annotator_service().callbacks_[0])
      .Run(image_annotation::mojom::AnnotateImageResult::NewErrorCode(
          image_annotation::mojom::AnnotateImageError::kFailure));
  SendPendingAccessibilityEvents();

  WebAXObject image_obj = WebAXObject::FromWebNode(
      GetMainFrame()->GetDocument().GetElementById("A"));
  ASSERT_FALSE(image_obj.IsDetached());
  EXPECT_FALSE(image_obj.IsIncludedInTree());
}

// Verifies that OnImageAnnotated records `ErrorBy*` on service errors and
// classifies blank or punctuation-only annotation lists under `EmptyBy*`
// (rather than `SuccessBy*`) without emitting UKM entries.
TEST_F(AXImageAnnotatorTest, OnImageAnnotatedErrorAndEmptyResultHistograms) {
  TestMojoUkmRecorder* ukm_recorder = InstallTestUkmRecorder();
  base::HistogramTester histogram_tester;

  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(
                                          R"HTML(
      <body>
        <img id="err_img" src="%s" style="width: 200px; height: 150px;">
        <img id="empty_img" src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                          kImage1, kImage2)
                                          .c_str());
  mock_annotator_service().WaitForCalls(2u);
  ASSERT_EQ(2u, mock_annotator_service().callbacks_.size());

  std::move(mock_annotator_service().callbacks_[0])
      .Run(image_annotation::mojom::AnnotateImageResult::NewErrorCode(
          image_annotation::mojom::AnnotateImageError::kFailure));
  mock_annotator_service().FlushForTesting();
  SendPendingAccessibilityEvents();
  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.ErrorByMaxDimension", 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.EmptyByMaxDimension", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.SuccessByMaxDimension", 0);
  EXPECT_EQ(0u, ukm_recorder->entries().size());

  std::vector<image_annotation::mojom::AnnotationPtr> empty_annotations;
  empty_annotations.push_back(image_annotation::mojom::Annotation::New(
      image_annotation::mojom::AnnotationType::kOcr, 1.0, ""));
  empty_annotations.push_back(image_annotation::mojom::Annotation::New(
      image_annotation::mojom::AnnotationType::kCaption, 0.9, " ...! "));
  std::move(mock_annotator_service().callbacks_[1])
      .Run(image_annotation::mojom::AnnotateImageResult::NewAnnotations(
          std::move(empty_annotations)));
  mock_annotator_service().FlushForTesting();
  SendPendingAccessibilityEvents();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.EmptyByMaxDimension", 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.EmptyByMinDimension", 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.EmptyByNameLength", 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.EmptyByNonStopNameLength", 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.SuccessByMaxDimension", 0);
  EXPECT_EQ(0u, ukm_recorder->entries().size());
}

// Verifies that blank `kOcr` entries ("") alongside a valid caption or icon
// do not set UKM `OCR = 1`.
TEST_F(AXImageAnnotatorTest, OnImageAnnotatedBlankOcrDoesNotSetUkmOcrFlag) {
  using UkmBuilder = ukm::builders::Accessibility_ImageDescriptions;
  TestMojoUkmRecorder* ukm_recorder = InstallTestUkmRecorder();
  base::HistogramTester histogram_tester;

  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(
                                          R"HTML(
      <body>
        <img id="caption_img" src="%s" style="width: 200px; height: 150px;">
        <img id="icon_img" src="%s" aria-label="+"
            style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                          kImage1, kImage2)
                                          .c_str());
  mock_annotator_service().WaitForCalls(2u);
  ASSERT_EQ(2u, mock_annotator_service().callbacks_.size());

  std::vector<image_annotation::mojom::AnnotationPtr> caption_annotations;
  caption_annotations.push_back(image_annotation::mojom::Annotation::New(
      image_annotation::mojom::AnnotationType::kOcr, 1.0, ""));
  caption_annotations.push_back(image_annotation::mojom::Annotation::New(
      image_annotation::mojom::AnnotationType::kCaption, 0.92,
      "A scenic trail."));
  std::move(mock_annotator_service().callbacks_[0])
      .Run(image_annotation::mojom::AnnotateImageResult::NewAnnotations(
          std::move(caption_annotations)));
  mock_annotator_service().FlushForTesting();
  SendPendingAccessibilityEvents();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.SuccessByMaxDimension", 1);
  ASSERT_EQ(1u, ukm_recorder->entries().size());
  EXPECT_EQ(UkmBuilder::kEntryNameHash, ukm_recorder->entries()[0]->event_hash);
  EXPECT_EQ(0,
            ukm_recorder->entries()[0]->metrics.at(UkmBuilder::kOCRNameHash));
  EXPECT_EQ(1, ukm_recorder->entries()[0]->metrics.at(
                   UkmBuilder::kDescriptionNameHash));
  EXPECT_EQ(0, ukm_recorder->entries()[0]->metrics.at(
                   UkmBuilder::kImageAlreadyHasLabelNameHash));

  std::vector<image_annotation::mojom::AnnotationPtr> icon_annotations;
  icon_annotations.push_back(image_annotation::mojom::Annotation::New(
      image_annotation::mojom::AnnotationType::kOcr, 1.0, ""));
  icon_annotations.push_back(image_annotation::mojom::Annotation::New(
      image_annotation::mojom::AnnotationType::kIcon, 0.95, "ICON_PLUS"));
  std::move(mock_annotator_service().callbacks_[1])
      .Run(image_annotation::mojom::AnnotateImageResult::NewAnnotations(
          std::move(icon_annotations)));
  mock_annotator_service().FlushForTesting();
  SendPendingAccessibilityEvents();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.SuccessByMaxDimension", 2);
  ASSERT_EQ(2u, ukm_recorder->entries().size());
  EXPECT_EQ(0,
            ukm_recorder->entries()[1]->metrics.at(UkmBuilder::kOCRNameHash));
  EXPECT_EQ(0, ukm_recorder->entries()[1]->metrics.at(
                   UkmBuilder::kDescriptionNameHash));
  EXPECT_EQ(1, ukm_recorder->entries()[1]->metrics.at(
                   UkmBuilder::kImageAlreadyHasLabelNameHash));
}

// Verifies that non-empty `kOcr` text sets UKM `OCR = 1` and `Description = 0`.
TEST_F(AXImageAnnotatorTest, OnImageAnnotatedNonEmptyOcrSetsUkmOcrFlag) {
  using UkmBuilder = ukm::builders::Accessibility_ImageDescriptions;
  TestMojoUkmRecorder* ukm_recorder = InstallTestUkmRecorder();
  base::HistogramTester histogram_tester;

  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <p>Test document</p>
        <img id="ocr_img" src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1)
                                          .c_str());
  mock_annotator_service().WaitForCalls(1u);
  ASSERT_EQ(1u, mock_annotator_service().callbacks_.size());

  std::vector<image_annotation::mojom::AnnotationPtr> ocr_annotations;
  ocr_annotations.push_back(image_annotation::mojom::Annotation::New(
      image_annotation::mojom::AnnotationType::kOcr, 0.95, "EXIT 42"));
  std::move(mock_annotator_service().callbacks_[0])
      .Run(image_annotation::mojom::AnnotateImageResult::NewAnnotations(
          std::move(ocr_annotations)));
  mock_annotator_service().FlushForTesting();
  SendPendingAccessibilityEvents();

  histogram_tester.ExpectTotalCount(
      "Accessibility.ImageLabels.SuccessByMaxDimension", 1);
  ASSERT_EQ(1u, ukm_recorder->entries().size());
  EXPECT_EQ(1,
            ukm_recorder->entries()[0]->metrics.at(UkmBuilder::kOCRNameHash));
  EXPECT_EQ(0, ukm_recorder->entries()[0]->metrics.at(
                   UkmBuilder::kDescriptionNameHash));
  EXPECT_EQ(0, ukm_recorder->entries()[0]->metrics.at(
                   UkmBuilder::kImageAlreadyHasLabelNameHash));
}

// Regression test for crbug.com/580869107: in the same dirty-layout batch,
// removing image A completes without crashing while image B (which transiently
// lost its LayoutObject) reattaches and receives its annotation.
TEST_F(AXImageAnnotatorAsyncActionsTest,
       OnImageAnnotatedRemovedAndTransientlyDetachedInSameDirtyBatch) {
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <img id="A" src="%s" style="width: 200px; height: 150px;">
        <img id="B" src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1, kImage2)
                                          .c_str());
  mock_annotator_service().WaitForCalls(2u);
  ASSERT_EQ(2u, mock_annotator_service().callbacks_.size());

  WebDocument document = GetMainFrame()->GetDocument();
  WebAXObject b_obj = WebAXObject::FromWebNode(document.GetElementById("B"),
                                               /*update_layout=*/false);
  ASSERT_FALSE(b_obj.IsDetached());
  const ui::AXNodeID b_ax_id = b_obj.AxID();

  // Tear down B's LayoutImage (removing b_ax_id from AXObjectCacheImpl), then
  // restore display:block without flushing layout or AX yet.
  ExecuteJavaScriptForTests(
      "const b = document.getElementById('B');"
      "b.style.display = 'none';"
      "b.offsetTop;"
      "b.style.display = 'block';");
  ASSERT_TRUE(WebAXObject::FromWebDocumentByID(document, b_ax_id).IsDetached());

  ClearHandledUpdates();
  std::move(mock_annotator_service().callbacks_[0])
      .Run(MakeLabelResult("Removed image"));
  std::move(mock_annotator_service().callbacks_[1])
      .Run(MakeLabelResult("Reattached label"));

  // Remove A before layout cleans, then pump accessibility updates: pass 1
  // rebuilds layout/AX and drains callbacks; pass 2 serializes B's annotation.
  ExecuteJavaScriptForTests("document.getElementById('A').remove();");
  SendPendingAccessibilityEvents();
  SendPendingAccessibilityEvents();

  EXPECT_TRUE(HasSucceededAnnotation(GetHandledAccUpdates(), b_ax_id));
}

class AXImageAnnotatorAsyncActionsDisabledTest : public AXImageAnnotatorTest {
 public:
  AXImageAnnotatorAsyncActionsDisabledTest() {
    feature_list_.InitAndDisableFeature(features::kAccessibilityAsyncActions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(AXImageAnnotatorAsyncActionsDisabledTest,
       OnImageAnnotatedKillSwitchFallsBackSynchronously) {
  Resize(gfx::Size(800, 600), /*is_fullscreen=*/false);
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <div id="spacer" style="height: 5000px;"></div>
        <img id="A" src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1)
                                          .c_str());
  mock_annotator_service().WaitForCalls(1u);
  ASSERT_EQ(1u, mock_annotator_service().callbacks_.size());
  ExecuteJavaScriptForTests("window.scrollTo(0, 3000);");
  SendPendingAccessibilityEvents();
  ASSERT_EQ(3000, GetMainFrame()->GetScrollOffset().y());

  WebDocument document = GetMainFrame()->GetDocument();
  WebAXObject image_obj = WebAXObject::FromWebNode(document.GetElementById("A"),
                                                   /*update_layout=*/false);
  ASSERT_FALSE(image_obj.IsDetached());
  const ui::AXNodeID img_ax_id = image_obj.AxID();

  ExecuteJavaScriptForTests(
      "document.getElementById('spacer').style.height = '10px';");
  ClearHandledUpdates();
  std::move(mock_annotator_service().callbacks_[0])
      .Run(MakeLabelResult("Sync label"));
  mock_annotator_service().FlushForTesting();
  // Synchronous fallback immediately flushes layout (clamping scroll offset).
  EXPECT_EQ(0, GetMainFrame()->GetScrollOffset().y());
  EXPECT_FALSE(WebAXObject::IsDirty(document));

  SendPendingAccessibilityEvents();
  EXPECT_TRUE(HasSucceededAnnotation(GetHandledAccUpdates(), img_ax_id));
}

// Verifies the synchronous kill-switch OFF path still guards against UAF when
// UpdateAXForAllDocuments() inside OnImageAnnotated() destroys the annotator.
TEST_F(AXImageAnnotatorAsyncActionsDisabledTest,
       OnImageAnnotatedAnnotatorDestroyedDuringSyncUpdate) {
  Resize(gfx::Size(800, 600), /*is_fullscreen=*/false);
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <div id="above" style="height: 200px;"></div>
        <div id="anchor" style="height: 2000px;">Test document</div>
        <img id="A" src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1)
                                          .c_str());
  mock_annotator_service().WaitForCalls(1u);
  ASSERT_EQ(1u, mock_annotator_service().callbacks_.size());

  ExecuteJavaScriptForTests("window.scrollTo(0, 300);");
  SendPendingAccessibilityEvents();

  bool destroyed = false;
  ScrollOffsetObserver observer(frame(), base::BindLambdaForTesting([&]() {
                                  destroyed = true;
                                  GetRenderAccessibilityImpl()
                                      ->ax_annotators_manager_for_testing()
                                      ->ClearAnnotatorsForTesting();
                                }));
  ExecuteJavaScriptForTests(
      "document.getElementById('above').style.height = '500px';");
  EXPECT_FALSE(destroyed);
  std::move(mock_annotator_service().callbacks_[0])
      .Run(image_annotation::mojom::AnnotateImageResult::NewErrorCode(
          image_annotation::mojom::AnnotateImageError::kFailure));
  observer.Wait();
  EXPECT_TRUE(destroyed);
}

// Verifies that overlapping AnnotateImage RPCs where the first succeeds and
// the second resolves with an error do not violate ImageInfo::HasAnnotation()'s
// status/annotation invariant and clear the previous annotation string.
TEST_F(AXImageAnnotatorTest, OverlappingAnnotateImageSuccessThenError) {
  LoadHTMLAndRefreshAccessibilityTree(base::StringPrintf(R"HTML(
      <body>
        <img id="A" src="%s" style="width: 200px; height: 150px;">
      </body>
      )HTML",
                                                         kImage1)
                                          .c_str());
  mock_annotator_service().WaitForCalls(1u);

  WebDocument document = GetMainFrame()->GetDocument();
  WebAXObject root_obj = WebAXObject::FromWebDocument(document);
  ASSERT_FALSE(root_obj.IsNull());
  WebAXObject img_obj = WebAXObject::FromWebNode(document.GetElementById("A"));
  ASSERT_FALSE(img_obj.IsDetached());
  const ui::AXNodeID img_ax_id = img_obj.AxID();

  // Trigger overlapping AnnotateImage RPCs while the first is pending.
  MarkSubtreeDirty(root_obj);
  SendPendingAccessibilityEvents();
  mock_annotator_service().WaitForCalls(2u);
  ASSERT_GE(mock_annotator_service().callbacks_.size(), 2u);

  // First RPC succeeds and populates annotation_.
  ClearHandledUpdates();
  std::move(mock_annotator_service().callbacks_[0])
      .Run(MakeLabelResult("Sample label"));
  mock_annotator_service().FlushForTesting();
  SendPendingAccessibilityEvents();
  {
    std::optional<ui::AXNodeData> img_node =
        FindLastNodeData(GetHandledAccUpdates(), img_ax_id);
    ASSERT_TRUE(img_node.has_value());
    EXPECT_EQ(ax::mojom::ImageAnnotationStatus::kAnnotationSucceeded,
              img_node->GetImageAnnotationStatus());
    EXPECT_EQ("Sample label",
              img_node->GetStringAttribute(
                  ax::mojom::StringAttribute::kImageAnnotation));
  }

  // Second RPC resolves with failure; subsequent Annotate() must not crash and
  // must clear the previous annotation string.
  ClearHandledUpdates();
  std::move(mock_annotator_service().callbacks_[1])
      .Run(image_annotation::mojom::AnnotateImageResult::NewErrorCode(
          image_annotation::mojom::AnnotateImageError::kFailure));
  mock_annotator_service().FlushForTesting();
  SendPendingAccessibilityEvents();
  EXPECT_FALSE(WebAXObject::IsDirty(document));
  {
    std::optional<ui::AXNodeData> img_node =
        FindLastNodeData(GetHandledAccUpdates(), img_ax_id);
    ASSERT_TRUE(img_node.has_value());
    EXPECT_EQ(ax::mojom::ImageAnnotationStatus::kAnnotationProcessFailed,
              img_node->GetImageAnnotationStatus());
    EXPECT_EQ("", img_node->GetStringAttribute(
                      ax::mojom::StringAttribute::kImageAnnotation));
  }
}

}  // namespace content
