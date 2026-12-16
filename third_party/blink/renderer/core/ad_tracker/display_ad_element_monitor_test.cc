// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/ad_tracker/display_ad_element_monitor.h"

#include "base/test/scoped_feature_list.h"
#include "cc/layers/solid_color_layer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/web/web_local_frame_metrics_observer.h"
#include "third_party/blink/public/web/web_local_frame_observer.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/remote_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_remote_frame_impl.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"

namespace blink {

namespace {

class MockFrameClient : public frame_test_helpers::TestWebFrameClient {
 public:
  MOCK_METHOD(void, OnLargeStickyAdDetected, (), (override));
};

class MockFrameObserver : public WebLocalFrameMetricsObserver {
 public:
  explicit MockFrameObserver(WebLocalFrame* frame)
      : WebLocalFrameMetricsObserver(frame) {}

  void OnMainFrameRectangleChanged(const gfx::Rect& main_frame_rect) override {
    last_main_frame_rect_ = main_frame_rect;
  }
  void OnMainFrameViewportRectangleChanged(
      const gfx::Rect& main_frame_viewport_rect) override {
    last_main_frame_viewport_rect_ = main_frame_viewport_rect;
  }
  MOCK_METHOD(void,
              OnMainFrameAdRectangleChanged,
              (int element_dom_node_id, const gfx::Rect& content_rect),
              (override));

  const gfx::Rect& last_main_frame_rect() const {
    return last_main_frame_rect_;
  }
  const gfx::Rect& last_main_frame_viewport_rect() const {
    return last_main_frame_viewport_rect_;
  }

 private:
  gfx::Rect last_main_frame_rect_;
  gfx::Rect last_main_frame_viewport_rect_;
};

// A video player displayed inline near the top of the page, with the ad
// absolutely positioned within the relatively positioned player (a common
// responsive player layout). The placeholder around the player reserves its
// space in the document if the player pops out.
constexpr char kInlinePlayerHtml[] = R"(
  <body style="margin:0">
    <div style="height:100px"></div>
    <div style="height:225px">
      <div id="player" style="position:relative; width:400px; height:225px;">
        <img id="ad" style="position:absolute; left:0px; top:0px; width:100%; height:100%;">
      </div>
    </div>
    <div style="height:3000px"></div>
  </body>
)";

// The style of the player in `kInlinePlayerHtml` while displayed inline, as in
// the markup, to restore once it has popped back in.
constexpr char kInlinePlayerStyle[] =
    "position:relative; width:400px; height:225px;";

// The style of the player in `kInlinePlayerHtml` once it has popped out,
// docked at the bottom-right corner of the viewport as a smaller player.
constexpr char kDockedPlayerStyle[] =
    "position:fixed; right:10px; bottom:10px; width:320px; height:180px;";

}  // namespace

class DisplayAdElementMonitorTest : public testing::Test {
 protected:
  void SetUp() final {
    mock_frame_client_ = std::make_unique<MockFrameClient>();
    helper_.Initialize(mock_frame_client_.get());
    mock_frame_observer_ =
        std::make_unique<MockFrameObserver>(helper_.LocalMainFrame());
    helper_.GetWebView()->Resize(gfx::Size(800, 600));
  }

  Document& GetDocument() {
    return *static_cast<Document*>(helper_.LocalMainFrame()->GetDocument());
  }

  void UpdateLifecycle() {
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  }

  void ScrollTo(float y) {
    GetDocument().View()->LayoutViewport()->SetScrollOffset(
        ScrollOffset(0, y), mojom::blink::ScrollType::kProgrammatic,
        cc::ScrollSourceType::kNone);
  }

  void MarkFirstContentfulPaint() {
    viz::FrameTimingDetails presentation_details;
    presentation_details.presentation_feedback.timestamp =
        task_environment_.NowTicks();

    PaintTiming::From(GetDocument())
        .ReportPresentationTime(PaintEvent::kFirstContentfulPaint,
                                base::TimeTicks(), presentation_details);
  }

  // Tags the element with id "ad" as an ad (and as a video ad, unless
  // `as_video_ad` is false) once First Contentful Paint is reported. Ad
  // rectangle and large sticky ad notifications are allowed but not verified,
  // as the sticky pop-out ad tests aren't concerned with them.
  HTMLImageElement* TagAdElement(bool as_video_ad = true) {
    MarkFirstContentfulPaint();
    UpdateLifecycle();

    EXPECT_CALL(MockObserver(),
                OnMainFrameAdRectangleChanged(testing::_, testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(MockClient(), OnLargeStickyAdDetected())
        .Times(testing::AnyNumber());

    auto* ad_element =
        To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));
    ad_element->SetIsAdRelated(NoProvenance{});
    if (as_video_ad) {
      ad_element->UpdateToVideoAd();
    }
    UpdateLifecycle();
    return ad_element;
  }

  MockFrameClient& MockClient() { return *mock_frame_client_; }
  MockFrameObserver& MockObserver() { return *mock_frame_observer_; }

  // Swaps the first subframe to an out-of-process frame rendering opaque
  // content.
  void RenderOpaqueContentInOutOfProcessSubframe() {
    WebRemoteFrameImpl* remote_frame = frame_test_helpers::CreateRemote();
    frame_test_helpers::SwapRemoteFrame(helper_.LocalMainFrame()->FirstChild(),
                                        remote_frame);
    remote_frame->GetFrame()->SetCcLayerForTesting(
        cc::SolidColorLayer::Create(), /*is_surface_layer=*/false);
  }

  // Loads opaque content into the first subframe in process.
  void RenderOpaqueContentInInProcessSubframe() {
    frame_test_helpers::LoadHTMLString(
        helper_.LocalMainFrame()->FirstChild()->ToWebLocalFrame(),
        "<body style='background:white'>", WebURL(KURL("https://example.com")));
  }

 protected:
  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<MockFrameClient> mock_frame_client_;
  std::unique_ptr<MockFrameObserver> mock_frame_observer_;
  frame_test_helpers::WebViewHelper helper_;
};

TEST_F(DisplayAdElementMonitorTest, BasicReporting_InsertUpdateRemove) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <img id="ad" style="position:absolute; left:100px; top:50px; width:300px; height:250px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  // Expect the initial position report.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Change the element's position and expect a new report with the updated
  // position.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(200, 150, 300, 250)));
  ad_element->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position:absolute; left:200px; top:150px; width:300px; "
                   "height:250px;"));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Remove the element and expect an empty rect report.
  const int dom_node_id = ad_element->GetDomNodeId();
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(dom_node_id, gfx::Rect()));
  ad_element->remove();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, ScrollingDoesNotSendNewReport) {
  // Add a large div to make the body taller than the viewport (600px), making
  // it scrollable. The image is placed after this div.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:absolute; left:100px; top:2050px; width:300px; height:250px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  // The first report should contain the ad's position in document coordinates.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 2050, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Scroll the page down. This changes the ad's position relative to the
  // viewport but not relative to the document. Expect that no new message is
  // sent because the reported rect is unchanged.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 500), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, NestedAdElement) {
  // Set up an iframe positioned absolutely in the main document.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <iframe id="frame" style="position:absolute; left:100px; top:50px; border:none; width:400px; height:400px;"></iframe>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* iframe_element = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("frame")));
  ASSERT_NE(iframe_element->ContentFrame(), nullptr);

  // The iframe content is very tall, making it scrollable. The ad is positioned
  // absolutely within this tall content.
  iframe_element->setAttribute(html_names::kSrcdocAttr, AtomicString(R"HTML(
    <body style="margin:0;">
      <div style="height: 2000px;"></div>
      <img id="ad" style="position:absolute; left:10px; top:1500px; width:300px; height:250px;">
    </body>
  )HTML"));

  UpdateLifecycle();

  // Run pending tasks to allow the iframe's srcdoc to load.
  test::RunPendingTasks();

  Document* iframe_doc = iframe_element->contentDocument();
  ASSERT_NE(iframe_doc, nullptr);

  auto* ad_element =
      To<HTMLImageElement>(iframe_doc->getElementById(AtomicString("ad")));

  // The initial reported position should be relative to the main document.
  // Ad's absolute X = iframe's left (100) + ad's left (10) = 110.
  // Ad's absolute Y = iframe's top (50) + ad's top (1500) = 1550.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(110, 1550, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Scroll the iframe content down by 200px. This moves the ad "up" by 200px
  // relative to the main document's coordinates. Expect a new report with the
  // updated position.
  // New absolute Y = initial Y (1550) - iframe scroll (200) = 1350.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(110, 1350, 300, 250)));
  iframe_doc->View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 200), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, AdInitiallyOverlaidAndThenExposed) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <img id="ad" style="position:absolute; left:100px; top:50px; width:300px; height:250px; z-index:1;">
    <div id="overlay" style="position:absolute; left:100px; top:50px; width:300px; height:250px; z-index:2; background-color:red;"></div>
  )",
                                     WebURL(KURL("https://example.com")));

  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));
  auto* overlay_element = GetDocument().getElementById(AtomicString("overlay"));

  // The ad is covered by the overlay div. Expect that no geometry report is
  // sent.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Expose the ad by removing the overlay. A report is not sent immediately
  // because the visibility check is throttled.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  overlay_element->remove();
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Fast-forward time past the throttle delay. The monitor should now detect
  // the exposed ad and send a report with its correct geometry.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest,
       AdOutOfViewport_InitiallyOverlaidAndThenScrollsIntoView) {
  // Position the ad and its overlay below the initial viewport.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 650px;"></div>
    <img id="ad" style="position:absolute; left:100px; top:700px; width:300px; height:250px; z-index:1;">
    <div id="overlay" style="position:absolute; left:100px; top:700px; width:300px; height:250px; z-index:2; background-color:red;"></div>
  )",
                                     WebURL(KURL("https://example.com")));

  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  // Since the ad is outside the viewport, the overlay check is skipped, and
  // it's assumed to be visible by default. A report with its geometry is
  // expected.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 700, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Scroll the page down so the ad and its overlay are now inside the viewport.
  // The overlay check will now perform a hit-test. The ad is now detected as
  // invisible, so an empty rect should be reported to signal its removal from
  // visibility.
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  ad_element->GetDomNodeId(), gfx::Rect()));
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 200), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest,
       IframeContainingAd_InitiallyOverlaidAndThenExposed) {
  // Set up the main document with an iframe and an overlay div that has a
  // higher z-index, positioned to cover the iframe.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <iframe id="frame" style="position:absolute; left:100px; top:50px; border:none; width:400px; height:400px; z-index:1;"></iframe>
    <div id="overlay" style="position:absolute; left:100px; top:50px; width:400px; height:400px; z-index:2; background-color:red;"></div>
  )",
                                     WebURL(KURL("https://example.com")));

  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* iframe_element = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("frame")));
  ASSERT_NE(iframe_element->ContentFrame(), nullptr);

  auto* overlay_element = GetDocument().getElementById(AtomicString("overlay"));

  // The iframe contains the ad element.
  iframe_element->setAttribute(html_names::kSrcdocAttr, AtomicString(R"HTML(
    <body style="margin:0;">
      <img id="ad" style="position:absolute; left:10px; top:20px; width:300px; height:250px;">
    </body>
  )HTML"));

  // Run pending tasks to allow the iframe's srcdoc to load.
  test::RunPendingTasks();
  UpdateLifecycle();

  Document* iframe_doc = iframe_element->contentDocument();
  ASSERT_NE(iframe_doc, nullptr);

  auto* ad_element =
      To<HTMLImageElement>(iframe_doc->getElementById(AtomicString("ad")));

  // Initially, the iframe (and the ad within it) is covered by the overlay.
  // The hit-test should detect this, and no geometry report should be sent.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Now, remove the overlay from the main document, and fast-forward time past
  // the throttle delay. The hit-test should now pass and find the ad element
  // inside the iframe. A report with the ad's geometry, relative to the main
  // frame, should be sent.
  // Ad's absolute X = iframe's left (100) + ad's left (10) = 110.
  // Ad's absolute Y = iframe's top (50) + ad's top (20) = 70.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(110, 70, 300, 250)));
  overlay_element->remove();
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, RemoveAdInSubframe) {
  // Set up an iframe in the main document.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <iframe id="frame" style="position:absolute; left:100px; top:50px; border:none; width:400px; height:400px;"></iframe>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* iframe_element = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("frame")));
  iframe_element->setAttribute(html_names::kSrcdocAttr, AtomicString(R"HTML(
    <body style="margin:0;">
      <img id="ad" style="position:absolute; left:10px; top:20px; width:300px; height:250px;">
    </body>
  )HTML"));

  test::RunPendingTasks();
  UpdateLifecycle();

  Document* iframe_doc = iframe_element->contentDocument();
  auto* ad_element =
      To<HTMLImageElement>(iframe_doc->getElementById(AtomicString("ad")));

  // Expect the initial position report relative to the main document.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(110, 70, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Remove the element from the subframe and expect an empty rect report on the
  // main frame's observer.
  const int dom_node_id = ad_element->GetDomNodeId();
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(dom_node_id, gfx::Rect()));
  ad_element->remove();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, RemoveSubframeContainingAd) {
  // Set up a non-ad iframe in the main document.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <iframe id="frame" style="position:absolute; left:100px; top:50px; border:none; width:400px; height:400px;"></iframe>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* iframe_element = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("frame")));
  iframe_element->setAttribute(html_names::kSrcdocAttr, AtomicString(R"HTML(
    <body style="margin:0;">
      <img id="ad" style="position:absolute; left:10px; top:20px; width:300px; height:250px;">
    </body>
  )HTML"));

  test::RunPendingTasks();
  UpdateLifecycle();

  Document* iframe_doc = iframe_element->contentDocument();
  auto* ad_element =
      To<HTMLImageElement>(iframe_doc->getElementById(AtomicString("ad")));

  // Expect the initial position report relative to the main document.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(110, 70, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Remove the hosting subframe from the main document (without explicitly
  // removing `ad_element` from `iframe_doc`) and expect an empty rect report on
  // the main frame's observer.
  const int dom_node_id = ad_element->GetDomNodeId();
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(dom_node_id, gfx::Rect()));
  iframe_element->remove();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, NavigateSubframeContainingAd) {
  // Set up a non-ad iframe in the main document.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <iframe id="frame" style="position:absolute; left:100px; top:50px; border:none; width:400px; height:400px;"></iframe>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* iframe_element = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("frame")));
  iframe_element->setAttribute(html_names::kSrcdocAttr, AtomicString(R"HTML(
    <body style="margin:0;">
      <img id="ad" style="position:absolute; left:10px; top:20px; width:300px; height:250px;">
    </body>
  )HTML"));

  test::RunPendingTasks();
  UpdateLifecycle();

  Document* iframe_doc = iframe_element->contentDocument();
  auto* ad_element =
      To<HTMLImageElement>(iframe_doc->getElementById(AtomicString("ad")));

  // Expect the initial position report relative to the main document.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(110, 70, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Navigate the subframe to a new document (detaching the old document without
  // calling `ad_element->remove()`) and expect an empty rect report on the main
  // frame's observer.
  const int dom_node_id = ad_element->GetDomNodeId();
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(dom_node_id, gfx::Rect()));
  iframe_element->setAttribute(html_names::kSrcdocAttr,
                               AtomicString("<body></body>"));
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, ReportingForAdIframe_InsertUpdateHide) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <iframe id="ad" style="position:absolute; left:100px; top:50px; width:300px; height:250px; border:none;"></iframe>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLIFrameElement>(GetDocument().getElementById(AtomicString("ad")));
  ASSERT_NE(ad_element->ContentFrame(), nullptr);

  // Expect the initial position report when the iframe is marked as an ad.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  FrameAdEvidence ad_evidence;
  ad_evidence.set_created_by_ad_script(
      mojom::FrameCreationStackEvidence::kCreatedByAdScript);
  ad_evidence.set_is_complete();
  To<LocalFrame>(*ad_element->ContentFrame()).SetAdEvidence(ad_evidence);
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Change the element's position and expect a new report with the updated
  // position.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(200, 150, 300, 250)));
  ad_element->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position:absolute; left:200px; top:150px; width:300px; "
                   "height:250px; border:none;"));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Hide the element by setting "display: none" and expect an empty rect
  // report.
  const int dom_node_id = ad_element->GetDomNodeId();
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(dom_node_id, gfx::Rect()));
  ad_element->setAttribute(html_names::kStyleAttr,
                           AtomicString("display:none;"));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, ContainerAdObscuredByNonAdContent) {
  // The <body> is ad-tagged (e.g., because its background image is an ad
  // resource) but is covered by non-ad page content at its sample point (the
  // viewport center). The content also hosts a genuine ad elsewhere.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <body style="margin:0; height:600px;">
      <div id="content" style="height:100%; background-color:white;">
        <img id="inner_ad" style="position:absolute; left:0px; top:0px; width:300px; height:250px;">
      </div>
    </body>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* body_element = GetDocument().body();
  auto* content_element = GetDocument().getElementById(AtomicString("content"));
  auto* inner_ad_element =
      GetDocument().getElementById(AtomicString("inner_ad"));

  // The <body> must not claim its sample point just because it is an ancestor
  // of the non-ad content hit there. The inner ad is reported on its own.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(inner_ad_element->GetDomNodeId(),
                                            gfx::Rect(0, 0, 300, 250)));
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  body_element->GetDomNodeId(), testing::_))
      .Times(0);
  body_element->SetIsAdRelated(NoProvenance{});
  inner_ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Once the content (and the ad it hosts) is gone, the <body>'s own box, i.e.,
  // its ad background, is front-most, and it is reported.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(body_element->GetDomNodeId(),
                                            gfx::Rect(0, 0, 800, 600)));
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(inner_ad_element->GetDomNodeId(),
                                            gfx::Rect()));
  content_element->setAttribute(html_names::kStyleAttr,
                                AtomicString("display:none;"));
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, VideoAdMediaControlsAttributedToVideo) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <video id="ad" controls style="position:absolute; left:100px; top:50px; width:300px; height:250px;"></video>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));

  // The sample point (the video's center) lands on the media controls panel,
  // which lives in the video's user-agent shadow tree.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest,
       VideoAdNotObscuredByTransparentControlsOverlay) {
  // A video player hosts the video ad in an ad <iframe>, and covers it with a
  // transparent overlay that hosts its controls along the bottom edge. The
  // overlay is front-most at the sample point (the ad's center), but paints
  // nothing there.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:100px; top:50px; width:300px; height:250px;">
      <iframe id="ad" style="display:block; border:none; width:300px; height:250px;"></iframe>
      <div id="overlay" style="position:absolute; left:0px; top:0px; width:300px; height:250px;">
        <div style="position:absolute; left:0px; bottom:0px; width:300px; height:40px; background-color:black;"></div>
      </div>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));
  auto* overlay_element = GetDocument().getElementById(AtomicString("overlay"));

  // The video ad shows through the overlay, so it is reported.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Once the overlay paints a background, it does hide the video ad.
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  ad_element->GetDomNodeId(), gfx::Rect()));
  overlay_element->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position:absolute; left:0px; top:0px; width:300px; "
                   "height:250px; background-color:white;"));
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest,
       VideoAdNotObscuredByTranslucentColorOverlay) {
  // Like in `VideoAdNotObscuredByTransparentControlsOverlay`, but the overlay
  // dims the video ad with a translucent background color while showing its
  // controls, which it wraps in an inline element (e.g., a custom element) that
  // paints nothing itself.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:100px; top:50px; width:300px; height:250px;">
      <iframe id="ad" style="display:block; border:none; width:300px; height:250px;"></iframe>
      <div id="overlay" style="position:absolute; left:0px; top:0px; width:300px; height:250px; background-color:rgba(0,0,0,0.4);">
        <span><div style="position:relative; height:250px;">
          <div style="position:absolute; left:0px; bottom:0px; width:300px; height:40px; background-color:black;"></div>
        </div></span>
      </div>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));
  auto* overlay_element = GetDocument().getElementById(AtomicString("overlay"));

  // The video ad shows through the overlay, so it is reported.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Once the overlay's background is opaque, it does hide the video ad.
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  ad_element->GetDomNodeId(), gfx::Rect()));
  overlay_element->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position:absolute; left:0px; top:0px; width:300px; "
                   "height:250px; background-color:black;"));
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest,
       VideoAdNotObscuredByTranslucentGradientOverlay) {
  // Like in `VideoAdNotObscuredByTransparentControlsOverlay`, but the overlay
  // dims the video ad with a translucent gradient (e.g., a scrim darkening
  // toward the bottom).
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:100px; top:50px; width:300px; height:250px;">
      <iframe id="ad" style="display:block; border:none; width:300px; height:250px;"></iframe>
      <div id="overlay" style="position:absolute; left:0px; top:0px; width:300px; height:250px; background-image:linear-gradient(rgba(0,0,0,0), rgba(0,0,0,0.8));">
        <div style="position:absolute; left:0px; bottom:0px; width:300px; height:40px; background-color:black;"></div>
      </div>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));
  auto* overlay_element = GetDocument().getElementById(AtomicString("overlay"));

  // The video ad shows through the overlay, so it is reported.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Once the gradient is opaque, the overlay does hide the video ad.
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  ad_element->GetDomNodeId(), gfx::Rect()));
  overlay_element->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position:absolute; left:0px; top:0px; width:300px; "
                   "height:250px; background-image:linear-gradient(black, "
                   "gray);"));
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, VideoAdNotObscuredBySvgPath) {
  // An opaque SVG <path> covers the video ad, yet the video ad isn't deemed
  // hidden: Blink only knows the opacity of a few simple drawings (e.g., the
  // filled rectangle an SVG <rect> paints), not of paths.
  //
  // Strictly speaking, the video ad is wrongly deemed visible here, as the path
  // does hide it. However, this often incidentally leads to desirable behavior:
  // a small, centered video play button implemented this way won't be
  // considered opaque, allowing the video ad to be tracked correctly.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:100px; top:50px; width:400px; height:224px;">
      <video id="ad" style="position:absolute; left:0px; top:0px; width:400px; height:224px;"></video>
      <svg style="position:absolute; left:0px; top:0px; width:400px; height:224px;">
        <path d="M0 0H400V224H0Z" fill="white"/>
      </svg>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 400, 224)));
  ad_element->SetIsAdRelated(NoProvenance{});
  ad_element->UpdateToVideoAd();
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       AdNotObscuredByHighlightedTranslucentAdOverlay) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kAdHighlightLabel);

  // A translucent popup ad backdrop covers an ad <iframe>. Highlighting ads
  // draws an opaque label ("popup") on the backdrop, which must not cause the
  // backdrop to hide the ad behind it.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <iframe id="ad" style="position:fixed; left:100px; top:50px; width:300px; height:250px; border:none;"></iframe>
    <div id="backdrop" style="position:fixed; inset:0; background-color:rgba(0,0,0,0.4);"></div>
  )",
                                     WebURL(KURL("https://example.com")));
  GetDocument().GetPage()->GetSettings().SetHighlightAds(true);
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));
  auto* backdrop = GetDocument().getElementById(AtomicString("backdrop"));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(backdrop->GetDomNodeId(),
                                            gfx::Rect(0, 0, 800, 600)));
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  backdrop->SetIsAdRelated(NoProvenance{});
  backdrop->SetIsOverlayPopupAd();
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // The previous lifecycle update invalidated paint to turn on the highlight;
  // once repainted with the opaque label, the ad must remain visible.
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  ad_element->GetDomNodeId(), testing::_))
      .Times(0);
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest,
       HighlightedContainerAdObscuredByNonAdContent) {
  // Like in `ContainerAdObscuredByNonAdContent`, with ads highlighted. The
  // highlight is the only thing the <body> paints itself, and it is painted
  // after the content covering the <body>, which must still hide it.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <body style="margin:0; height:600px;">
      <div style="height:100%; background-color:white;"></div>
    </body>
  )",
                                     WebURL(KURL("https://example.com")));
  GetDocument().GetPage()->GetSettings().SetHighlightAds(true);
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* body_element = GetDocument().body();

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  body_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  // The previous lifecycle update invalidated paint to turn on the highlight;
  // once repainted with it, the <body> must remain hidden.
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_TRUE(body_element->ShouldHighlightAd());
}

TEST_F(DisplayAdElementMonitorTest, AdObscuredByOpaqueScrollableOverlay) {
  // The overlay (e.g., a dialog with long content) scrolls its overflowing
  // content, so its opaque background is painted along with that content
  // rather than as part of its box. It still hides the ad.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <img id="ad" style="position:absolute; left:100px; top:50px; width:300px; height:250px;">
    <div style="position:fixed; inset:0; overflow:auto; background-color:white;">
      <div style="height:2000px;"></div>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, VideoAdIgnoringPointerEventsNotObscured) {
  // The video ad ignores pointer events on top of the player's background.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:100px; top:50px; width:300px; height:250px; background-color:black;">
      <video id="ad" style="position:absolute; left:0px; top:0px; width:300px; height:250px; pointer-events:none;"></video>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));

  // Ignoring pointer events doesn't affect rendering, so the video ad is still
  // reported, rather than deemed hidden behind the player's background.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  ad_element->UpdateToVideoAd();
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       VideoAdUpgradesOutOfProcessAdFrameWithSameGeometry) {
  // An ad SDK covers the ad <video> it plays with an out-of-process ad <iframe>
  // of the same geometry, likely as a transparent layer over it (e.g., as seen
  // with the IMA SDK). What the <iframe> renders isn't looked into, so it hides
  // the <video>.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:100px; top:50px; width:300px; height:250px;">
      <video id="ad" style="position:absolute; left:0px; top:0px; width:300px; height:250px;"></video>
      <iframe id="frame" style="position:absolute; left:0px; top:0px; width:300px; height:250px; border:none;"></iframe>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  RenderOpaqueContentInOutOfProcessSubframe();
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* video_element = GetDocument().getElementById(AtomicString("ad"));
  auto* frame_element = GetDocument().getElementById(AtomicString("frame"));

  // The <iframe> is reported instead of the ad hidden behind it. That ad isn't
  // a video ad, so the <iframe> isn't upgraded.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(frame_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  video_element->GetDomNodeId(), testing::_))
      .Times(0);
  frame_element->SetIsAdRelated(NoProvenance{});
  video_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_FALSE(frame_element->IsVideoAd());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));

  // Once the ad behind it is known to be a video ad, the <iframe> is upgraded
  // to a video ad. It remains the one reported, so the two count as one video
  // ad.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  video_element->UpdateToVideoAd();
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_TRUE(frame_element->IsVideoAd());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       VideoAdUpgradesInProcessAdFrameWithSameGeometry) {
  // Like in `VideoAdUpgradesOutOfProcessAdFrameWithSameGeometry`, but with an
  // in-process <iframe> rendering opaque content: the <video> is hidden by a
  // node within the <iframe>, rather than by the <iframe> itself.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:100px; top:50px; width:300px; height:250px;">
      <video id="ad" style="position:absolute; left:0px; top:0px; width:300px; height:250px;"></video>
      <iframe id="frame" style="position:absolute; left:0px; top:0px; width:300px; height:250px; border:none;"></iframe>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  RenderOpaqueContentInInProcessSubframe();
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* video_element = GetDocument().getElementById(AtomicString("ad"));
  auto* frame_element = GetDocument().getElementById(AtomicString("frame"));

  // While the <iframe> isn't an ad, it merely hides the video ad: it's neither
  // reported nor upgraded, which would tag it as an ad.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  video_element->SetIsAdRelated(NoProvenance{});
  video_element->UpdateToVideoAd();
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_FALSE(frame_element->IsAdRelated());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));

  // Once the <iframe> is tagged as an ad, it's reported, and upgraded to a
  // video ad on the video ad's next visibility check.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(frame_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  video_element->GetDomNodeId(), testing::_))
      .Times(0);
  frame_element->SetIsAdRelated(NoProvenance{});
  task_environment_.FastForwardBy(base::Seconds(1));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_TRUE(frame_element->IsVideoAd());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       VideoAdUpgradesSeeThroughInProcessAdFrameWithSameGeometry) {
  // Like in `VideoAdUpgradesInProcessAdFrameWithSameGeometry`, but the <iframe>
  // renders nothing. It hides the <video> all the same: the hit test ends
  // within the <iframe>, though no node there is found to hide the <video>.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:100px; top:50px; width:300px; height:250px;">
      <video id="ad" style="position:absolute; left:0px; top:0px; width:300px; height:250px;"></video>
      <iframe id="frame" style="position:absolute; left:0px; top:0px; width:300px; height:250px; border:none;"></iframe>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* video_element = GetDocument().getElementById(AtomicString("ad"));
  auto* frame_element = GetDocument().getElementById(AtomicString("frame"));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(frame_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  video_element->GetDomNodeId(), testing::_))
      .Times(0);
  frame_element->SetIsAdRelated(NoProvenance{});
  video_element->SetIsAdRelated(NoProvenance{});
  video_element->UpdateToVideoAd();
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_TRUE(frame_element->IsVideoAd());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       VideoAdDoesNotUpgradeAdFrameWithDifferentGeometry) {
  // Unlike in `VideoAdUpgradesOutOfProcessAdFrameWithSameGeometry`, the ad
  // <iframe> hiding the video ad doesn't match its geometry (e.g., an
  // interstitial). An ad on its own, it's reported, but not upgraded.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <video id="ad" style="position:absolute; left:250px; top:175px; width:300px; height:250px;"></video>
    <iframe id="interstitial" style="position:fixed; left:0px; top:0px; width:800px; height:600px; border:none;"></iframe>
  )",
                                     WebURL(KURL("https://example.com")));
  RenderOpaqueContentInOutOfProcessSubframe();
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* video_element = GetDocument().getElementById(AtomicString("ad"));
  auto* interstitial_element =
      GetDocument().getElementById(AtomicString("interstitial"));

  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  video_element->GetDomNodeId(), testing::_))
      .Times(0);
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  interstitial_element->GetDomNodeId(),
                                  gfx::Rect(0, 0, 800, 600)));
  video_element->SetIsAdRelated(NoProvenance{});
  video_element->UpdateToVideoAd();
  interstitial_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
  EXPECT_FALSE(interstitial_element->IsVideoAd());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       ContainerAdNotObscuredByTransparentDescendants) {
  // Unlike in `ContainerAdObscuredByNonAdContent`, the content inside the ad
  // container is transparent (e.g., page wrappers inside a <body> whose
  // background image is an ad), so the ad shows through it and is reported.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div id="ad" style="position:absolute; left:100px; top:50px; width:300px; height:250px; background-color:yellow;">
      <div style="height:100%;">
        <div style="height:100%;"></div>
      </div>
    </div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element = GetDocument().getElementById(AtomicString("ad"));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 50, 300, 250)));
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

TEST_F(DisplayAdElementMonitorTest, LargeStickyAdDetected) {
  // Add a large div to make the body scrollable.
  // Viewport is 800x600. Threshold is 0.3 * 480000 = 144000.
  // Ad is 800x200 = 160000.
  // Placed at the bottom: 600 * 0.9 = 540. The ad bottom is at 400 + 200 = 600.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:fixed; left:0px; top:400px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);

  // Scroll down. The distance should be > ad height (200px).
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(1);
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest, StickyAdNotLargeDoesNotTriggerUseCounter) {
  // Ad is smaller than 30% of viewport.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:fixed; left:0px; top:500px; width:100px; height:100px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));

  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 150), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest,
       StickyAdNotAtBottomDoesNotTriggerUseCounter) {
  // Viewport is 800x600. Threshold is 0.3 * 480000 = 144000.
  // Ad is large (800x200 = 160000 > 144000) but placed at the center (top:
  // 200px). The bottom of the ad is at 400px, which is not >= 540px (90% of
  // 600px).
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:fixed; left:0px; top:200px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));

  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest,
       LargeAdAtBottomNotStickyDoesNotTriggerUseCounter) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:absolute; left:0px; top:400px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));

  // Scroll down. The ad is absolutely positioned, so it moves up with the page.
  // The monitor will discard the anchor because the ad's relative position
  // to the viewport changes significantly.
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest,
       StaticAdWithScrollAnchoringDoesNotTriggerUseCounter) {
  // Set up a static in-flow ad at the bottom of the viewport (400px down in a
  // 600px tall viewport).
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div id="spacer" style="height: 400px"></div>
    <img id="ad" style="display:block; width:800px; height:200px;">
    <div style="height: 2000px"></div>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));

  // Simulate scroll anchoring: content above grows by 250px (spacer height
  // expands to 650px), and the scroll offset adjusts by 250px to keep the
  // content in place within the viewport.
  auto* spacer_element = GetDocument().getElementById(AtomicString("spacer"));
  spacer_element->setAttribute(html_names::kStyleAttr,
                               AtomicString("height: 650px;"));
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  // The ad remains at the same viewport-relative position (400px), and the
  // scroll offset changed by > ad_height (250px > 200px). Because the ad is
  // in-flow (static), it should not be considered sticky.
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest, CssStickyLargeStickyAdDetected) {
  // The ad is laid out at the end of the document, but sticks to the bottom of
  // the viewport via `position:sticky` until the user scrolls to it.
  // Viewport is 800x600. Threshold is 0.3 * 480000 = 144000.
  // Ad is at least 785x200 = 157000 (in case of a classic vertical scrollbar).
  // Stuck at the bottom, it spans the 540px line (90% of 600px).
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <body style="margin:0">
      <div style="height: 2000px"></div>
      <img id="ad" style="display:block; position:sticky; bottom:0px; width:100%; height:200px;">
    </body>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));

  // Scroll down, while the ad stays stuck. The distance should be > ad height
  // (200px).
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(1);
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest,
       CssStickyAdInInnerScrollerDoesNotTriggerUseCounter) {
  // The ad is stuck to the bottom of an inner scroller (not the viewport), so
  // it still flows with the document. Real scroll anchoring is disabled so that
  // the simulated one below is exact.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <body style="margin:0; overflow-anchor:none">
      <div id="spacer" style="height: 300px"></div>
      <div id="scroller" style="overflow-y:auto; height: 300px;">
        <div style="height: 500px"></div>
        <img id="ad" style="display:block; position:sticky; bottom:0px; width:100%; height:200px;">
      </div>
      <div style="height: 3000px"></div>
    </body>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));

  // Simulate scroll anchoring: content above grows by 250px, and the scroll
  // offset adjusts by 250px (> ad height) to keep the content in place. Also
  // scroll the inner scroller by 250px so that the ad's `position: sticky`
  // offset within the inner scroller changes by the same amount.
  GetDocument()
      .getElementById(AtomicString("spacer"))
      ->setAttribute(html_names::kStyleAttr, AtomicString("height: 550px;"));
  GetDocument().getElementById(AtomicString("scroller"))->setScrollTop(250);
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest, FixedIframeLargeStickyAdDetected) {
  // The ad is in-flow within a subframe, whose <iframe> is fixed to the bottom
  // of the main frame's viewport. Viewport is 800x600. The ad (800x250) spans
  // 350px to 600px in the viewport.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <body style="margin:0">
      <div style="height: 2000px"></div>
      <iframe id="frame" style="position:fixed; left:0px; bottom:0px; border:none; width:800px; height:250px;"></iframe>
      <div style="height: 10px"></div>
    </body>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* iframe_element = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("frame")));
  ASSERT_NE(iframe_element->ContentFrame(), nullptr);

  iframe_element->setAttribute(html_names::kSrcdocAttr, AtomicString(R"HTML(
    <body style="margin:0;">
      <img id="ad" style="display:block; width:100%; height:250px;">
    </body>
  )HTML"));

  UpdateLifecycle();

  // Run pending tasks to allow the iframe's srcdoc to load.
  test::RunPendingTasks();

  Document* iframe_doc = iframe_element->contentDocument();
  ASSERT_NE(iframe_doc, nullptr);

  auto* ad_element =
      To<HTMLImageElement>(iframe_doc->getElementById(AtomicString("ad")));
  ASSERT_NE(ad_element, nullptr);

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));

  // Scroll down, while the iframe stays in place. The distance should be > ad
  // height (250px).
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 300), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(1);
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest,
       FixedAdInSubframeWithScrollAnchoringDoesNotTriggerUseCounter) {
  // The ad is fixed within an in-flow subframe (not the main frame), so it
  // still flows with the main document. Real scroll anchoring is disabled so
  // that the simulated one below is exact. Viewport is 800x600. The iframe
  // spans 300px to 600px in the viewport, and the ad (800x250) is fixed at its
  // bottom, spanning 350px to 600px.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <body style="margin:0; overflow-anchor:none">
      <div id="spacer" style="height: 300px"></div>
      <iframe id="frame" style="display:block; border:none; width:800px; height:300px;"></iframe>
      <div style="height: 3000px"></div>
    </body>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* iframe_element = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("frame")));
  ASSERT_NE(iframe_element->ContentFrame(), nullptr);

  iframe_element->setAttribute(html_names::kSrcdocAttr, AtomicString(R"HTML(
    <body style="margin:0;">
      <img id="ad" style="position:fixed; left:0px; bottom:0px; width:800px; height:250px;">
    </body>
  )HTML"));

  UpdateLifecycle();

  // Run pending tasks to allow the iframe's srcdoc to load.
  test::RunPendingTasks();

  Document* iframe_doc = iframe_element->contentDocument();
  ASSERT_NE(iframe_doc, nullptr);

  auto* ad_element =
      To<HTMLImageElement>(iframe_doc->getElementById(AtomicString("ad")));
  ASSERT_NE(ad_element, nullptr);

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));

  // Simulate scroll anchoring in the main frame: content above the iframe grows
  // by 300px, and the scroll offset adjusts by 300px (> ad height) to keep the
  // iframe in place.
  GetDocument()
      .getElementById(AtomicString("spacer"))
      ->setAttribute(html_names::kStyleAttr, AtomicString("height: 600px;"));
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 300), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest, ParallaxAdDoesNotTriggerUseCounter) {
  // Set up an ad that is fixed and large, but initially covered by an overlay.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="position:absolute; left:0px; top:0px; width:800px; height:600px; z-index:3; background-color:white;"></div>
    <div style="position:absolute; left:0px; top:600px; width:800px; height:600px; z-index:1;"></div>
    <div style="position:absolute; left:0px; top:1200px; width:800px; height:1000px; z-index:3; background-color:white;"></div>
    <img id="ad" style="position:fixed; left:0px; top:0px; width:800px; height:600px; z-index:2; background-color:blue;">
  )",
                                     WebURL(KURL("https://example.com")));

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});

  // Scroll down to the position where the parallax-ad is no longer
  // covered by the first overlay and becomes visible.
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 600), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  MarkFirstContentfulPaint();
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);

  testing::Mock::VerifyAndClearExpectations(&MockClient());
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Scroll further down to the position where the parallax-ad is covered by
  // the second overlay and becomes invisible again. Note we must scroll past
  // the ad's height (600px) to trigger the sticky check.
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 1201), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  // When CalculateStickyAdState determines that the ad is invisible, an empty
  // rect should be reported rather than an updated rect_to_report.
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  ad_element->GetDomNodeId(), gfx::Rect()))
      .Times(1);
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // The ad is now covered again. Even though it is large and fixed, it
  // shouldn't trigger the use counter.
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest, LargeStickyAdDetectedWithJitter) {
  // Viewport is 800x600. Ad is 800x200.
  // 20% tolerance of 200px is 40px.
  // We simulate jitter of 30px, which is within the tolerance.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:absolute; left:0px; top:400px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(1);

  // Scroll down incrementally, simulating jitter at each step.
  // Jitter is 30px, which is <= 40px tolerance.
  int current_scroll = 0;
  while (current_scroll < 250) {
    current_scroll += 30;

    // Simulate scroll
    GetDocument().View()->LayoutViewport()->SetScrollOffset(
        ScrollOffset(0, current_scroll),
        mojom::blink::ScrollType::kProgrammatic, cc::ScrollSourceType::kNone);

    // In the first lifecycle after scroll, the ad is temporarily out of place
    // (moved up by 30px in the viewport).
    UpdateLifecycle();

    // JS repositioning brings it back to the bottom.
    ad_element->setAttribute(
        html_names::kStyleAttr,
        AtomicString(Format(
            "position:absolute; left:0px; top:{}px; width:800px; height:200px;",
            400 + current_scroll)));
    UpdateLifecycle();
  }

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest, LargeStickyAdNotDetectedWithLargeJitter) {
  // Viewport is 800x600. Ad is 800x200.
  // 20% tolerance of 200px is 40px.
  // We simulate jitter of 50px, which is strictly > the 40px tolerance.
  // This causes the anchor to be discarded, so it should never trigger.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:absolute; left:0px; top:400px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);

  // Scroll down incrementally, simulating jitter at each step.
  // Jitter is 50px, which is > 40px tolerance.
  int current_scroll = 0;
  while (current_scroll < 250) {
    current_scroll += 50;

    // Simulate scroll
    GetDocument().View()->LayoutViewport()->SetScrollOffset(
        ScrollOffset(0, current_scroll),
        mojom::blink::ScrollType::kProgrammatic, cc::ScrollSourceType::kNone);

    // In the first lifecycle after scroll, the ad is temporarily out of place.
    // The anchor should be discarded.
    UpdateLifecycle();

    // JS repositioning brings it back to the bottom.
    // A new anchor is established, but the scroll distance from the new anchor
    // is 0, so the sticky condition is never met.
    ad_element->setAttribute(
        html_names::kStyleAttr,
        AtomicString(Format(
            "position:absolute; left:0px; top:{}px; width:800px; height:200px;",
            400 + current_scroll)));
    UpdateLifecycle();
  }

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
}

TEST_F(DisplayAdElementMonitorTest, StickyVideoAdDetected) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:fixed; left:0px; top:400px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected())
      .Times(testing::AnyNumber());
  ad_element->SetIsAdRelated(NoProvenance{});
  ad_element->UpdateToVideoAd();
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));

  // Scroll down. The distance should be > ad height (200px).
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));

  // The ad was never displayed inline, so it's not a pop-out ad even though it
  // is sticky.
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest, StickyNonVideoAd) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:fixed; left:0px; top:400px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));

  // Scroll down. The distance should be > ad height (200px).
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(1);
  UpdateLifecycle();

  // Stickiness is detected for the ad, but it is not a video ad, so
  // kStickyVideoAdDetected must not be counted.
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest, NonStickyVideoAd) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:absolute; left:0px; top:400px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  ad_element->SetIsAdRelated(NoProvenance{});
  ad_element->UpdateToVideoAd();
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));

  // Scroll down. The ad is absolutely positioned, so it moves with the page
  // and is not sticky.
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  UpdateLifecycle();

  // Stickiness is not detected for the video ad, so
  // kStickyVideoAdDetected must not be counted.
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       StickyAdUpdatedToVideoAdAfterStickinessDetected) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <div style="height: 2000px"></div>
    <img id="ad" style="position:fixed; left:0px; top:400px; width:800px; height:200px;">
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(0);
  ad_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));

  // Scroll down. The distance should be > ad height (200px).
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 250), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  EXPECT_CALL(MockClient(), OnLargeStickyAdDetected()).Times(1);
  UpdateLifecycle();

  // Stickiness is confirmed detected, but not yet tagged as video ad.
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kLargeStickyAd));
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));

  // Tag the ad as video ad after stickiness detection.
  ad_element->UpdateToVideoAd();
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kVideoAdDetected));
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest, StickyPopOutVideoAdDetected) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(),
                                     kInlinePlayerHtml,
                                     WebURL(KURL("https://example.com")));
  TagAdElement();
  auto* player_element = GetDocument().getElementById(AtomicString("player"));

  // Scroll down while the player moves along with the document, which confirms
  // that it's inline.
  ScrollTo(100);
  UpdateLifecycle();

  // Scroll the player out of the viewport, upon which it pops out and docks at
  // the bottom-right corner of the viewport as a smaller player.
  ScrollTo(400);
  UpdateLifecycle();
  player_element->setAttribute(html_names::kStyleAttr,
                               AtomicString(kDockedPlayerStyle));
  UpdateLifecycle();

  // The page keeps updating while the user pauses scrolling (e.g., due to
  // animations elsewhere). The docked player keeps its document position
  // meanwhile, which isn't mistaken for scrolling along with the document.
  UpdateLifecycle();

  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));

  // Keep scrolling (by more than the ad's height) while the player stays
  // docked, which confirms that it's sticky.
  ScrollTo(700);
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       StickyPopOutVideoAdDetectedWithFractionalScrollOffset) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(),
                                     kInlinePlayerHtml,
                                     WebURL(KURL("https://example.com")));
  GetDocument().GetFrame()->SetLayoutZoomFactor(1.1f);
  TagAdElement();
  auto* player_element = GetDocument().getElementById(AtomicString("player"));

  // Scroll to a fractional offset (55.33px, which layout applies as
  // 55.328125px). The ad's document position stays exactly 110px, whereas
  // flooring its viewport position and the scroll offset to whole pixels would
  // add up to 109px.
  ScrollTo(55.33f);
  UpdateLifecycle();

  ScrollTo(440);
  UpdateLifecycle();
  player_element->setAttribute(html_names::kStyleAttr,
                               AtomicString(kDockedPlayerStyle));
  UpdateLifecycle();

  ScrollTo(770);
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       VideoAdPoppingOutAgainAfterPoppingBackInIsPopOutAd) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(),
                                     kInlinePlayerHtml,
                                     WebURL(KURL("https://example.com")));

  // The player is already docked when the ad is tagged, e.g., the video ad
  // starts playing in a player that popped out earlier.
  auto* player_element = GetDocument().getElementById(AtomicString("player"));
  player_element->setAttribute(html_names::kStyleAttr,
                               AtomicString(kDockedPlayerStyle));
  TagAdElement();

  // Scroll (by more than the ad's height) while the player stays docked, which
  // confirms that it's sticky. It hasn't been displayed inline yet, so it's not
  // a pop-out ad.
  ScrollTo(250);
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));

  // Scroll back to the top, upon which the player pops back into its inline
  // slot.
  ScrollTo(0);
  UpdateLifecycle();
  player_element->setAttribute(html_names::kStyleAttr,
                               AtomicString(kInlinePlayerStyle));
  UpdateLifecycle();

  // Scroll down (by more than the tolerance for lagging sticky ads) while the
  // player moves along with the document, which confirms that it's inline now.
  ScrollTo(100);
  UpdateLifecycle();

  // Scroll the player out of the viewport, upon which it pops out and docks
  // again.
  ScrollTo(400);
  UpdateLifecycle();
  player_element->setAttribute(html_names::kStyleAttr,
                               AtomicString(kDockedPlayerStyle));
  UpdateLifecycle();

  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));

  // Keep scrolling (by more than the ad's height) while the player stays
  // docked, which confirms that it's sticky again. This time, it has popped out
  // (it could only have become sticky again from being inline), so it's a
  // pop-out ad.
  ScrollTo(700);
  UpdateLifecycle();

  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest, VideoAdStuckInPlaceIsNotPopOutAd) {
  // The player sticks via `position: sticky` once it reaches the top of the
  // viewport.
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <body style="margin:0">
      <div style="height:100px"></div>
      <div style="position:sticky; top:0px; width:400px; height:225px;">
        <img id="ad" style="display:block; width:100%; height:100%;">
      </div>
      <div style="height:3000px"></div>
    </body>
  )",
                                     WebURL(KURL("https://example.com")));
  TagAdElement();

  // Scroll down in steps. The player moves along with the document, which
  // confirms that it's inline, until it reaches the top of the viewport (at a
  // scroll offset of 100px) and sticks there. Keep scrolling (by more than the
  // ad's height) while it stays stuck, which confirms that it's sticky.
  for (int scroll_offset = 10; scroll_offset <= 400; scroll_offset += 20) {
    ScrollTo(scroll_offset);
    UpdateLifecycle();
  }

  // The player sticks where it was last seen inline (10px lower, at the last
  // step before the sticking point), rather than popping out.
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest, LaggingStickyPopOutVideoAdDetected) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(),
                                     kInlinePlayerHtml,
                                     WebURL(KURL("https://example.com")));
  TagAdElement();
  auto* player_element = GetDocument().getElementById(AtomicString("player"));

  // Scroll down while the player moves along with the document, which confirms
  // that it's inline, and then scroll it out of the viewport.
  ScrollTo(100);
  UpdateLifecycle();
  ScrollTo(400);
  UpdateLifecycle();

  // The player pops out and docks at the bottom-right corner of the viewport
  // (at a Y-position of 410px), but by a script that repositions it after each
  // scroll rather than via `position: fixed`, so it lags behind scrolling by
  // one lifecycle update.
  int current_scroll = 400;
  auto DockPlayer = [&]() {
    player_element->setAttribute(
        html_names::kStyleAttr,
        AtomicString("position:absolute; left:470px; top:" +
                     String::Number(current_scroll + 410) +
                     "px; width:320px; height:180px;"));
  };
  DockPlayer();
  UpdateLifecycle();

  // Keep scrolling (by more than the ad's height in total) in steps within the
  // tolerance (20% of the ad's height of 180px, i.e., 36px).
  while (current_scroll < 700) {
    current_scroll += 30;
    ScrollTo(current_scroll);

    // In the first lifecycle update after each step, the docked player has
    // moved along with the document by 30px, which is within the tolerance, so
    // it's neither seen inline there nor is that taken as where it was last
    // seen inline.
    UpdateLifecycle();

    // The script repositions the player back into the corner.
    DockPlayer();
    UpdateLifecycle();
  }

  // The player is sticky, and it has popped out from where it was last seen
  // inline (at the top of the viewport) rather than stuck in place.
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest,
       AdTaggedAsVideoAdAfterPoppingOutIsPopOutVideoAd) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(),
                                     kInlinePlayerHtml,
                                     WebURL(KURL("https://example.com")));
  auto* ad_element = TagAdElement(/*as_video_ad=*/false);
  auto* player_element = GetDocument().getElementById(AtomicString("player"));

  ScrollTo(100);
  UpdateLifecycle();

  ScrollTo(400);
  UpdateLifecycle();
  player_element->setAttribute(html_names::kStyleAttr,
                               AtomicString(kDockedPlayerStyle));
  UpdateLifecycle();

  ScrollTo(700);
  UpdateLifecycle();

  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));

  // Scroll back to the top, upon which the player pops back into its inline
  // slot. Then scroll down while it moves along with the document, which
  // confirms that it's inline again.
  ScrollTo(0);
  UpdateLifecycle();
  player_element->setAttribute(html_names::kStyleAttr,
                               AtomicString(kInlinePlayerStyle));
  UpdateLifecycle();
  ScrollTo(100);
  UpdateLifecycle();

  // The ad is tagged as a video ad only after it has popped out and back in. It
  // still counts as a sticky video ad, as well as a sticky pop-out video ad.
  ad_element->UpdateToVideoAd();
  UpdateLifecycle();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kStickyVideoAdDetected));
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kStickyPopOutVideoAdDetected));
}

TEST_F(DisplayAdElementMonitorTest, HighlightAdsRequiresFirstContentfulPaint) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <img id="ad" style="position:absolute; left:100px; top:10px; width:300px; height:250px;">
  )",
                                     WebURL(KURL("https://example.com")));
  UpdateLifecycle();

  auto* ad =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));

  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());

  ad->SetIsAdRelated(NoProvenance{});
  GetDocument().GetPage()->GetSettings().SetHighlightAds(true);
  UpdateLifecycle();

  // Prior to First Contentful Paint, the ad should not be highlighted.
  EXPECT_FALSE(ad->ShouldHighlightAd());

  // Once First Contentful Paint occurs, the ad should be highlighted.
  MarkFirstContentfulPaint();
  UpdateLifecycle();

  EXPECT_TRUE(ad->ShouldHighlightAd());
}

TEST_F(DisplayAdElementMonitorTest, ReportingUnscalesByZoomFactor) {
  frame_test_helpers::LoadHTMLString(helper_.LocalMainFrame(), R"(
    <body style="margin: 0">
      <div style="height: 1000px"></div>
      <img id="ad" style="position:fixed; left:10px; top:10px; width:60px; height:60px;">
      <img id="in_flow_ad" style="position:absolute; left:100px; top:11px; width:60px; height:60px;">
      <img id="pixel" style="position:fixed; left:200px; top:100px; width:1px; height:1px;">
    </body>
  )",
                                     WebURL(KURL("https://example.com")));
  MarkFirstContentfulPaint();
  GetDocument().GetFrame()->SetLayoutZoomFactor(2.0f);
  UpdateLifecycle();

  auto* ad_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("ad")));
  auto* in_flow_ad_element = To<HTMLImageElement>(
      GetDocument().getElementById(AtomicString("in_flow_ad")));
  auto* pixel_element =
      To<HTMLImageElement>(GetDocument().getElementById(AtomicString("pixel")));

  // At 2x zoom, the 800x2000 physical main frame document and 800x600 physical
  // viewport must be unscaled to (0, 0, 400, 1000) and (0, 0, 400, 300) CSS
  // pixels, respectively. The physical bounding box of `ad` is (20, 20, 120,
  // 120), which must be unscaled to CSS pixels (10, 10, 60, 60) when reported,
  // and `in_flow_ad` at physical (200, 22, 120, 120) unscales to (100, 11, 60,
  // 60). Meanwhile, `pixel` has a physical bounding box of (400, 200, 2, 2),
  // which unscales to 1x1 CSS pixels and must be excluded as a tracking pixel.
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(10, 10, 60, 60)));
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(in_flow_ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 11, 60, 60)));
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  pixel_element->GetDomNodeId(), testing::_))
      .Times(0);
  ad_element->SetIsAdRelated(NoProvenance{});
  in_flow_ad_element->SetIsAdRelated(NoProvenance{});
  pixel_element->SetIsAdRelated(NoProvenance{});
  UpdateLifecycle();
  EXPECT_EQ(MockObserver().last_main_frame_rect(), gfx::Rect(0, 0, 400, 1000));
  EXPECT_EQ(MockObserver().last_main_frame_viewport_rect(),
            gfx::Rect(0, 0, 400, 300));
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Scroll down by 100 physical pixels (50 CSS pixels at 2x zoom). Both the
  // viewport scroll offset and the fixed-position ad's document-relative Y
  // coordinate must be unscaled by the 2x zoom factor, while `in_flow_ad`'s
  // document-relative geometry remains unchanged and must not be re-reported.
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 100), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(10, 60, 60, 60)));
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(in_flow_ad_element->GetDomNodeId(),
                                            testing::_))
      .Times(0);
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  pixel_element->GetDomNodeId(), testing::_))
      .Times(0);
  UpdateLifecycle();
  EXPECT_EQ(MockObserver().last_main_frame_rect(), gfx::Rect(0, 0, 400, 1000));
  EXPECT_EQ(MockObserver().last_main_frame_viewport_rect(),
            gfx::Rect(0, 50, 400, 300));
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // At 1.5x fractional zoom with a 2px physical scroll offset, `pixel`'s
  // document-relative physical Y range is [152, 153.5]. Unscaling size
  // independently of origin ensures its unscaled size remains 1x1 CSS pixels
  // and continues to be excluded. Meanwhile, `in_flow_ad` (whose physical Y
  // range in the document is [16.5, 106.5]) must retain its exact unscaled
  // bounds (100, 11, 60, 60) without sending spurious updates across fractional
  // zoom or fractional scroll offsets (e.g. 1.5px physical = 1 CSS px).
  GetDocument().GetFrame()->SetLayoutZoomFactor(1.5f);
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 2), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(10, 11, 60, 60)));
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(in_flow_ad_element->GetDomNodeId(),
                                            testing::_))
      .Times(0);
  EXPECT_CALL(MockObserver(), OnMainFrameAdRectangleChanged(
                                  pixel_element->GetDomNodeId(), testing::_))
      .Times(0);
  UpdateLifecycle();
  EXPECT_EQ(MockObserver().last_main_frame_rect(), gfx::Rect(0, 0, 533, 1000));
  EXPECT_EQ(MockObserver().last_main_frame_viewport_rect(),
            gfx::Rect(0, 1, 533, 400));
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // Scroll to a fractional physical offset (1.5 physical pixels = 1 CSS pixel
  // at 1.5x zoom). Neither `ad` (still at CSS Y=11) nor `in_flow_ad` (still at
  // CSS (100, 11, 60, 60)) should emit a redundant rectangle update.
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 1.5f), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(testing::_, testing::_))
      .Times(0);
  UpdateLifecycle();
  EXPECT_EQ(MockObserver().last_main_frame_rect(), gfx::Rect(0, 0, 533, 1000));
  EXPECT_EQ(MockObserver().last_main_frame_viewport_rect(),
            gfx::Rect(0, 1, 533, 400));
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  // At 1.1x zoom with a half-pixel CSS offset (`top: 10.5px`), `in_flow_ad`'s
  // physical Y in `LayoutView` is `LayoutUnit(10.5 * 1.1) = 739 / 64 =
  // 11.546875`, which unscales to `10.497159` and rounds to Y=10 at scroll=0.
  // Scrolling by 1 CSS pixel (`1.1f` physical pixels, which is not a multiple
  // of 1/64) must cancel out the `LayoutUnit`-floored `ScrolledContentOffset()`
  // identically so `in_flow_ad` stays at Y=10 instead of flipping to Y=11.
  in_flow_ad_element->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position:absolute; left:100px; top:10.5px; width:60px; "
                   "height:60px;"));
  GetDocument().GetFrame()->SetLayoutZoomFactor(1.1f);
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 0), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(10, 10, 60, 60)));
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(in_flow_ad_element->GetDomNodeId(),
                                            gfx::Rect(100, 10, 60, 60)));
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());

  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 1.1f), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(ad_element->GetDomNodeId(),
                                            gfx::Rect(10, 11, 60, 60)));
  EXPECT_CALL(MockObserver(),
              OnMainFrameAdRectangleChanged(in_flow_ad_element->GetDomNodeId(),
                                            testing::_))
      .Times(0);
  UpdateLifecycle();
  testing::Mock::VerifyAndClearExpectations(&MockObserver());
}

}  // namespace blink
