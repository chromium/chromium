/*
 * Copyright (C) 2011, 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/public/web/web_view.h"

#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "cc/trees/layer_tree_host.h"
#include "gin/handle.h"
#include "gin/object_template_builder.h"
#include "gin/wrappable.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "skia/ext/font_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_coalesced_input_event.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/common/widget/device_emulation_params.h"
#include "third_party/blink/public/mojom/frame/tree_scope_type.mojom-blink.h"
#include "third_party/blink/public/mojom/input/focus_type.mojom-blink.h"
#include "third_party/blink/public/mojom/input/touch_event.mojom-blink.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom-shared.h"
#include "third_party/blink/public/mojom/page/page.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/web_drag_data.h"
#include "third_party/blink/public/public_buildflags.h"
#include "third_party/blink/public/test/test_web_frame_content_dumper.h"
#include "third_party/blink/public/web/web_autofill_client.h"
#include "third_party/blink/public/web/web_console_message.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_hit_test_result.h"
#include "third_party/blink/public/web/web_input_method_controller.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_local_frame_client.h"
#include "third_party/blink/public/web/web_local_frame_observer.h"
#include "third_party/blink/public/web/web_non_composited_widget_client.h"
#include "third_party/blink/public/web/web_print_params.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/public/web/web_settings.h"
#include "third_party/blink/public/web/web_view_client.h"
#include "third_party/blink/public/web/web_widget.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_document.h"
#include "third_party/blink/renderer/core/clipboard/data_transfer.h"
#include "third_party/blink/renderer/core/css/css_default_style_sheets.h"
#include "third_party/blink/renderer/core/css/css_style_declaration.h"
#include "third_party/blink/renderer/core/css/media_query_list_listener.h"
#include "third_party/blink/renderer/core/css/media_query_matcher.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/ime/input_method_controller.h"
#include "third_party/blink/renderer/core/editing/markers/document_marker_controller.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/exported/web_page_popup_impl.h"
#include "third_party/blink/renderer/core/exported/web_settings_impl.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/event_handler_registry.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/forms/external_date_time_chooser.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/forms/internal_popup_menu.h"
#include "third_party/blink/renderer/core/html/html_document.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_object_element.h"
#include "third_party/blink/renderer/core/html/html_span_element.h"
#include "third_party/blink/renderer/core/inspector/dev_tools_emulator.h"
#include "third_party/blink/renderer/core/layout/layout_theme.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/loader/frame_load_request.h"
#include "third_party/blink/renderer/core/loader/interactive_detector.h"
#include "third_party/blink/renderer/core/page/autoscroll_controller.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/context_menu_controller.h"
#include "third_party/blink/renderer/core/page/drag_actions.h"
#include "third_party/blink/renderer/core/page/drag_controller.h"
#include "third_party/blink/renderer/core/page/drag_state.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/page/page_hidden_state.h"
#include "third_party/blink/renderer/core/page/page_popup_client.h"
#include "third_party/blink/renderer/core/page/print_context.h"
#include "third_party/blink/renderer/core/page/scoped_browsing_context_group_pauser.h"
#include "third_party/blink/renderer/core/page/scoped_page_pauser.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_painter.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/scroll/scroll_types.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/fake_web_plugin.h"
#include "third_party/blink/renderer/core/testing/mock_clipboard_host.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/testing/web_view_test_helper.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/cursors.h"
#include "third_party/blink/renderer/platform/fonts/font_cache.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_record_builder.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/keyboard_codes.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/scheduler/public/agent_group_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread.h"
#include "third_party/blink/renderer/platform/testing/font_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-blink.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-blink.h"
#include "ui/base/mojom/menu_source_type.mojom-blink.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "v8/include/v8.h"

#if BUILDFLAG(ENABLE_UNHANDLED_TAP)
#include "third_party/blink/public/mojom/unhandled_tap_notifier/unhandled_tap_notifier.mojom-blink.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#endif  // BUILDFLAG(ENABLE_UNHANDLED_TAP)

#if BUILDFLAG(IS_ANDROID)
#include "base/containers/span.h"
#include "cc/trees/layer_tree_settings.h"
#include "third_party/blink/public/web/web_navigation_params.h"
#endif  // BUILDFLAG(IS_ANDROID)

using blink::frame_test_helpers::LoadFrame;
using blink::test::RunPendingTasks;
using blink::url_test_helpers::RegisterMockedURLLoad;
using blink::url_test_helpers::ToKURL;

namespace blink {

enum HorizontalScrollbarState {
  kNoHorizontalScrollbar,
  kVisibleHorizontalScrollbar,
};

enum VerticalScrollbarState {
  kNoVerticalScrollbar,
  kVisibleVerticalScrollbar,
};

class TestData {
 public:
  void SetWebView(WebView* web_view) { web_view_ = To<WebViewImpl>(web_view); }
  void SetSize(const gfx::Size& new_size) { size_ = new_size; }
  HorizontalScrollbarState GetHorizontalScrollbarState() const {
    return web_view_->HasHorizontalScrollbar() ? kVisibleHorizontalScrollbar
                                               : kNoHorizontalScrollbar;
  }
  VerticalScrollbarState GetVerticalScrollbarState() const {
    return web_view_->HasVerticalScrollbar() ? kVisibleVerticalScrollbar
                                             : kNoVerticalScrollbar;
  }
  int Width() const { return size_.width(); }
  int Height() const { return size_.height(); }

 private:
  gfx::Size size_;
  raw_ptr<WebViewImpl, UnprotectedInRelease | DanglingUntriaged> web_view_;
};

class AutoResizeWebViewClient : public WebViewClient {
 public:
  // WebViewClient methods
  void DidAutoResize(const gfx::Size& new_size) override {
    test_data_.SetSize(new_size);
    ++resize_count_;
  }

  // Local methods
  TestData& GetTestData() { return test_data_; }
  int ResizeCount() const { return resize_count_; }

 private:
  TestData test_data_;
  int resize_count_ = 0;
};

class WebViewTest : public testing::Test {
 public:
  // Observer that remembers the most recent visibility callback, if any.
  class MockWebViewObserver : public WebViewObserver {
   public:
    explicit MockWebViewObserver(WebView* web_view)
        : WebViewObserver(web_view) {}
    ~MockWebViewObserver() override = default;

    blink::mojom::PageVisibilityState page_visibility_and_clear() {
      auto t = *page_visibility_;
      page_visibility_.reset();
      return t;
    }

    // WebViewObserver
    void OnPageVisibilityChanged(
        blink::mojom::PageVisibilityState page_visibility) override {
      page_visibility_ = page_visibility;
    }

    // We live on the stack, so do nothing here.
    void OnDestruct() override {}

   private:
    std::optional<blink::mojom::PageVisibilityState> page_visibility_;
  };

  explicit WebViewTest(frame_test_helpers::CreateTestWebFrameWidgetCallback
                           create_web_frame_callback = base::NullCallback())
      : web_view_helper_(std::move(create_web_frame_callback)) {}

  void SetUp() override {
    // Advance clock so time is not 0.
    task_environment_.FastForwardBy(base::Seconds(1));
    skia::InitializeFontRendering();
  }

  void TearDown() override {
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
    web_view_helper_.Reset();
    MemoryCache::Get()->EvictResources();
    // Clear lazily loaded style sheets.
    CSSDefaultStyleSheets::Instance().PrepareForLeakDetection();
    ThreadState::Current()->CollectAllGarbageForTesting();
    // WebView::ApplyWebPreferences() sets process-global runtime features
    // (e.g. Accelerated2dCanvas). Restore them so they don't leak into later
    // tests in the same process.
    runtime_enabled_features_backup_.Restore();
  }

 protected:
  void SetViewportSize(const gfx::Size& size) {
    cc::LayerTreeHost* layer_tree_host = web_view_helper_.GetLayerTreeHost();
    layer_tree_host->SetViewportRectAndScale(
        gfx::Rect(size), /*device_scale_factor=*/1.f,
        layer_tree_host->local_surface_id_from_parent());
  }

  std::string RegisterMockedHttpURLLoad(const std::string& file_name) {
    // TODO(crbug.com/751425): We should use the mock functionality
    // via |web_view_helper_|.
    return url_test_helpers::RegisterMockedURLLoadFromBase(
               WebString::FromUtf8(base_url_), test::CoreTestDataPath(),
               WebString::FromUtf8(file_name))
        .GetString()
        .Utf8();
  }

  void TestAutoResize(const gfx::Size& min_auto_resize,
                      const gfx::Size& max_auto_resize,
                      const std::string& page_width,
                      const std::string& page_height,
                      int expected_width,
                      int expected_height,
                      HorizontalScrollbarState expected_horizontal_state,
                      VerticalScrollbarState expected_vertical_state);
  WebLocalFrameImpl* InitializeAutoResizeWebView(
      const std::string& html,
      AutoResizeWebViewClient& client);

  void TestTextInputType(WebTextInputType expected_type,
                         const std::string& html_file);
  void TestInputMode(WebTextInputMode expected_input_mode,
                     const std::string& html_file);
  void TestInputAction(ui::TextInputAction expected_input_action,
                       const std::string& html_file);
  bool SimulateGestureAtElement(
      WebInputEvent::Type,
      Element*,
      WebPointerProperties::PointerType primary_pointer_type =
          WebPointerProperties::PointerType::kTouch);
  bool SimulateGestureAtElementById(
      WebInputEvent::Type,
      const WebString& id,
      WebPointerProperties::PointerType primary_pointer_type =
          WebPointerProperties::PointerType::kTouch);
  WebGestureEvent BuildTapEvent(WebInputEvent::Type,
                                int tap_event_count,
                                const gfx::PointF& position_in_widget);
  bool SimulateTapEventAtElement(WebInputEvent::Type,
                                 int tap_event_count,
                                 Element*);
  bool SimulateTapEventAtElementById(WebInputEvent::Type,
                                     int tap_event_count,
                                     const WebString& id);
  gfx::PointF GetElementCenterPoint(const Element* element_id);
  gfx::PointF GetElementCenterPointInFrame(const Element* element,
                                           const WebLocalFrameImpl* frame);

  ExternalDateTimeChooser* GetExternalDateTimeChooser(
      WebViewImpl* web_view_impl);

  void UpdateAllLifecyclePhases() {
    web_view_helper_.GetWebView()->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
  }

  InteractiveDetector* GetTestInteractiveDetector(Document& document) {
    InteractiveDetector* detector(InteractiveDetector::From(document));
    EXPECT_NE(nullptr, detector);
    return detector;
  }

  std::string base_url_{"http://www.test.com/"};
  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  frame_test_helpers::WebViewHelper web_view_helper_;

 private:
  // Snapshot of the runtime features when the test started. See TearDown().
  RuntimeEnabledFeatures::Backup runtime_enabled_features_backup_;
};

class WebViewTestTouchDragEndContextMenuWithPointerType
    : public WebViewTest,
      public testing::WithParamInterface<
          std::tuple<bool, WebPointerProperties::PointerType>> {};

class WebViewTestWithPointerType
    : public WebViewTest,
      public ::testing::WithParamInterface<WebPointerProperties::PointerType> {
};

static bool HitTestIsContentEditable(WebView* view, int x, int y) {
  gfx::PointF hit_point(x, y);
  WebHitTestResult hit_test_result =
      view->MainFrameWidget()->HitTestResultAt(hit_point);
  return hit_test_result.IsContentEditable();
}

static std::string HitTestElementId(WebView* view, int x, int y) {
  gfx::PointF hit_point(x, y);
  WebHitTestResult hit_test_result =
      view->MainFrameWidget()->HitTestResultAt(hit_point);
  return hit_test_result.GetNode().To<WebElement>().GetAttribute("id").Utf8();
}

static Color OutlineColor(Element* element) {
  return element->GetComputedStyle()->VisitedDependentColor(
      GetCSSPropertyOutlineColor());
}

TEST_F(WebViewTest, HitTestContentEditableImageMaps) {
  std::string url =
      RegisterMockedHttpURLLoad("content-editable-image-maps.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 500));

  EXPECT_EQ("areaANotEditable", HitTestElementId(web_view, 25, 25));
  EXPECT_FALSE(HitTestIsContentEditable(web_view, 25, 25));
  EXPECT_EQ("imageANotEditable", HitTestElementId(web_view, 75, 25));
  EXPECT_FALSE(HitTestIsContentEditable(web_view, 75, 25));

  EXPECT_EQ("areaBNotEditable", HitTestElementId(web_view, 25, 125));
  EXPECT_FALSE(HitTestIsContentEditable(web_view, 25, 125));
  EXPECT_EQ("imageBEditable", HitTestElementId(web_view, 75, 125));
  EXPECT_TRUE(HitTestIsContentEditable(web_view, 75, 125));

  EXPECT_EQ("areaCNotEditable", HitTestElementId(web_view, 25, 225));
  EXPECT_FALSE(HitTestIsContentEditable(web_view, 25, 225));
  EXPECT_EQ("imageCNotEditable", HitTestElementId(web_view, 75, 225));
  EXPECT_FALSE(HitTestIsContentEditable(web_view, 75, 225));

  EXPECT_EQ("areaDEditable", HitTestElementId(web_view, 25, 325));
  EXPECT_TRUE(HitTestIsContentEditable(web_view, 25, 325));
  EXPECT_EQ("imageDNotEditable", HitTestElementId(web_view, 75, 325));
  EXPECT_FALSE(HitTestIsContentEditable(web_view, 75, 325));
}

static std::string HitTestAbsoluteUrl(WebView* view, int x, int y) {
  gfx::PointF hit_point(x, y);
  WebHitTestResult hit_test_result =
      view->MainFrameWidget()->HitTestResultAt(hit_point);
  return hit_test_result.AbsoluteImageURL().GetString().Utf8();
}

static WebElement HitTestUrlElement(WebView* view, int x, int y) {
  gfx::PointF hit_point(x, y);
  WebHitTestResult hit_test_result =
      view->MainFrameWidget()->HitTestResultAt(hit_point);
  return hit_test_result.UrlElement();
}

TEST_F(WebViewTest, ImageMapUrls) {
  std::string url = RegisterMockedHttpURLLoad("image-map.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(400, 400));

  std::string image_url =
      "data:image/gif;base64,R0lGODlhAQABAIAAAAUEBAAAACwAAAAAAQABAAACAkQBADs=";

  EXPECT_EQ("area", HitTestElementId(web_view, 25, 25));
  EXPECT_EQ("area",
            HitTestUrlElement(web_view, 25, 25).GetAttribute("id").Utf8());
  EXPECT_EQ(image_url, HitTestAbsoluteUrl(web_view, 25, 25));

  EXPECT_EQ("image", HitTestElementId(web_view, 75, 25));
  EXPECT_TRUE(HitTestUrlElement(web_view, 75, 25).IsNull());
  EXPECT_EQ(image_url, HitTestAbsoluteUrl(web_view, 75, 25));
}

TEST_F(WebViewTest, BrokenImage) {
  url_test_helpers::RegisterMockedErrorURLLoad(
      KURL(ToKURL(base_url_), "non_existent.png"));
  std::string url = RegisterMockedHttpURLLoad("image-broken.html");

  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->GetSettings()->SetLoadsImagesAutomatically(true);
  LoadFrame(web_view->MainFrameImpl(), url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(400, 400));

  std::string image_url = "http://www.test.com/non_existent.png";

  EXPECT_EQ("image", HitTestElementId(web_view, 25, 25));
  EXPECT_TRUE(HitTestUrlElement(web_view, 25, 25).IsNull());
  EXPECT_EQ(image_url, HitTestAbsoluteUrl(web_view, 25, 25));
}

TEST_F(WebViewTest, BrokenInputImage) {
  url_test_helpers::RegisterMockedErrorURLLoad(
      KURL(ToKURL(base_url_), "non_existent.png"));
  std::string url = RegisterMockedHttpURLLoad("input-image-broken.html");

  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->GetSettings()->SetLoadsImagesAutomatically(true);
  LoadFrame(web_view->MainFrameImpl(), url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(400, 400));

  std::string image_url = "http://www.test.com/non_existent.png";

  EXPECT_EQ("image", HitTestElementId(web_view, 25, 25));
  EXPECT_TRUE(HitTestUrlElement(web_view, 25, 25).IsNull());
  EXPECT_EQ(image_url, HitTestAbsoluteUrl(web_view, 25, 25));
}

TEST_F(WebViewTest, SetBaseBackgroundColor) {
  const SkColor kDarkCyan = SkColorSetARGB(0xFF, 0x22, 0x77, 0x88);
  const SkColor kTranslucentPutty = SkColorSetARGB(0x80, 0xBF, 0xB1, 0x96);

  WebViewImpl* web_view = web_view_helper_.Initialize();
  EXPECT_EQ(SK_ColorWHITE, web_view->BackgroundColor());

  web_view->SetPageBaseBackgroundColor(SK_ColorBLUE);
  EXPECT_EQ(SK_ColorBLUE, web_view->BackgroundColor());

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<html><head><style>body "
      "{background-color:#227788}</style></head></"
      "html>",
      base_url);
  EXPECT_EQ(kDarkCyan, web_view->BackgroundColor());

  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<html><head><style>body "
                                     "{background-color:rgba(255,0,0,0.5)}</"
                                     "style></head></html>",
                                     base_url);
  // Expected: red (50% alpha) blended atop base of SK_ColorBLUE.
  EXPECT_EQ(0xFF80007F, web_view->BackgroundColor());

  web_view->SetPageBaseBackgroundColor(kTranslucentPutty);
  // Expected: red (50% alpha) blended atop kTranslucentPutty. Note the alpha.
  EXPECT_EQ(0xC0EA3B32, web_view->BackgroundColor());

  web_view->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<html><head><style>body "
                                     "{background-color:transparent}</style></"
                                     "head></html>",
                                     base_url);
  // Expected: transparent on top of transparent will still be transparent.
  EXPECT_EQ(SK_ColorTRANSPARENT, web_view->BackgroundColor());

  LocalFrame* frame = web_view->MainFrameImpl()->GetFrame();
  // The shutdown() calls are a hack to prevent this test
  // from violating invariants about frame state during navigation/detach.
  frame->GetDocument()->Shutdown();

  // Creating a new frame view with the background color having 0 alpha.
  frame->CreateView(gfx::Size(1024, 768), Color::kTransparent);
  EXPECT_EQ(Color::kTransparent, frame->View()->BaseBackgroundColor());
  frame->View()->Dispose();

  const Color transparent_red(100, 0, 0, 0);
  frame->CreateView(gfx::Size(1024, 768), transparent_red);
  EXPECT_EQ(transparent_red, frame->View()->BaseBackgroundColor());
  frame->View()->Dispose();
}

TEST_F(WebViewTest, SetBaseBackgroundColorBeforeMainFrame) {
  // Note: this test doesn't use WebViewHelper since it intentionally runs
  // initialization code between WebView and WebLocalFrame creation.
  WebViewClient web_view_client;
  WebViewImpl* web_view = web_view_helper_.CreateWebView(
      &web_view_client, /*compositing_enabled=*/true);
  EXPECT_NE(SK_ColorBLUE, web_view->BackgroundColor());
  // WebView does not have a frame yet; while it's possible to set the page
  // background color, it won't have any effect until a local main frame is
  // attached.
  web_view->SetPageBaseBackgroundColor(SK_ColorBLUE);
  EXPECT_NE(SK_ColorBLUE, web_view->BackgroundColor());

  frame_test_helpers::TestWebFrameClient web_frame_client;
  WebLocalFrame* frame = WebLocalFrame::CreateMainFrame(
      web_view, &web_frame_client, nullptr, mojo::NullRemote(),
      LocalFrameToken(), DocumentToken(), base::UnguessableToken::Create(),
      InitiatorStateToken(), nullptr);
  web_frame_client.Bind(frame);

  frame_test_helpers::TestWebFrameWidget* widget =
      web_view_helper_.CreateFrameWidgetAndInitializeCompositing(frame);
  web_view->DidAttachLocalMainFrame();

  // The color should be passed to the compositor.
  cc::LayerTreeHost* host = widget->LayerTreeHostForTesting();
  EXPECT_EQ(SK_ColorBLUE, web_view->BackgroundColor());
  EXPECT_EQ(SkColors::kBlue, host->background_color());

  web_view->Close();
}

TEST_F(WebViewTest, SetBaseBackgroundColorAndBlendWithExistingContent) {
  const SkColor kAlphaRed = SkColorSetARGB(0x80, 0xFF, 0x00, 0x00);
  const SkColor kAlphaGreen = SkColorSetARGB(0x80, 0x00, 0xFF, 0x00);
  const int kWidth = 100;
  const int kHeight = 100;

  WebViewImpl* web_view = web_view_helper_.Initialize();

  // Set WebView background to green with alpha.
  web_view->SetPageBaseBackgroundColor(kAlphaGreen);
  web_view->GetSettings()->SetShouldClearDocumentBackground(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(kWidth, kHeight));
  UpdateAllLifecyclePhases();

  // Set canvas background to red with alpha.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kWidth, kHeight);
  SkCanvas canvas(bitmap, SkSurfaceProps{});
  canvas.clear(kAlphaRed);

  PaintRecordBuilder builder;

  // Paint the root of the main frame in the way that CompositedLayerMapping
  // would.
  LocalFrameView* view = web_view_helper_.LocalMainFrame()->GetFrameView();
  PaintLayer* root_layer = view->GetLayoutView()->Layer();

  view->GetLayoutView()->GetDocument().Lifecycle().AdvanceTo(
      DocumentLifecycle::kInPaint);
  PaintLayerPainter(*root_layer).Paint(builder.Context());
  view->GetLayoutView()->GetDocument().Lifecycle().AdvanceTo(
      DocumentLifecycle::kPaintClean);
  builder.EndRecording().Playback(&canvas);

  // The result should be a blend of red and green.
  SkColor color = bitmap.getColor(kWidth / 2, kHeight / 2);
  EXPECT_TRUE(SkColorGetR(color));
  EXPECT_TRUE(SkColorGetG(color));
}

TEST_F(WebViewTest, SetBaseBackgroundColorWithColorScheme) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  ColorSchemeHelper color_scheme_helper(*(web_view->GetPage()));
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  web_view->SetPageBaseBackgroundColor(SK_ColorBLUE);

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<style>:root { color-scheme: light dark }<style>", base_url);
  UpdateAllLifecyclePhases();

  LocalFrameView* frame_view = web_view->MainFrameImpl()->GetFrame()->View();
  EXPECT_EQ(Color(0, 0, 255), frame_view->BaseBackgroundColor());

  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color(0x12, 0x12, 0x12), frame_view->BaseBackgroundColor());

  // Don't let dark color-scheme override a transparent background.
  web_view->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
  EXPECT_EQ(Color::kTransparent, frame_view->BaseBackgroundColor());
  web_view->SetPageBaseBackgroundColor(SK_ColorBLUE);
  EXPECT_EQ(Color(0x12, 0x12, 0x12), frame_view->BaseBackgroundColor());

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  Document* document = frame->GetFrame()->GetDocument();
  CHECK(document);
  color_scheme_helper.SetInForcedColors(*document, /*in_forced_colors=*/true);
  UpdateAllLifecyclePhases();

  mojom::blink::ColorScheme color_scheme = mojom::blink::ColorScheme::kLight;
  Color system_background_color = LayoutTheme::GetTheme().SystemColor(
      CSSValueID::kCanvas,
      /*theme_info=*/
      {.color_provider = web_view->GetPage()->GetColorProviderForPainting(
           color_scheme, /*in_forced_colors=*/true),
       .color_scheme = color_scheme,
       .in_forced_colors = true,
       .can_expose_system_accent_color =
           document->IsInWebAppScope() && document->IsInitialProfile()});
  EXPECT_EQ(system_background_color, frame_view->BaseBackgroundColor());

  color_scheme_helper.SetInForcedColors(*document, /*in_forced_colors=*/false);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color(0x12, 0x12, 0x12), frame_view->BaseBackgroundColor());

  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color(0, 0, 255), frame_view->BaseBackgroundColor());
}

TEST_F(WebViewTest, FocusIsInactive) {
  RegisterMockedHttpURLLoad("visible_iframe.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "visible_iframe.html");

  web_view->MainFrameWidget()->SetFocus(true);
  web_view->SetIsActive(true);
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  EXPECT_TRUE(IsA<HTMLDocument>(frame->GetFrame()->GetDocument()));

  Document* document = frame->GetFrame()->GetDocument();
  EXPECT_TRUE(document->hasFocus());
  web_view->MainFrameWidget()->SetFocus(false);
  web_view->SetIsActive(false);
  EXPECT_FALSE(document->hasFocus());
  web_view->MainFrameWidget()->SetFocus(true);
  web_view->SetIsActive(true);
  EXPECT_TRUE(document->hasFocus());
  web_view->MainFrameWidget()->SetFocus(true);
  web_view->SetIsActive(false);
  EXPECT_FALSE(document->hasFocus());
  web_view->MainFrameWidget()->SetFocus(false);
  web_view->SetIsActive(true);
  EXPECT_FALSE(document->hasFocus());
  web_view->SetIsActive(false);
  web_view->MainFrameWidget()->SetFocus(true);
  EXPECT_TRUE(document->hasFocus());
  web_view->SetIsActive(true);
  web_view->MainFrameWidget()->SetFocus(false);
  EXPECT_FALSE(document->hasFocus());
}

TEST_F(WebViewTest, DocumentHasFocus) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameWidget()->SetFocus(true);

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<input id=input></input>"
      "<div id=log></div>"
      "<script>"
      "  document.getElementById('input').addEventListener('focus', () => {"
      "    document.getElementById('log').textContent = 'document.hasFocus(): "
      "' + document.hasFocus();"
      "  });"
      "  document.getElementById('input').addEventListener('blur', () => {"
      "    document.getElementById('log').textContent = '';"
      "  });"
      "  document.getElementById('input').focus();"
      "</script>",
      base_url);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  Document* document = frame->GetFrame()->GetDocument();
  WebElement log_element = frame->GetDocument().GetElementById("log");
  EXPECT_TRUE(document->hasFocus());
  EXPECT_EQ("document.hasFocus(): true", log_element.TextContent());

  web_view->SetIsActive(false);
  web_view->MainFrameWidget()->SetFocus(false);
  EXPECT_FALSE(document->hasFocus());
  EXPECT_TRUE(log_element.TextContent().IsEmpty());

  web_view->MainFrameWidget()->SetFocus(true);
  EXPECT_TRUE(document->hasFocus());
  EXPECT_EQ("document.hasFocus(): true", log_element.TextContent());
}

TEST_F(WebViewTest, PlatformColorsChangedOnDeviceEmulation) {
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view_impl->MainFrameImpl(),
      "<style>"
      "  span { outline-color: -webkit-focus-ring-color; }"
      "</style>"
      "<span id='span1'></span>",
      base_url);
  UpdateAllLifecyclePhases();

  DeviceEmulationParams params;
  params.screen_type = mojom::EmulatedScreenType::kMobile;

  Document& document =
      *web_view_impl->MainFrameImpl()->GetFrame()->GetDocument();

  Element* span1 = document.getElementById(AtomicString("span1"));
  ASSERT_TRUE(span1);

  // Check non-MobileLayoutTheme color.
  Color original = LayoutTheme::GetTheme().FocusRingColor(
      span1->ComputedStyleRef().UsedColorScheme());
  EXPECT_EQ(original, OutlineColor(span1));

  // Set the focus ring color for the mobile theme to something known.
  Color custom_color = Color::FromRGB(123, 145, 167);
  {
    ScopedMobileLayoutThemeForTest mobile_layout_theme_enabled(true);
    LayoutTheme::GetTheme().SetCustomFocusRingColor(custom_color);
  }

  EXPECT_NE(custom_color, original);
  web_view_impl->EnableDeviceEmulation(params);

  // Enabling the mobile profile must synchronously process the platform-color
  // invalidation rather than leave the original color in computed style.
  EXPECT_FALSE(document.NeedsLayoutTreeUpdate());
  EXPECT_EQ(custom_color, OutlineColor(span1));

  // Elements attached after the transition should use the mobile theme too.
  auto* span2 = MakeGarbageCollected<HTMLSpanElement>(document);
  document.body()->AppendChild(span2);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(custom_color, OutlineColor(span1));
  EXPECT_EQ(custom_color, OutlineColor(span2));

  // Disabling the mobile profile must synchronously restore the embedder
  // theme's computed color as well.
  web_view_impl->DisableDeviceEmulation();
  EXPECT_FALSE(document.NeedsLayoutTreeUpdate());
  EXPECT_EQ(original, OutlineColor(span1));
  EXPECT_EQ(original, OutlineColor(span2));

  auto* span3 = MakeGarbageCollected<HTMLSpanElement>(document);
  document.body()->AppendChild(span3);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(original, OutlineColor(span1));
  EXPECT_EQ(original, OutlineColor(span2));
  EXPECT_EQ(original, OutlineColor(span3));
}

TEST_F(WebViewTest, UpdateColorProvidersInvalidatesOnlyTargetPage) {
  base::test::ScopedFeatureList scoped_feature_list(
      ::features::kThemeChangeOptimizationV2);

  WebViewImpl* web_view_1 = web_view_helper_.Initialize();
  frame_test_helpers::WebViewHelper web_view_helper_2;
  WebViewImpl* web_view_2 = web_view_helper_2.Initialize();

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view_1->MainFrameImpl(),
                                     "<div>Page 1</div>", base_url);
  frame_test_helpers::LoadHTMLString(web_view_2->MainFrameImpl(),
                                     "<div>Page 2</div>", base_url);

  web_view_1->MainFrameViewWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);
  web_view_2->MainFrameViewWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  Document& doc_1 = *web_view_1->MainFrameImpl()->GetFrame()->GetDocument();
  Document& doc_2 = *web_view_2->MainFrameImpl()->GetFrame()->GetDocument();
  ASSERT_FALSE(doc_1.NeedsLayoutTreeUpdate());
  ASSERT_FALSE(doc_2.NeedsLayoutTreeUpdate());

  ColorProviderColorMaps color_maps = ColorProviderColorMaps::CreateDefault();
  color_maps
      .light_colors_map[color::mojom::RendererColorId::kColorCssSystemBtnFace] =
      SK_ColorRED;

  web_view_1->UpdateColorProviders(color_maps);

  EXPECT_TRUE(doc_1.NeedsLayoutTreeUpdate());
  EXPECT_TRUE(doc_1.GetLayoutView()->ShouldCheckForPaintInvalidation());
  EXPECT_FALSE(doc_2.NeedsLayoutTreeUpdate());
  EXPECT_FALSE(doc_2.GetLayoutView()->ShouldCheckForPaintInvalidation());
}

TEST_F(WebViewTest, ActiveState) {
  RegisterMockedHttpURLLoad("visible_iframe.html");
  WebView* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "visible_iframe.html");

  ASSERT_TRUE(web_view);

  web_view->SetIsActive(true);
  EXPECT_TRUE(web_view->IsActive());

  web_view->SetIsActive(false);
  EXPECT_FALSE(web_view->IsActive());

  web_view->SetIsActive(true);
  EXPECT_TRUE(web_view->IsActive());
}

TEST_F(WebViewTest, HitTestResultAtWithPageScale) {
  std::string url = base_url_ + "specify_size.html?" + "50px" + ":" + "50px";
  url_test_helpers::RegisterMockedURLLoad(
      ToKURL(url), test::CoreTestDataPath("specify_size.html"));
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(100, 100));
  gfx::PointF hit_point(75, 75);

  // Image is at top left quandrant, so should not hit it.
  WebHitTestResult negative_result =
      web_view->MainFrameWidget()->HitTestResultAt(hit_point);
  EXPECT_FALSE(
      negative_result.GetNode().To<WebElement>().HasHTMLTagName("img"));
  negative_result.Reset();

  // Scale page up 2x so image should occupy the whole viewport.
  web_view->SetPageScaleFactor(2.0f);
  WebHitTestResult positive_result =
      web_view->MainFrameWidget()->HitTestResultAt(hit_point);
  EXPECT_TRUE(positive_result.GetNode().To<WebElement>().HasHTMLTagName("img"));
  positive_result.Reset();
}

TEST_F(WebViewTest, HitTestResultAtWithPageScaleAndPan) {
  std::string url = base_url_ + "specify_size.html?" + "50px" + ":" + "50px";
  url_test_helpers::RegisterMockedURLLoad(
      ToKURL(url), test::CoreTestDataPath("specify_size.html"));
  WebViewImpl* web_view = web_view_helper_.Initialize();
  LoadFrame(web_view->MainFrameImpl(), url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(100, 100));
  gfx::PointF hit_point(75, 75);

  // Image is at top left quandrant, so should not hit it.
  WebHitTestResult negative_result =
      web_view->MainFrameWidget()->HitTestResultAt(hit_point);
  EXPECT_FALSE(
      negative_result.GetNode().To<WebElement>().HasHTMLTagName("img"));
  negative_result.Reset();

  // Scale page up 2x so image should occupy the whole viewport.
  web_view->SetPageScaleFactor(2.0f);
  WebHitTestResult positive_result =
      web_view->MainFrameWidget()->HitTestResultAt(hit_point);
  EXPECT_TRUE(positive_result.GetNode().To<WebElement>().HasHTMLTagName("img"));
  positive_result.Reset();

  // Pan around the zoomed in page so the image is not visible in viewport.
  web_view->SetVisualViewportOffset(gfx::PointF(100, 100));
  WebHitTestResult negative_result2 =
      web_view->MainFrameWidget()->HitTestResultAt(hit_point);
  EXPECT_FALSE(
      negative_result2.GetNode().To<WebElement>().HasHTMLTagName("img"));
  negative_result2.Reset();
}

TEST_F(WebViewTest, HitTestResultForTapWithTapArea) {
  std::string url = RegisterMockedHttpURLLoad("hit_test.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(100, 100));
  gfx::Point hit_point(55, 55);

  // Image is at top left quandrant, so should not hit it.
  WebHitTestResult negative_result =
      web_view->MainFrameWidget()->HitTestResultAt(gfx::PointF(hit_point));
  EXPECT_FALSE(
      negative_result.GetNode().To<WebElement>().HasHTMLTagName("img"));
  negative_result.Reset();

  // The tap area is 20 by 20 square, centered at 55, 55.
  gfx::Size tap_area(20, 20);
  WebHitTestResult positive_result =
      HitTestResultForTap(web_view, hit_point, tap_area);
  EXPECT_TRUE(positive_result.GetNode().To<WebElement>().HasHTMLTagName("img"));
  positive_result.Reset();

  // Move the hit point the image is just outside the tapped area now.
  hit_point = gfx::Point(61, 61);
  WebHitTestResult negative_result2 =
      HitTestResultForTap(web_view, hit_point, tap_area);
  EXPECT_FALSE(
      negative_result2.GetNode().To<WebElement>().HasHTMLTagName("img"));
  negative_result2.Reset();
}

TEST_F(WebViewTest, HitTestResultForTapWithTapAreaPageScaleAndPan) {
  std::string url = RegisterMockedHttpURLLoad("hit_test.html");
  WebViewImpl* web_view = web_view_helper_.Initialize();
  LoadFrame(web_view->MainFrameImpl(), url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(100, 100));
  gfx::Point hit_point(55, 55);

  // Image is at top left quandrant, so should not hit it.
  WebHitTestResult negative_result =
      web_view->MainFrameWidget()->HitTestResultAt(gfx::PointF(hit_point));
  EXPECT_FALSE(
      negative_result.GetNode().To<WebElement>().HasHTMLTagName("img"));
  negative_result.Reset();

  // The tap area is 20 by 20 square, centered at 55, 55.
  gfx::Size tap_area(20, 20);
  WebHitTestResult positive_result =
      HitTestResultForTap(web_view, hit_point, tap_area);
  EXPECT_TRUE(positive_result.GetNode().To<WebElement>().HasHTMLTagName("img"));
  positive_result.Reset();

  // Zoom in and pan around the page so the image is not visible in viewport.
  web_view->SetPageScaleFactor(2.0f);
  web_view->SetVisualViewportOffset(gfx::PointF(100, 100));
  WebHitTestResult negative_result2 =
      HitTestResultForTap(web_view, hit_point, tap_area);
  EXPECT_FALSE(
      negative_result2.GetNode().To<WebElement>().HasHTMLTagName("img"));
  negative_result2.Reset();
}

void WebViewTest::TestAutoResize(
    const gfx::Size& min_auto_resize,
    const gfx::Size& max_auto_resize,
    const std::string& page_width,
    const std::string& page_height,
    int expected_width,
    int expected_height,
    HorizontalScrollbarState expected_horizontal_state,
    VerticalScrollbarState expected_vertical_state) {
  AutoResizeWebViewClient client;
  std::string url =
      base_url_ + "specify_size.html?" + page_width + ":" + page_height;
  url_test_helpers::RegisterMockedURLLoad(
      ToKURL(url), test::CoreTestDataPath("specify_size.html"));
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(url, nullptr, &client);
  client.GetTestData().SetWebView(web_view);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  LocalFrameView* frame_view = frame->GetFrame()->View();
  frame->GetFrame()->GetDocument()->UpdateStyleAndLayout(
      DocumentUpdateReason::kTest);
  EXPECT_FALSE(frame_view->LayoutPending());
  EXPECT_FALSE(frame_view->NeedsLayout());

  web_view->EnableAutoResizeMode(min_auto_resize, max_auto_resize);
  EXPECT_TRUE(frame_view->LayoutPending());
  EXPECT_TRUE(frame_view->NeedsLayout());
  frame->GetFrame()->GetDocument()->UpdateStyleAndLayout(
      DocumentUpdateReason::kTest);

  EXPECT_TRUE(frame->GetFrame()->GetDocument()->IsHTMLDocument());

  EXPECT_EQ(expected_width, client.GetTestData().Width());
  EXPECT_EQ(expected_height, client.GetTestData().Height());

// Android disables main frame scrollbars.
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(expected_horizontal_state,
            client.GetTestData().GetHorizontalScrollbarState());
  EXPECT_EQ(expected_vertical_state,
            client.GetTestData().GetVerticalScrollbarState());
#endif

  // Explicitly reset to break dependency on locally scoped client.
  web_view_helper_.Reset();
}

WebLocalFrameImpl* WebViewTest::InitializeAutoResizeWebView(
    const std::string& html,
    AutoResizeWebViewClient& client) {
  WebViewImpl* web_view = web_view_helper_.Initialize(nullptr, &client);
  client.GetTestData().SetWebView(web_view);
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(), html,
      url_test_helpers::ToKURL("http://example.com/"));
  UpdateAllLifecyclePhases();
  web_view->EnableAutoResizeMode(gfx::Size(25, 25), gfx::Size(800, 600));
  UpdateAllLifecyclePhases();
  return web_view->MainFrameImpl();
}

TEST_F(WebViewTest, AutoResizeMinimumSize) {
  gfx::Size min_auto_resize(91, 56);
  gfx::Size max_auto_resize(403, 302);
  std::string page_width = "91px";
  std::string page_height = "56px";
  int expected_width = 91;
  int expected_height = 56;
  TestAutoResize(min_auto_resize, max_auto_resize, page_width, page_height,
                 expected_width, expected_height, kNoHorizontalScrollbar,
                 kNoVerticalScrollbar);
}

TEST_F(WebViewTest, AutoResizeHeightOverflowAndFixedWidth) {
  gfx::Size min_auto_resize(90, 95);
  gfx::Size max_auto_resize(90, 100);
  std::string page_width = "60px";
  std::string page_height = "200px";
  int expected_width = 90;
  int expected_height = 100;
  TestAutoResize(min_auto_resize, max_auto_resize, page_width, page_height,
                 expected_width, expected_height, kNoHorizontalScrollbar,
                 kVisibleVerticalScrollbar);
}

TEST_F(WebViewTest, AutoResizeFixedHeightAndWidthOverflow) {
  gfx::Size min_auto_resize(90, 100);
  gfx::Size max_auto_resize(200, 100);
  std::string page_width = "300px";
  std::string page_height = "80px";
  int expected_width = 200;
  int expected_height = 100;
  TestAutoResize(min_auto_resize, max_auto_resize, page_width, page_height,
                 expected_width, expected_height, kVisibleHorizontalScrollbar,
                 kNoVerticalScrollbar);
}

// Next three tests disabled for https://bugs.webkit.org/show_bug.cgi?id=92318 .
// It seems we can run three AutoResize tests, then the next one breaks.
TEST_F(WebViewTest, AutoResizeInBetweenSizes) {
  gfx::Size min_auto_resize(90, 95);
  gfx::Size max_auto_resize(200, 300);
  std::string page_width = "100px";
  std::string page_height = "200px";
  int expected_width = 100;
  int expected_height = 200;
  TestAutoResize(min_auto_resize, max_auto_resize, page_width, page_height,
                 expected_width, expected_height, kNoHorizontalScrollbar,
                 kNoVerticalScrollbar);
}

TEST_F(WebViewTest, AutoResizeOverflowSizes) {
  gfx::Size min_auto_resize(90, 95);
  gfx::Size max_auto_resize(200, 300);
  std::string page_width = "300px";
  std::string page_height = "400px";
  int expected_width = 200;
  int expected_height = 300;
  TestAutoResize(min_auto_resize, max_auto_resize, page_width, page_height,
                 expected_width, expected_height, kVisibleHorizontalScrollbar,
                 kVisibleVerticalScrollbar);
}

TEST_F(WebViewTest, AutoResizeMaxSize) {
  gfx::Size min_auto_resize(90, 95);
  gfx::Size max_auto_resize(200, 300);
  std::string page_width = "200px";
  std::string page_height = "300px";
  int expected_width = 200;
  int expected_height = 300;
  TestAutoResize(min_auto_resize, max_auto_resize, page_width, page_height,
                 expected_width, expected_height, kNoHorizontalScrollbar,
                 kNoVerticalScrollbar);
}

TEST_F(WebViewTest, AutoResizeUsesScrollWidthForGridOverflow) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebViewImpl* web_view = web_view_helper_.Initialize(nullptr, &client);
  client.GetTestData().SetWebView(web_view);

  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      R"HTML(
        <!DOCTYPE html>
        <html>
        <head>
          <style type="text/css">
            .grid {
              display: grid;
              grid-template-columns: 1fr 1fr 1fr;
              grid-template-rows: 1fr 1fr;
            }
          </style>
        </head>
        <body>
          <div class="grid">
            <label for="value1">From: </label>
            <input id="value1" />
            <select id="unit1"></select>
            <label for="value2">To: </label>
            <input readonly id="value2" />
            <select id="unit2"></select>
          </div>
        </body>
        </html>
      )HTML",
      url_test_helpers::ToKURL("http://example.com/"));

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  LocalFrameView* frame_view = frame->GetFrame()->View();
  frame->GetFrame()->GetDocument()->UpdateStyleAndLayout(
      DocumentUpdateReason::kTest);

  web_view->EnableAutoResizeMode(gfx::Size(25, 25), gfx::Size(800, 600));
  frame->GetFrame()->GetDocument()->UpdateStyleAndLayout(
      DocumentUpdateReason::kTest);

  const int scroll_width =
      frame->GetFrame()->GetDocument()->documentElement()->scrollWidth();
  EXPECT_GE(client.GetTestData().Width(), scroll_width);

  frame_view->SetNeedsLayout();
  UpdateAllLifecyclePhases();
  const int measured_scroll_width =
      frame->GetFrame()->GetDocument()->documentElement()->scrollWidth();
  EXPECT_GE(client.GetTestData().Width(), measured_scroll_width);

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeShrinkPreservesHorizontalOverflow) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body { margin: 0; position: relative; width: 400px; }
          div { position: absolute; width: 300px; height: 1px; }
        </style>
        <div></div>
      )HTML",
      client);
  EXPECT_EQ(400, client.GetTestData().Width());

  frame->ExecuteScript(WebScriptSource("document.body.style.width = '200px';"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(300, client.GetTestData().Width());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeShrinksAfterContentWidthDecreases) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>body { width: 200px; }</style>
        <div>Current Width: <span id="current-width">200px</span></div>
        <button id="resize-button">Toggle Size</button>
        <script>
          document.getElementById('resize-button').addEventListener(
              'click', () => {
                const currentWidth =
                    document.getElementById('current-width');
                const newWidth = currentWidth.textContent === '200px'
                    ? '400px'
                    : '200px';
                document.body.style.width = newWidth;
                currentWidth.textContent = newWidth;
              });
        </script>
      )HTML",
      client);
  std::array<int, 3> widths;
  widths[0] = client.GetTestData().Width();

  frame->ExecuteScript(
      WebScriptSource("document.getElementById('resize-button').click();"));
  UpdateAllLifecyclePhases();
  widths[1] = client.GetTestData().Width();

  frame->ExecuteScript(
      WebScriptSource("document.getElementById('resize-button').click();"));
  UpdateAllLifecyclePhases();
  widths[2] = client.GetTestData().Width();

  EXPECT_EQ((std::array<int, 3>{216, 416, 216}), widths);

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeDoesNotResetWithoutLayout) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      "<!DOCTYPE html><style>body { margin: 0; width: 200px; }</style>",
      client);
  EXPECT_EQ(200, client.GetTestData().Width());
  const int resize_count = client.ResizeCount();

  frame->GetFrame()->GetDocument()->UpdateStyleAndLayout(
      DocumentUpdateReason::kTest);

  EXPECT_EQ(200, client.GetTestData().Width());
  EXPECT_EQ(resize_count, client.ResizeCount());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeDoesNotRemeasureScrollWidthWithoutLayout) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body { margin: 0; font-size: 12px; }
          table { border-spacing: 0; width: 100%; }
          td { vertical-align: top; }
          .bar {
            margin-left: 2px;
            padding: 2px;
            border: 2px solid;
            white-space: nowrap;
          }
          .item { display: inline-block; max-width: 24px; }
          .icon { margin: 1px 2px; width: 18px; height: 18px; }
          .badge {
            position: relative;
            left: -12px;
            width: 12px;
            height: 12px;
            vertical-align: bottom;
          }
        </style>
        <div id="bar"></div>
        <script>
          const item = '<div class=item><img class=icon></div>';
          bar.innerHTML =
              '<table><td class=bar>' + item.repeat(13) +
              '<td><td class=bar width=100%>' + item.repeat(6) +
              '<td><td class=bar>' + item.repeat(7) +
              '<div class=item><img class=icon><img class=badge></div>' +
              '</table>';
        </script>
      )HTML",
      client);

  const gfx::Size stable_size = frame->GetFrame()->View()->Size();
  const int resize_count = client.ResizeCount();
  for (int i = 0; i < 3; ++i) {
    UpdateAllLifecyclePhases();
    EXPECT_EQ(stable_size, frame->GetFrame()->View()->Size());
  }
  EXPECT_EQ(resize_count, client.ResizeCount());

  const unsigned layout_count =
      frame->GetFrame()->View()->LayoutCountForTesting();
  frame->ExecuteScript(WebScriptSource("bar.style.backgroundColor = 'red';"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(layout_count, frame->GetFrame()->View()->LayoutCountForTesting());
  EXPECT_EQ(stable_size, frame->GetFrame()->View()->Size());
  EXPECT_EQ(resize_count, client.ResizeCount());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeRemeasuresHeightAfterWidthChanges) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      "<!DOCTYPE html><style>"
      "body { margin: 0; width: 400px; height: 50vw; }"
      "</style>",
      client);
  EXPECT_EQ(gfx::Size(400, 200), frame->GetFrame()->View()->Size());

  frame->ExecuteScript(WebScriptSource("document.body.style.width = '200px';"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(gfx::Size(200, 100), frame->GetFrame()->View()->Size());

  const int resize_count = client.ResizeCount();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(gfx::Size(200, 100), frame->GetFrame()->View()->Size());
  EXPECT_EQ(resize_count, client.ResizeCount());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeRemeasuresAfterTransformChanges) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body { margin: 0; width: 200px; height: 100px; }
          #child { width: 100px; height: 50px; transform: translate(0px); }
        </style>
        <div id="child"></div>
      )HTML",
      client);
  auto* frame_view = frame->GetFrame()->View();
  EXPECT_EQ(gfx::Size(200, 100), frame_view->Size());

  for (bool update_style_separately : {false, true}) {
    for (bool expand : {true, false}) {
      frame->ExecuteScript(WebScriptSource(WebString::FromUtf8(
          expand ? "document.getElementById('child').style.transform = "
                   "'translate(300px, 200px)';"
                 : "document.getElementById('child').style.transform = "
                   "'translate(0px)';")));
      if (update_style_separately) {
        // Overflow can be recalculated in a separate style update, without
        // layout.
        const unsigned layout_count = frame_view->LayoutCountForTesting();
        frame->GetFrame()->GetDocument()->UpdateStyleAndLayoutTree();
        EXPECT_EQ(layout_count, frame_view->LayoutCountForTesting());
      }
      UpdateAllLifecyclePhases();
      const gfx::Size expected_size =
          expand ? gfx::Size(400, 250) : gfx::Size(200, 100);
      EXPECT_EQ(expected_size, frame_view->Size());
      const int resize_count = client.ResizeCount();
      UpdateAllLifecyclePhases();
      EXPECT_EQ(expected_size, frame_view->Size());
      EXPECT_EQ(resize_count, client.ResizeCount());
    }
  }

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeReportsOnlyStableSize) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body {
            box-sizing: border-box;
            width: 400px;
            height: 600px;
            margin: 0;
            padding: 12px;
          }
          #overlay {
            position: fixed;
            left: 12px;
            top: 130px;
            min-width: 160px;
            padding: 8px;
            opacity: 0;
            transform: translateY(-4px);
            pointer-events: none;
          }
          #overlay.open {
            opacity: 1;
            transform: translateY(0);
            pointer-events: auto;
          }
          #log { margin-top: 120px; white-space: pre-wrap; }
        </style>
        <div id="overlay"></div>
        <div id="log"></div>
        <script>
          window.resizeCount = 0;
          window.visualViewportResizeCount = 0;
          window.resizeEventOrder = [];
          window.echoResizeEvents = false;
          window.addEventListener('resize', () => {
            ++resizeCount;
            resizeEventOrder.push('window');
            document.documentElement.dataset.resizeCount = resizeCount;
            document.documentElement.dataset.resizeEventOrder =
                resizeEventOrder.join(',');
            document.documentElement.dataset.lastResizeSize =
                `${innerWidth}x${innerHeight}`;
            if (echoResizeEvents) {
              log.textContent += `resize ${resizeCount}\n`;
            }
          });
          visualViewport.addEventListener('resize', () => {
            resizeEventOrder.push('visualViewport');
            document.documentElement.dataset.visualViewportResizeCount =
                ++visualViewportResizeCount;
            document.documentElement.dataset.resizeEventOrder =
                resizeEventOrder.join(',');
          });
        </script>
      )HTML",
      client);
  Document* document = frame->GetFrame()->GetDocument();
  Element* document_element = document->documentElement();
  ASSERT_EQ(400, client.GetTestData().Width());
  ASSERT_EQ(600, client.GetTestData().Height());

  document->GetPage()->Animator().ServiceScriptedAnimations(
      base::TimeTicks::Now());

  EXPECT_EQ(1, client.ResizeCount());
  EXPECT_EQ("1",
            document_element->getAttribute(AtomicString("data-resize-count")));
  EXPECT_EQ("1", document_element->getAttribute(
                     AtomicString("data-visual-viewport-resize-count")));
  EXPECT_EQ(
      "window,visualViewport",
      document_element->getAttribute(AtomicString("data-resize-event-order")));
  EXPECT_EQ("400x600", document_element->getAttribute(
                           AtomicString("data-last-resize-size")));

  frame->ExecuteScript(WebScriptSource(
      "resizeCount = 0; visualViewportResizeCount = 0; resizeEventOrder = []; "
      "document.documentElement.dataset.resizeCount = 0; "
      "document.documentElement.dataset.visualViewportResizeCount = 0; "
      "document.documentElement.dataset.resizeEventOrder = '';"));
  const int resize_count = client.ResizeCount();
  frame->ExecuteScript(WebScriptSource(
      "overlay.replaceChildren(...['Option A', 'Option B', 'Option C'].map("
      "    label => Object.assign(document.createElement('div'), "
      "                           {textContent: label}))); "
      "overlay.classList.add('open');"));
  UpdateAllLifecyclePhases();
  document->GetPage()->Animator().ServiceScriptedAnimations(
      base::TimeTicks::Now());

  EXPECT_EQ(400, client.GetTestData().Width());
  EXPECT_EQ(600, client.GetTestData().Height());
  EXPECT_EQ(resize_count, client.ResizeCount());
  EXPECT_EQ("0",
            document_element->getAttribute(AtomicString("data-resize-count")));
  EXPECT_EQ("0", document_element->getAttribute(
                     AtomicString("data-visual-viewport-resize-count")));
  EXPECT_EQ("", document_element->getAttribute(
                    AtomicString("data-resize-event-order")));

  // A stable size change is reported once, even when its handler modifies the
  // DOM.
  frame->ExecuteScript(WebScriptSource(
      "echoResizeEvents = true; document.body.style.width = '300px';"));
  UpdateAllLifecyclePhases();
  document->GetPage()->Animator().ServiceScriptedAnimations(
      base::TimeTicks::Now());

  EXPECT_EQ(300, client.GetTestData().Width());
  EXPECT_EQ(600, client.GetTestData().Height());
  EXPECT_EQ(resize_count + 1, client.ResizeCount());
  EXPECT_EQ("1",
            document_element->getAttribute(AtomicString("data-resize-count")));
  EXPECT_EQ("1", document_element->getAttribute(
                     AtomicString("data-visual-viewport-resize-count")));
  EXPECT_EQ(
      "window,visualViewport",
      document_element->getAttribute(AtomicString("data-resize-event-order")));
  EXPECT_EQ("300x600", document_element->getAttribute(
                           AtomicString("data-last-resize-size")));

  for (int i = 0; i < 3; ++i) {
    UpdateAllLifecyclePhases();
    document->GetPage()->Animator().ServiceScriptedAnimations(
        base::TimeTicks::Now());
  }
  EXPECT_EQ(resize_count + 1, client.ResizeCount());
  EXPECT_EQ("1",
            document_element->getAttribute(AtomicString("data-resize-count")));
  EXPECT_EQ("1", document_element->getAttribute(
                     AtomicString("data-visual-viewport-resize-count")));
  EXPECT_EQ(
      "window,visualViewport",
      document_element->getAttribute(AtomicString("data-resize-event-order")));

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizePreservesHeightDuringWidthRemeasurement) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body { margin: 8px; }
          main { width: 300px; height: 650px; overflow-y: hidden; }
        </style>
        <main></main>
      )HTML",
      client);
  ASSERT_EQ(600, client.GetTestData().Height());

  frame->ExecuteScript(WebScriptSource(
      "document.querySelector('main').style.height = '100vh';"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(600, client.GetTestData().Height());

  frame->GetFrame()->View()->SetNeedsLayout();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(600, client.GetTestData().Height());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizePreservesTransitionAcrossRemeasurement) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body { margin: 0; width: 400px; }
          #container { container-type: inline-size; width: 10px; }
          @container (min-width: 1px) {
            #container-dependent { color: green; }
          }
          #target { opacity: 0; transition: opacity 100s linear; }
          @media (max-width: 100px) { #target { color: red; } }
        </style>
        <div id="target">content</div>
        <div id="container"><div id="container-dependent"></div></div>
        <select id="select"><option>option</option></select>
      )HTML",
      client);
  ASSERT_EQ(400, client.GetTestData().Width());
  Document& document = *frame->GetFrame()->GetDocument();
  Element* target = document.getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  auto* select =
      To<HTMLSelectElement>(document.getElementById(AtomicString("select")));
  ASSERT_TRUE(select);
  ASSERT_TRUE(select->UsesMenuList());
  ASSERT_TRUE(document.GetStyleEngine().StyleAffectedByLayout());
  ASSERT_TRUE(document.GetStyleEngine().MayHaveViewportDependentMediaQueries());
  ASSERT_TRUE(target->getAnimations().empty());

  frame->ExecuteScript(WebScriptSource(
      "document.body.style.width = '200px';"
      "document.getElementById('target').style.opacity = '1';"));
  // The size container query marks document style as layout-dependent, causing
  // MenuListSelectType's style update to upgrade to layout. Autosize then
  // recalculates #target before its pending transition update is applied.
  select->DispatchEvent(*Event::Create(event_type_names::kChange));

  EXPECT_EQ(200, client.GetTestData().Width());
  EXPECT_EQ(1u, target->getAnimations().size());

  UpdateAllLifecyclePhases();
  EXPECT_EQ(200, client.GetTestData().Width());
  EXPECT_EQ(1u, target->getAnimations().size());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizePreservesDocumentScrollOffsetAfterFormChanges) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body { margin: 0; width: 400px; }
          #spacer { height: 400px; }
          #tail { height: 500px; }
          @media (max-width: 100px) { #tail { display: none; } }
        </style>
        <div id="spacer"></div>
        <input id="input">
        <div id="layout-trigger"></div>
        <div id="tail"></div>
        <script>
          const input = document.getElementById('input');
          const layoutTrigger = document.getElementById('layout-trigger');
          input.addEventListener('input', () => {
            layoutTrigger.style.width = input.value.length + 'px';
          });
          input.addEventListener('blur', () => {
            layoutTrigger.style.height = '1px';
          });
        </script>
      )HTML",
      client);
  Document* document = frame->GetFrame()->GetDocument();

  ASSERT_GE(document->scrollingElement()->scrollHeight() -
                document->scrollingElement()->clientHeight(),
            250);
  frame->ExecuteScript(WebScriptSource("scrollTo(0, 250); input.focus();"));
  UpdateAllLifecyclePhases();
  ASSERT_EQ(250, document->scrollingElement()->scrollTop());

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  frame->FrameWidget()->GetActiveWebInputMethodController()->CommitText(
      "x", empty_ime_text_spans, WebRange(), 0);
  UpdateAllLifecyclePhases();
  ASSERT_GE(document->scrollingElement()->scrollHeight() -
                document->scrollingElement()->clientHeight(),
            250);
  EXPECT_EQ(250, document->scrollingElement()->scrollTop());

  frame->ExecuteScript(WebScriptSource("scrollTo(0, 250); input.blur();"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(250, document->scrollingElement()->scrollTop());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizePreservesScrollOffsetAfterFormChanges) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body { margin: 0; width: 400px; }
          #scroller { height: 300px; overflow: auto; }
          #spacer, #tail { height: 300px; }
          @media (max-width: 100px) { #scroller { height: auto; } }
        </style>
        <div id="scroller">
          <div id="spacer"></div>
          <input id="input">
          <button id="button">Change setting</button>
          <div id="layout-trigger"></div>
          <div id="tail"></div>
        </div>
        <script>
          const scroller = document.getElementById('scroller');
          const input = document.getElementById('input');
          const layoutTrigger = document.getElementById('layout-trigger');
          const button = document.getElementById('button');
          const tail = document.getElementById('tail');
          input.addEventListener('input', () => {
            layoutTrigger.style.width = input.value.length + 'px';
          });
          input.addEventListener('blur', () => {
            layoutTrigger.style.height = '1px';
          });
          button.addEventListener('click', () => {
            layoutTrigger.style.marginTop = '1px';
          });
        </script>
      )HTML",
      client);
  Element* scroller = frame->GetFrame()->GetDocument()->getElementById(
      AtomicString("scroller"));
  ASSERT_TRUE(scroller);

  frame->ExecuteScript(
      WebScriptSource("scroller.scrollTop = 250; input.focus();"));
  UpdateAllLifecyclePhases();
  ASSERT_EQ(250, scroller->scrollTop());

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  frame->FrameWidget()->GetActiveWebInputMethodController()->CommitText(
      "x", empty_ime_text_spans, WebRange(), 0);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(250, scroller->scrollTop());

  frame->ExecuteScript(
      WebScriptSource("scroller.scrollTop = 250; button.click();"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(250, scroller->scrollTop());

  frame->ExecuteScript(
      WebScriptSource("scroller.scrollTop = 250; input.blur();"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(250, scroller->scrollTop());

  frame->ExecuteScript(WebScriptSource(
      "scroller.scrollTop = 250; layoutTrigger.style.display = 'none';"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(250, scroller->scrollTop());

  // A genuinely smaller final scroll range must still clamp the offset.
  frame->ExecuteScript(WebScriptSource(
      "scroller.scrollTop = 250; tail.style.display = 'none';"));
  UpdateAllLifecyclePhases();
  EXPECT_LT(scroller->scrollTop(), 250);
  EXPECT_EQ(scroller->scrollHeight() - scroller->clientHeight(),
            scroller->scrollTop());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeShrinksFromMaximumWidth) {
  ScopedAutoSizeUsesScrollWidthForOverflowForTest scoped_feature(true);
  AutoResizeWebViewClient client;
  WebLocalFrameImpl* frame = InitializeAutoResizeWebView(
      "<!DOCTYPE html><style>body { margin: 0; width: 1000px; }</style>"
      "<div>content</div>",
      client);
  EXPECT_EQ(800, client.GetTestData().Width());

  frame->ExecuteScript(WebScriptSource("document.body.style.width = '200px';"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(200, client.GetTestData().Width());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeWithMinimumPageScale) {
  AutoResizeWebViewClient client;
  WebViewImpl* web_view = web_view_helper_.Initialize(nullptr, &client);
  client.GetTestData().SetWebView(web_view);
  web_view->SetDefaultPageScaleLimits(0.25f, 5.0f);
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<!DOCTYPE html><style>body { margin: 0; width: 400px; height: 300px; "
      "}</style><div>content</div>",
      url_test_helpers::ToKURL("http://example.com/"));
  UpdateAllLifecyclePhases();
  web_view->EnableAutoResizeMode(gfx::Size(25, 25), gfx::Size(800, 600));
  UpdateAllLifecyclePhases();

  // In auto-resize mode, MainFrameSize should match the auto-sized content
  // bounds (400x300), rather than being scaled by 1 / MinimumPageScaleFactor
  // (which would be 1600x1200).
  EXPECT_EQ(gfx::Size(400, 300), web_view->MainFrameSize());
  EXPECT_EQ(400, client.GetTestData().Width());
  EXPECT_EQ(300, client.GetTestData().Height());
  EXPECT_FALSE(web_view->MainFrameImpl()->GetFrame()->View()->NeedsLayout());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AutoResizeWithViewportMetaDoesNotZoomOut) {
  AutoResizeWebViewClient client;
  WebViewImpl* web_view = web_view_helper_.Initialize(nullptr, &client);
  client.GetTestData().SetWebView(web_view);
  web_view->GetSettings()->SetViewportEnabled(true);
  web_view->GetSettings()->SetViewportMetaEnabled(true);
  web_view->SetDefaultPageScaleLimits(0.25f, 5.0f);
  web_view->EnableAutoResizeMode(gfx::Size(25, 25), gfx::Size(800, 600));
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<!DOCTYPE html><meta name='viewport' content='width=device-width'>"
      "<style>body { margin: 0; width: 450px; height: 500px; }</style>"
      "<div>content</div>",
      url_test_helpers::ToKURL("http://example.com/"));
  UpdateAllLifecyclePhases();

  // In auto-resize mode, a page with <meta name="viewport"
  // content="width=device-width"> (initial-scale undefined) should default to
  // scale 1.0f rather than the minimum scale (0.25f).
  EXPECT_EQ(1.0f, web_view->PageScaleFactor());
  EXPECT_EQ(450, client.GetTestData().Width());
  EXPECT_EQ(500, client.GetTestData().Height());

  // Re-applying SetIgnoreViewportTagScaleLimits (as ApplyWebPreferences does
  // on Android) should not clobber the auto-resize minimum scale constraint.
  web_view->SetIgnoreViewportTagScaleLimits(false);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1.0f, web_view->MinimumPageScaleFactor());
  EXPECT_EQ(1.0f, web_view->PageScaleFactor());
  EXPECT_EQ(gfx::Size(450, 500), web_view->MainFrameSize());

  web_view->SetIgnoreViewportTagScaleLimits(true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1.0f, web_view->MinimumPageScaleFactor());
  EXPECT_EQ(1.0f, web_view->PageScaleFactor());
  EXPECT_EQ(gfx::Size(450, 500), web_view->MainFrameSize());

  web_view_helper_.Reset();
}

void WebViewTest::TestTextInputType(WebTextInputType expected_type,
                                    const std::string& html_file) {
  RegisterMockedHttpURLLoad(html_file);
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + html_file);
  WebInputMethodController* controller =
      web_view->MainFrameImpl()->GetInputMethodController();
  EXPECT_EQ(kWebTextInputTypeNone, controller->TextInputType());
  EXPECT_EQ(kWebTextInputTypeNone, controller->TextInputInfo().type);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  EXPECT_EQ(expected_type, controller->TextInputType());
  EXPECT_EQ(expected_type, controller->TextInputInfo().type);
  web_view->FocusedElement()->blur();
  EXPECT_EQ(kWebTextInputTypeNone, controller->TextInputType());
  EXPECT_EQ(kWebTextInputTypeNone, controller->TextInputInfo().type);
}

TEST_F(WebViewTest, TextInputType) {
  TestTextInputType(kWebTextInputTypeText, "input_field_default.html");
  TestTextInputType(kWebTextInputTypePassword, "input_field_password.html");
  TestTextInputType(kWebTextInputTypeEmail, "input_field_email.html");
  TestTextInputType(kWebTextInputTypeSearch, "input_field_search.html");
  TestTextInputType(kWebTextInputTypeNumber, "input_field_number.html");
  TestTextInputType(kWebTextInputTypeTelephone, "input_field_tel.html");
  TestTextInputType(kWebTextInputTypeURL, "input_field_url.html");
}

TEST_F(WebViewTest, TextInputInfoUpdateStyleAndLayout) {
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl = web_view_helper.Initialize();

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  // Here, we need to construct a document that has a special property:
  // Adding id="foo" to the <path> element will trigger creation of an SVG
  // instance tree for the use <use> element.
  // This is significant, because SVG instance trees are actually created lazily
  // during Document::updateStyleAndLayout code, thus incrementing the DOM tree
  // version and freaking out the EphemeralRange (invalidating it).
  frame_test_helpers::LoadHTMLString(
      web_view_impl->MainFrameImpl(),
      "<svg height='100%' version='1.1' viewBox='0 0 14 14' width='100%'>"
      "<use xmlns:xlink='http://www.w3.org/1999/xlink' xlink:href='#foo'></use>"
      "<path d='M 100 100 L 300 100 L 200 300 z' fill='#000'></path>"
      "</svg>"
      "<input>",
      base_url);
  web_view_impl->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  // Add id="foo" to <path>, thus triggering the condition described above.
  Document* document =
      web_view_impl->MainFrameImpl()->GetFrame()->GetDocument();
  document->body()
      ->QuerySelector(AtomicString("path"), ASSERT_NO_EXCEPTION)
      ->SetIdAttribute(AtomicString("foo"));

  // This should not DCHECK.
  EXPECT_EQ(kWebTextInputTypeText, web_view_impl->MainFrameImpl()
                                       ->GetInputMethodController()
                                       ->TextInputInfo()
                                       .type);
}

void WebViewTest::TestInputMode(WebTextInputMode expected_input_mode,
                                const std::string& html_file) {
  RegisterMockedHttpURLLoad(html_file);
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + html_file);
  web_view_impl->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  EXPECT_EQ(expected_input_mode, web_view_impl->MainFrameImpl()
                                     ->GetInputMethodController()
                                     ->TextInputInfo()
                                     .input_mode);
}

TEST_F(WebViewTest, InputMode) {
  TestInputMode(WebTextInputMode::kWebTextInputModeDefault,
                "input_mode_default.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeDefault,
                "input_mode_default_unknown.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeNone,
                "input_mode_type_none.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeText,
                "input_mode_type_text.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeTel,
                "input_mode_type_tel.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeUrl,
                "input_mode_type_url.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeEmail,
                "input_mode_type_email.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeNumeric,
                "input_mode_type_numeric.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeDecimal,
                "input_mode_type_decimal.html");
  TestInputMode(WebTextInputMode::kWebTextInputModeSearch,
                "input_mode_type_search.html");
}

void WebViewTest::TestInputAction(ui::TextInputAction expected_input_action,
                                  const std::string& html_file) {
  RegisterMockedHttpURLLoad(html_file);
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + html_file);
  web_view_impl->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  EXPECT_EQ(expected_input_action, web_view_impl->MainFrameImpl()
                                       ->GetInputMethodController()
                                       ->TextInputInfo()
                                       .action);
}

TEST_F(WebViewTest, TextInputAction) {
  TestInputAction(ui::TextInputAction::kDefault, "enter_key_hint_default.html");
  TestInputAction(ui::TextInputAction::kDefault,
                  "enter_key_hint_default_unknown.html");
  TestInputAction(ui::TextInputAction::kEnter, "enter_key_hint_enter.html");
  TestInputAction(ui::TextInputAction::kGo, "enter_key_hint_go.html");
  TestInputAction(ui::TextInputAction::kDone, "enter_key_hint_done.html");
  TestInputAction(ui::TextInputAction::kNext, "enter_key_hint_next.html");
  TestInputAction(ui::TextInputAction::kPrevious,
                  "enter_key_hint_previous.html");
  TestInputAction(ui::TextInputAction::kSearch, "enter_key_hint_search.html");
  TestInputAction(ui::TextInputAction::kSend, "enter_key_hint_send.html");
  TestInputAction(ui::TextInputAction::kNext, "enter_key_hint_mixed_case.html");
}

TEST_F(WebViewTest, TextInputInfoWithReplacedElements) {
  std::string url = RegisterMockedHttpURLLoad("div_with_image.html");
  url_test_helpers::RegisterMockedURLLoad(
      ToKURL("http://www.test.com/foo.png"),
      test::CoreTestDataPath("white-1x1.png"));
  WebViewImpl* web_view_impl = web_view_helper_.InitializeAndLoad(url);
  web_view_impl->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  WebTextInputInfo info = web_view_impl->MainFrameImpl()
                              ->GetInputMethodController()
                              ->TextInputInfo();

  EXPECT_EQ("foo\xef\xbf\xbc", info.value.Utf8());
}

TEST_F(WebViewTest, SetEditableSelectionOffsetsAndTextInputInfo) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  WebInputMethodController* active_input_method_controller =
      frame->GetInputMethodController();
  frame->SetEditableSelectionOffsets(5, 13);
  EXPECT_EQ("56789abc", frame->SelectionAsText());
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("0123456789abcdefghijklmnopqrstuvwxyz", info.value);
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(13, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  RegisterMockedHttpURLLoad("content_editable_populated.html");
  web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "content_editable_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  frame = web_view->MainFrameImpl();
  active_input_method_controller = frame->GetInputMethodController();
  frame->SetEditableSelectionOffsets(8, 19);
  EXPECT_EQ("89abcdefghi", frame->SelectionAsText());
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("0123456789abcdefghijklmnopqrstuvwxyz", info.value);
  EXPECT_EQ(8, info.selection_start);
  EXPECT_EQ(19, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);
}

// Regression test for crbug.com/663645
TEST_F(WebViewTest, FinishComposingTextDoesNotAssert) {
  RegisterMockedHttpURLLoad("input_field_default.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_default.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();

  // The test requires non-empty composition.
  std::string composition_text("hello");
  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      5, 5);

  // Do arbitrary change to make layout dirty.
  Document& document = *web_view->MainFrameImpl()->GetFrame()->GetDocument();
  Element* br = document.CreateRawElement(html_names::kBrTag);
  document.body()->AppendChild(br);

  // Should not hit assertion when calling
  // WebInputMethodController::finishComposingText with non-empty composition
  // and dirty layout.
  active_input_method_controller->FinishComposingText(
      WebInputMethodController::kKeepSelection);
}

TEST_F(WebViewTest, IMECompositionAndCommitUserActivation) {
  RegisterMockedHttpURLLoad("input_field_default.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_default.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  LocalFrame* frame = web_view->MainFrameImpl()->GetFrame();
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(frame));
  EXPECT_FALSE(frame->HasStickyUserActivation());

  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;

  // 1. Calling SetComposition with an empty string should NOT trigger user
  // activation.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(""), empty_ime_text_spans, WebRange(), 0, 0);
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(frame));
  EXPECT_FALSE(frame->HasStickyUserActivation());

  // 2. Calling SetComposition with a non-empty string SHOULD trigger user
  // activation.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8("hello"), empty_ime_text_spans, WebRange(), 5, 5);
  EXPECT_TRUE(LocalFrame::HasTransientUserActivation(frame));
  EXPECT_TRUE(frame->HasStickyUserActivation());

  // Consume transient activation for the next steps.
  LocalFrame::ConsumeTransientUserActivation(frame);
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(frame));

  // 3. Calling CommitText with an empty string should NOT trigger user
  // activation.
  active_input_method_controller->CommitText(
      WebString::FromUtf8(""), empty_ime_text_spans, WebRange(), 0);
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(frame));

  // 4. Calling CommitText with a non-empty string SHOULD trigger user
  // activation.
  active_input_method_controller->CommitText(
      WebString::FromUtf8("world"), empty_ime_text_spans, WebRange(), 0);
  EXPECT_TRUE(LocalFrame::HasTransientUserActivation(frame));
}

TEST_F(WebViewTest, ExplicitlyTargetedComposition) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<div id='input1' contenteditable>Input 1</div>"
      "<div id='input2' contenteditable>Input 2</div>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  Element* input1 = document->getElementById(AtomicString("input1"));
  Element* input2 = document->getElementById(AtomicString("input2"));

  ASSERT_TRUE(input1);
  ASSERT_TRUE(input2);

  input1->Focus();
  EXPECT_EQ(input1, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  Vector<ui::ImeTextSpan> empty_ime_text_spans;

  gfx::Range composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("hello", empty_ime_text_spans, gfx::Range(), 0, 0,
                         mojom::blink::ImeState::kNone,
                         DOMNodeIdType(input2->GetDomNodeId()),
                         composition_range);

  EXPECT_EQ(gfx::Range(0, 5), composition_range);
  EXPECT_EQ("helloInput 2", To<Element>(input2)->innerText().Utf8());
  EXPECT_EQ(input1, document->FocusedElement());
}

TEST_F(WebViewTest, ExplicitlyTargetedCompositionTextArea) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<textarea id='input1'>Input 1</textarea>"
                                     "<textarea id='input2'>Input 2</textarea>",
                                     base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  Element* input1 = document->getElementById(AtomicString("input1"));
  Element* input2 = document->getElementById(AtomicString("input2"));

  ASSERT_TRUE(input1);
  ASSERT_TRUE(input2);

  input1->Focus();
  EXPECT_EQ(input1, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  Vector<ui::ImeTextSpan> empty_ime_text_spans;

  gfx::Range composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("hello", empty_ime_text_spans, gfx::Range(), 0, 0,
                         mojom::blink::ImeState::kNone,
                         DOMNodeIdType(input2->GetDomNodeId()),
                         composition_range);

  EXPECT_EQ(gfx::Range(0, 5), composition_range);
  EXPECT_EQ("helloInput 2", To<HTMLTextAreaElement>(input2)->Value().Utf8());
  EXPECT_EQ(input1, document->FocusedElement());
}

TEST_F(WebViewTest, ExplicitlyTargetedCommitText) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<div id='input1' contenteditable>Input 1</div>"
      "<div id='input2' contenteditable>Input 2</div>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  Element* input1 = document->getElementById(AtomicString("input1"));
  Element* input2 = document->getElementById(AtomicString("input2"));

  ASSERT_TRUE(input1);
  ASSERT_TRUE(input2);

  input1->Focus();
  EXPECT_EQ(input1, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  Vector<ui::ImeTextSpan> empty_ime_text_spans;

  widget->CommitText("hello", empty_ime_text_spans, gfx::Range(), 0,
                     DOMNodeIdType(input2->GetDomNodeId()));

  EXPECT_EQ("helloInput 2", To<Element>(input2)->innerText().Utf8());
  EXPECT_EQ("Input 1", To<Element>(input1)->innerText().Utf8());
  EXPECT_EQ(input1, document->FocusedElement());
}

TEST_F(WebViewTest, ExplicitlyTargetedSetCompositionWithNoFocus) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<div id='input1' contenteditable>Input 1</div>"
      "<div id='input2' contenteditable>Input 2</div>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  Element* input1 = document->getElementById(AtomicString("input1"));
  Element* input2 = document->getElementById(AtomicString("input2"));

  ASSERT_TRUE(input1);
  ASSERT_TRUE(input2);

  document->ClearFocusedElement();
  EXPECT_EQ(nullptr, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  Vector<ui::ImeTextSpan> empty_ime_text_spans;

  gfx::Range composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("hello", empty_ime_text_spans, gfx::Range(), 0, 0,
                         mojom::blink::ImeState::kNone,
                         DOMNodeIdType(input2->GetDomNodeId()),
                         composition_range);

  EXPECT_EQ(gfx::Range(0, 5), composition_range);
  EXPECT_EQ("helloInput 2", To<Element>(input2)->innerText().Utf8());
  EXPECT_EQ(nullptr, document->FocusedElement());
}

TEST_F(WebViewTest, ExplicitlyTargetedCompositionReplacementRange) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<textarea id='input1'>Input 1</textarea>"
                                     "<textarea id='input2'>Input 2</textarea>",
                                     base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  Element* input1 = document->getElementById(AtomicString("input1"));
  Element* input2 = document->getElementById(AtomicString("input2"));

  ASSERT_TRUE(input1);
  ASSERT_TRUE(input2);

  // Focus input1 so that targeting input2 temporarily moves focus and then
  // restores focus to input1 (which commits the composition in input2 when
  // input2 blurs).
  input1->Focus();
  EXPECT_EQ(input1, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  WebInputMethodController* controller =
      widget->GetActiveWebInputMethodController();
  ASSERT_TRUE(controller);
  Vector<ui::ImeTextSpan> empty_ime_text_spans;
  DOMNodeIdType target_id(input2->GetDomNodeId());

  gfx::Range composition_range = gfx::Range::InvalidRange();
  widget->SetComposition(
      "hello", empty_ime_text_spans, gfx::Range::InvalidRange(), 5, 5,
      mojom::blink::ImeState::kNone, target_id, composition_range);
  EXPECT_TRUE(controller->CompositionRange().IsEmpty());
  EXPECT_EQ(gfx::Range(0, 5), composition_range);
  EXPECT_EQ("helloInput 2", To<HTMLTextAreaElement>(input2)->Value().Utf8());
  EXPECT_EQ(input1, document->FocusedElement());

  // Passing `composition_range` as `replacement_range` replaces the committed
  // text from the first composition rather than duplicating it.
  gfx::Range second_composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("hello world", empty_ime_text_spans, composition_range,
                         11, 11, mojom::blink::ImeState::kNone, target_id,
                         second_composition_range);
  EXPECT_TRUE(controller->CompositionRange().IsEmpty());
  EXPECT_EQ(gfx::Range(0, 11), second_composition_range);
  EXPECT_EQ("hello worldInput 2",
            To<HTMLTextAreaElement>(input2)->Value().Utf8());

  widget->CommitText("hi there!", empty_ime_text_spans,
                     second_composition_range, 0, target_id);
  EXPECT_TRUE(controller->CompositionRange().IsEmpty());
  EXPECT_EQ("hi there!Input 2",
            To<HTMLTextAreaElement>(input2)->Value().Utf8());
  EXPECT_EQ(input1, document->FocusedElement());
}

TEST_F(WebViewTest, ExplicitlyTargetedCompositionPunctuationFilteringInput) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<input type='text' id='input'>"
      "<script>"
      "  const input = document.getElementById('input');"
      "  input.addEventListener('input', () => {"
      "    input.value = input.value.replace(/\\p{P}/gu, '');"
      "  });"
      "</script>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  auto* input =
      To<HTMLInputElement>(document->getElementById(AtomicString("input")));
  ASSERT_TRUE(input);

  input->Focus();
  EXPECT_EQ(input, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  WebInputMethodController* controller =
      widget->GetActiveWebInputMethodController();
  ASSERT_TRUE(controller);
  Vector<ui::ImeTextSpan> empty_ime_text_spans;
  DOMNodeIdType target_id(input->GetDomNodeId());

  gfx::Range composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("1?", empty_ime_text_spans, gfx::Range::InvalidRange(),
                         2, 2, mojom::blink::ImeState::kNone, target_id,
                         composition_range);
  EXPECT_TRUE(controller->CompositionRange().IsEmpty());
  EXPECT_EQ(gfx::Range(0, 1), composition_range);
  EXPECT_EQ("1", input->Value().Utf8());

  gfx::Range second_composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("1?2!", empty_ime_text_spans, composition_range, 4, 4,
                         mojom::blink::ImeState::kNone, target_id,
                         second_composition_range);
  EXPECT_TRUE(controller->CompositionRange().IsEmpty());
  EXPECT_EQ(gfx::Range(0, 2), second_composition_range);
  EXPECT_EQ("12", input->Value().Utf8());

  widget->CommitText("1?2!3.4", empty_ime_text_spans, second_composition_range,
                     0, target_id);
  EXPECT_TRUE(controller->CompositionRange().IsEmpty());
  EXPECT_EQ("1234", input->Value().Utf8());
}

TEST_F(WebViewTest, ExplicitlyTargetedCompositionReplacesSelection) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<input type='text' id='input' value='Prefix ReplaceMe Suffix'>"
      "<script>"
      "  const input = document.getElementById('input');"
      "  input.addEventListener('input', () => {"
      "    input.value = input.value.replace(/\\p{P}/gu, '');"
      "  });"
      "</script>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  auto* input =
      To<HTMLInputElement>(document->getElementById(AtomicString("input")));
  ASSERT_TRUE(input);

  // Select "ReplaceMe" (offsets 7..16) so that starting a new composition
  // replaces a non-empty selection.
  input->Focus();
  input->SetSelectionRange(7, 16);

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  WebInputMethodController* controller =
      widget->GetActiveWebInputMethodController();
  ASSERT_TRUE(controller);
  Vector<ui::ImeTextSpan> empty_ime_text_spans;
  DOMNodeIdType target_id(input->GetDomNodeId());

  gfx::Range composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("1?", empty_ime_text_spans, gfx::Range::InvalidRange(),
                         2, 2, mojom::blink::ImeState::kNone, target_id,
                         composition_range);
  EXPECT_TRUE(controller->CompositionRange().IsEmpty());
  EXPECT_EQ(gfx::Range(7, 8), composition_range);
  EXPECT_EQ("Prefix 1 Suffix", input->Value().Utf8());

  widget->CommitText("123", empty_ime_text_spans, composition_range, 0,
                     target_id);
  EXPECT_EQ("Prefix 123 Suffix", input->Value().Utf8());
}

TEST_F(WebViewTest, ExplicitlyTargetedCompositionPageChangesFocus) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<input type='text' id='input1' value='Prefix '>"
      "<input type='text' id='input2'>"
      "<script>"
      "  const input1 = document.getElementById('input1');"
      "  const input2 = document.getElementById('input2');"
      "  input1.addEventListener('input', () => {"
      "    input2.focus();"
      "  }, { once: true });"
      "</script>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  auto* input1 =
      To<HTMLInputElement>(document->getElementById(AtomicString("input1")));
  auto* input2 =
      To<HTMLInputElement>(document->getElementById(AtomicString("input2")));
  ASSERT_TRUE(input1);
  ASSERT_TRUE(input2);

  input1->Focus();
  input1->SetSelectionRange(7, 7);
  EXPECT_EQ(input1, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  WebInputMethodController* controller =
      widget->GetActiveWebInputMethodController();
  ASSERT_TRUE(controller);
  Vector<ui::ImeTextSpan> empty_ime_text_spans;
  DOMNodeIdType target_id(input1->GetDomNodeId());

  gfx::Range composition_range = gfx::Range::InvalidRange();
  widget->SetComposition(
      "hello", empty_ime_text_spans, gfx::Range::InvalidRange(), 5, 5,
      mojom::blink::ImeState::kNone, target_id, composition_range);
  EXPECT_EQ(input2, document->FocusedElement());
  EXPECT_TRUE(controller->CompositionRange().IsEmpty());
  EXPECT_EQ(gfx::Range(7, 12), composition_range);
  EXPECT_EQ("Prefix hello", input1->Value().Utf8());

  widget->CommitText("hi there", empty_ime_text_spans, composition_range, 0,
                     target_id);
  EXPECT_EQ(input2, document->FocusedElement());
  EXPECT_EQ("Prefix hi there", input1->Value().Utf8());
  EXPECT_EQ("", input2->Value().Utf8());
}

TEST_F(WebViewTest, ExplicitlyTargetedCompositionNonEditable) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<input type='text' id='input' value='Prefix ' readonly>", base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  auto* input =
      To<HTMLInputElement>(document->getElementById(AtomicString("input")));
  ASSERT_TRUE(input);

  input->Focus();
  input->SetSelectionRange(7, 7);

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  Vector<ui::ImeTextSpan> empty_ime_text_spans;
  DOMNodeIdType target_id(input->GetDomNodeId());

  gfx::Range composition_range = gfx::Range::InvalidRange();
  EXPECT_FALSE(widget->SetComposition(
      "hello", empty_ime_text_spans, gfx::Range::InvalidRange(), 5, 5,
      mojom::blink::ImeState::kNone, target_id, composition_range));
  EXPECT_FALSE(composition_range.IsValid());
  EXPECT_EQ("Prefix ", input->Value().Utf8());

  EXPECT_FALSE(widget->SetComposition(
      "hello", empty_ime_text_spans, gfx::Range(0, 6), 5, 5,
      mojom::blink::ImeState::kNone, target_id, composition_range));
  EXPECT_FALSE(composition_range.IsValid());
  EXPECT_EQ("Prefix ", input->Value().Utf8());
}

TEST_F(WebViewTest,
       ExplicitlyTargetedCompositionPageChangesFocusBeforeInsertion) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<input type='text' id='input1' value='Prefix Suffix'>"
      "<input type='text' id='input2'>"
      "<script>"
      "  const input1 = document.getElementById('input1');"
      "  const input2 = document.getElementById('input2');"
      "  input1.addEventListener('beforeinput', () => {"
      "    input2.focus();"
      "  }, { once: true });"
      "</script>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  auto* input1 =
      To<HTMLInputElement>(document->getElementById(AtomicString("input1")));
  auto* input2 =
      To<HTMLInputElement>(document->getElementById(AtomicString("input2")));
  ASSERT_TRUE(input1);
  ASSERT_TRUE(input2);

  input1->Focus();
  input1->SetSelectionRange(7, 7);
  EXPECT_EQ(input1, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();
  Vector<ui::ImeTextSpan> empty_ime_text_spans;
  DOMNodeIdType target_id(input1->GetDomNodeId());

  gfx::Range composition_range = gfx::Range::InvalidRange();
  widget->SetComposition(
      "hello", empty_ime_text_spans, gfx::Range::InvalidRange(), 5, 5,
      mojom::blink::ImeState::kNone, target_id, composition_range);
  EXPECT_EQ(input2, document->FocusedElement());
  EXPECT_FALSE(composition_range.IsValid());
  EXPECT_EQ("Prefix Suffix", input1->Value().Utf8());
  EXPECT_EQ("hello", input2->Value().Utf8());

  widget->CommitText("hi there ", empty_ime_text_spans, composition_range, 0,
                     target_id);
  EXPECT_EQ(input2, document->FocusedElement());
  EXPECT_EQ("Prefix hi there Suffix", input1->Value().Utf8());
}

TEST_F(WebViewTest, ExplicitlyTargetedCommitTextReplacementMovesCaret) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<input type='text' id='input' value='Hello world'>"
      "<div id='editable' contenteditable>Hello world</div>"
      "<script>"
      "  const input = document.getElementById('input');"
      "  input.addEventListener('input', () => {"
      "    if (/\\p{P}/u.test(input.value)) {"
      "      input.value = input.value.replace(/\\p{P}/gu, '');"
      "    }"
      "  });"
      "  const editable = document.getElementById('editable');"
      "  editable.addEventListener('input', () => {"
      "    if (/\\p{P}/u.test(editable.textContent)) {"
      "      editable.textContent ="
      "          editable.textContent.replace(/\\p{P}/gu, '');"
      "    }"
      "  });"
      "</script>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  auto* input =
      To<HTMLInputElement>(document->getElementById(AtomicString("input")));
  Element* editable = document->getElementById(AtomicString("editable"));
  ASSERT_TRUE(input);
  ASSERT_TRUE(editable);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  WebFrameWidgetImpl* widget = frame->FrameWidgetImpl();
  WebInputMethodController* controller = frame->GetInputMethodController();
  ASSERT_TRUE(controller);
  Vector<ui::ImeTextSpan> empty_ime_text_spans;

  // 1. `<input>`: rewriting `input.value` during `SetComposition` moves the
  // selection to the end of the field; `CommitText` with `replacement_range`
  // should move the caret right after the committed text.
  input->Focus();
  input->SetSelectionRange(6, 6);
  DOMNodeIdType input_id(input->GetDomNodeId());

  gfx::Range input_composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("1?", empty_ime_text_spans, gfx::Range::InvalidRange(),
                         2, 2, mojom::blink::ImeState::kNone, input_id,
                         input_composition_range);
  EXPECT_EQ(gfx::Range(6, 7), input_composition_range);
  EXPECT_EQ("Hello 1world", input->Value().Utf8());
  EXPECT_EQ(12u, input->selectionStart());
  EXPECT_EQ(12u, input->selectionEnd());

  widget->CommitText("123 ", empty_ime_text_spans, input_composition_range, 0,
                     input_id);
  EXPECT_EQ("Hello 123 world", input->Value().Utf8());
  EXPECT_EQ(10u, input->selectionStart());
  EXPECT_EQ(10u, input->selectionEnd());

  // 2. `contenteditable`: rewriting `textContent` during `SetComposition`
  // collapses the selection to (0, 0); `CommitText` with `replacement_range`
  // should move the caret right after the committed text.
  editable->Focus();
  frame->SetEditableSelectionOffsets(6, 6);
  DOMNodeIdType editable_id(editable->GetDomNodeId());

  gfx::Range editable_composition_range = gfx::Range::InvalidRange();
  widget->SetComposition("1?", empty_ime_text_spans, gfx::Range::InvalidRange(),
                         2, 2, mojom::blink::ImeState::kNone, editable_id,
                         editable_composition_range);
  EXPECT_EQ(gfx::Range(6, 7), editable_composition_range);
  EXPECT_EQ("Hello 1world", editable->textContent().Utf8());
  EXPECT_EQ(0, controller->GetSelectionOffsets().StartOffset());
  EXPECT_EQ(0, controller->GetSelectionOffsets().EndOffset());

  widget->CommitText("123 ", empty_ime_text_spans, editable_composition_range,
                     0, editable_id);
  EXPECT_EQ("Hello 123 world", editable->textContent().Utf8());
  EXPECT_EQ(10, controller->GetSelectionOffsets().StartOffset());
  EXPECT_EQ(10, controller->GetSelectionOffsets().EndOffset());
}

TEST_F(WebViewTest, ExplicitlyTargetedPasteIntoNode) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<div id='input1' contenteditable>Input 1</div>"
      "<div id='input2' contenteditable>Input 2</div>",
      base_url);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  Element* input1 = document->getElementById(AtomicString("input1"));
  Element* input2 = document->getElementById(AtomicString("input2"));

  ASSERT_TRUE(input1);
  ASSERT_TRUE(input2);

  input1->Focus();
  EXPECT_EQ(input1, document->FocusedElement());

  WebFrameWidgetImpl* widget = web_view->MainFrameImpl()->FrameWidgetImpl();

  widget->PasteIntoNode("hello", DOMNodeIdType(input2->GetDomNodeId()));

  EXPECT_EQ("Input 2 hello", To<Element>(input2)->innerText().Utf8());
  EXPECT_EQ("Input 1", To<Element>(input1)->innerText().Utf8());
  EXPECT_EQ(input1, document->FocusedElement());
}

// Regression test for https://crbug.com/873999
TEST_F(WebViewTest, LongPressOutsideInputShouldNotSelectPlaceholderText) {
  RegisterMockedHttpURLLoad("input_placeholder.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "input_placeholder.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString input_id = WebString("input");

  // Focus in input.
  EXPECT_TRUE(
      SimulateGestureAtElementById(WebInputEvent::Type::kGestureTap, input_id));

  // Long press below input.
  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(100, 150));
  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
  EXPECT_TRUE(web_view->MainFrameImpl()->SelectionAsText().IsEmpty());
}

TEST_F(WebViewTest, FinishComposingTextCursorPositionChange) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  // Set up a composition that needs to be committed.
  std::string composition_text("hello");

  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();
  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      3, 3);

  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello", info.value.Utf8());
  EXPECT_EQ(3, info.selection_start);
  EXPECT_EQ(3, info.selection_end);
  EXPECT_EQ(0, info.composition_start);
  EXPECT_EQ(5, info.composition_end);

  active_input_method_controller->FinishComposingText(
      WebInputMethodController::kKeepSelection);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(3, info.selection_start);
  EXPECT_EQ(3, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      3, 3);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helhellolo", info.value.Utf8());
  EXPECT_EQ(6, info.selection_start);
  EXPECT_EQ(6, info.selection_end);
  EXPECT_EQ(3, info.composition_start);
  EXPECT_EQ(8, info.composition_end);

  active_input_method_controller->FinishComposingText(
      WebInputMethodController::kDoNotKeepSelection);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(8, info.selection_start);
  EXPECT_EQ(8, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);
}

TEST_F(WebViewTest, SetCompositionForNewCaretPositions) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;

  active_input_method_controller->CommitText("hello", empty_ime_text_spans,
                                             WebRange(), 0);
  active_input_method_controller->CommitText("world", empty_ime_text_spans,
                                             WebRange(), -5);
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();

  EXPECT_EQ("helloworld", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  // Set up a composition that needs to be committed.
  std::string composition_text("ABC");

  // Caret is on the left of composing text.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      0, 0);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloABCworld", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  EXPECT_EQ(5, info.composition_start);
  EXPECT_EQ(8, info.composition_end);

  // Caret is on the right of composing text.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      3, 3);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloABCworld", info.value.Utf8());
  EXPECT_EQ(8, info.selection_start);
  EXPECT_EQ(8, info.selection_end);
  EXPECT_EQ(5, info.composition_start);
  EXPECT_EQ(8, info.composition_end);

  // Caret is between composing text and left boundary.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      -2, -2);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloABCworld", info.value.Utf8());
  EXPECT_EQ(3, info.selection_start);
  EXPECT_EQ(3, info.selection_end);
  EXPECT_EQ(5, info.composition_start);
  EXPECT_EQ(8, info.composition_end);

  // Caret is between composing text and right boundary.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      5, 5);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloABCworld", info.value.Utf8());
  EXPECT_EQ(10, info.selection_start);
  EXPECT_EQ(10, info.selection_end);
  EXPECT_EQ(5, info.composition_start);
  EXPECT_EQ(8, info.composition_end);

  // Caret is on the left boundary.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      -5, -5);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloABCworld", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);
  EXPECT_EQ(5, info.composition_start);
  EXPECT_EQ(8, info.composition_end);

  // Caret is on the right boundary.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      8, 8);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloABCworld", info.value.Utf8());
  EXPECT_EQ(13, info.selection_start);
  EXPECT_EQ(13, info.selection_end);
  EXPECT_EQ(5, info.composition_start);
  EXPECT_EQ(8, info.composition_end);

  // Caret exceeds the left boundary.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      -100, -100);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloABCworld", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);
  EXPECT_EQ(5, info.composition_start);
  EXPECT_EQ(8, info.composition_end);

  // Caret exceeds the right boundary.
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      100, 100);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloABCworld", info.value.Utf8());
  EXPECT_EQ(13, info.selection_start);
  EXPECT_EQ(13, info.selection_end);
  EXPECT_EQ(5, info.composition_start);
  EXPECT_EQ(8, info.composition_end);
}

TEST_F(WebViewTest, SetCompositionWithEmptyText) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;

  active_input_method_controller->CommitText("hello", empty_ime_text_spans,
                                             WebRange(), 0);
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();

  EXPECT_EQ("hello", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  active_input_method_controller->SetComposition(
      WebString(""), empty_ime_text_spans, WebRange(), 0, 0);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  active_input_method_controller->SetComposition(
      WebString(""), empty_ime_text_spans, WebRange(), -2, -2);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello", info.value.Utf8());
  EXPECT_EQ(3, info.selection_start);
  EXPECT_EQ(3, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);
}

TEST_F(WebViewTest, CommitTextForNewCaretPositions) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;

  // Caret is on the left of composing text.
  active_input_method_controller->CommitText("ab", empty_ime_text_spans,
                                             WebRange(), -2);
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("ab", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  // Caret is on the right of composing text.
  active_input_method_controller->CommitText("c", empty_ime_text_spans,
                                             WebRange(), 1);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("cab", info.value.Utf8());
  EXPECT_EQ(2, info.selection_start);
  EXPECT_EQ(2, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  // Caret is on the left boundary.
  active_input_method_controller->CommitText("def", empty_ime_text_spans,
                                             WebRange(), -5);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("cadefb", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  // Caret is on the right boundary.
  active_input_method_controller->CommitText("g", empty_ime_text_spans,
                                             WebRange(), 6);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("gcadefb", info.value.Utf8());
  EXPECT_EQ(7, info.selection_start);
  EXPECT_EQ(7, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  // Caret exceeds the left boundary.
  active_input_method_controller->CommitText("hi", empty_ime_text_spans,
                                             WebRange(), -100);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("gcadefbhi", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  // Caret exceeds the right boundary.
  active_input_method_controller->CommitText("jk", empty_ime_text_spans,
                                             WebRange(), 100);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("jkgcadefbhi", info.value.Utf8());
  EXPECT_EQ(11, info.selection_start);
  EXPECT_EQ(11, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);
}

TEST_F(WebViewTest, CommitTextWhileComposing) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  active_input_method_controller->SetComposition(
      WebString("abc"), empty_ime_text_spans, WebRange(), 0, 0);
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("abc", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);
  EXPECT_EQ(0, info.composition_start);
  EXPECT_EQ(3, info.composition_end);

  // Deletes ongoing composition, inserts the specified text and moves the
  // caret.
  active_input_method_controller->CommitText("hello", empty_ime_text_spans,
                                             WebRange(), -2);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello", info.value.Utf8());
  EXPECT_EQ(3, info.selection_start);
  EXPECT_EQ(3, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  active_input_method_controller->SetComposition(
      WebString("abc"), empty_ime_text_spans, WebRange(), 0, 0);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helabclo", info.value.Utf8());
  EXPECT_EQ(3, info.selection_start);
  EXPECT_EQ(3, info.selection_end);
  EXPECT_EQ(3, info.composition_start);
  EXPECT_EQ(6, info.composition_end);

  // Deletes ongoing composition and moves the caret.
  active_input_method_controller->CommitText("", empty_ime_text_spans,
                                             WebRange(), 2);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  // Inserts the specified text and moves the caret.
  active_input_method_controller->CommitText("world", empty_ime_text_spans,
                                             WebRange(), -5);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloworld", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  // Only moves the caret.
  active_input_method_controller->CommitText("", empty_ime_text_spans,
                                             WebRange(), 5);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("helloworld", info.value.Utf8());
  EXPECT_EQ(10, info.selection_start);
  EXPECT_EQ(10, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);
}

TEST_F(WebViewTest, FinishCompositionDoesNotRevealSelection) {
  RegisterMockedHttpURLLoad("form_with_input.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "form_with_input.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  EXPECT_EQ(gfx::PointF(), web_view->MainFrameImpl()->GetScrollOffset());

  // Set up a composition from existing text that needs to be committed.
  Vector<ImeTextSpan> empty_ime_text_spans;
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->GetFrame()->GetInputMethodController().SetCompositionFromExistingText(
      empty_ime_text_spans, 0, 3);

  // Scroll the input field out of the viewport.
  Element* element = static_cast<Element*>(
      web_view->MainFrameImpl()->GetDocument().GetElementById("btn"));
  element->scrollIntoViewForTesting();
  float offset_height = web_view->MainFrameImpl()->GetScrollOffset().y();
  EXPECT_EQ(0, web_view->MainFrameImpl()->GetScrollOffset().x());
  EXPECT_LT(0, offset_height);

  WebTextInputInfo info = frame->GetInputMethodController()->TextInputInfo();
  EXPECT_EQ("hello", info.value.Utf8());

  // Verify that the input field is not scrolled back into the viewport.
  frame->FrameWidget()
      ->GetActiveWebInputMethodController()
      ->FinishComposingText(WebInputMethodController::kDoNotKeepSelection);
  EXPECT_EQ(0, web_view->MainFrameImpl()->GetScrollOffset().x());
  EXPECT_EQ(offset_height, web_view->MainFrameImpl()->GetScrollOffset().y());
}

TEST_F(WebViewTest, InsertNewLinePlacementAfterFinishComposingText) {
  RegisterMockedHttpURLLoad("text_area_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "text_area_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  WebInputMethodController* active_input_method_controller =
      frame->GetInputMethodController();
  frame->SetEditableSelectionOffsets(4, 4);
  frame->SetCompositionFromExistingText(8, 12, empty_ime_text_spans);

  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("0123456789abcdefghijklmnopqrstuvwxyz", info.value.Utf8());
  EXPECT_EQ(4, info.selection_start);
  EXPECT_EQ(4, info.selection_end);
  EXPECT_EQ(8, info.composition_start);
  EXPECT_EQ(12, info.composition_end);

  active_input_method_controller->FinishComposingText(
      WebInputMethodController::kKeepSelection);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(4, info.selection_start);
  EXPECT_EQ(4, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);

  std::string composition_text("\n");
  active_input_method_controller->CommitText(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      0);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);
  EXPECT_EQ("0123\n456789abcdefghijklmnopqrstuvwxyz", info.value.Utf8());
}

TEST_F(WebViewTest, ExtendSelectionAndDelete) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  frame->SetEditableSelectionOffsets(10, 10);
  frame->ExtendSelectionAndDelete(5, 8);
  WebInputMethodController* active_input_method_controller =
      frame->GetInputMethodController();
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("01234ijklmnopqrstuvwxyz", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  frame->ExtendSelectionAndDelete(10, 0);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("ijklmnopqrstuvwxyz", info.value.Utf8());
}

TEST_F(WebViewTest, EditContextExtendSelectionAndDelete) {
  RegisterMockedHttpURLLoad("edit_context.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "edit_context.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  frame->SetEditableSelectionOffsets(10, 10);
  frame->ExtendSelectionAndDelete(5, 8);
  WebInputMethodController* active_input_method_controller =
      frame->GetInputMethodController();
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("01234ijklmnopqrstuvwxyz", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);
  frame->ExtendSelectionAndDelete(10, 0);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("ijklmnopqrstuvwxyz", info.value.Utf8());
}

TEST_F(WebViewTest, DeleteSurroundingText) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  auto* frame = To<WebLocalFrameImpl>(web_view->MainFrame());
  WebInputMethodController* active_input_method_controller =
      frame->GetInputMethodController();
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  frame->SetEditableSelectionOffsets(10, 10);
  frame->DeleteSurroundingText(5, 8);
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("01234ijklmnopqrstuvwxyz", info.value.Utf8());
  EXPECT_EQ(5, info.selection_start);
  EXPECT_EQ(5, info.selection_end);

  frame->SetEditableSelectionOffsets(5, 10);
  frame->DeleteSurroundingText(3, 5);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("01ijklmstuvwxyz", info.value.Utf8());
  EXPECT_EQ(2, info.selection_start);
  EXPECT_EQ(7, info.selection_end);

  frame->SetEditableSelectionOffsets(5, 5);
  frame->DeleteSurroundingText(10, 0);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("lmstuvwxyz", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);

  frame->DeleteSurroundingText(0, 20);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);

  frame->DeleteSurroundingText(10, 10);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("", info.value.Utf8());
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ(0, info.selection_end);
}

TEST_F(WebViewTest, SetCompositionFromExistingText) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  std::vector<ui::ImeTextSpan> ime_text_spans(static_cast<size_t>(1));
  ime_text_spans[0] =
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kComposition, 0, 4,
                      ui::ImeTextSpan::Thickness::kThin,
                      ui::ImeTextSpan::UnderlineStyle::kSolid, 0, 0);
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  WebInputMethodController* active_input_method_controller =
      frame->GetInputMethodController();
  frame->SetEditableSelectionOffsets(4, 10);
  frame->SetCompositionFromExistingText(8, 12, ime_text_spans);
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(4, info.selection_start);
  EXPECT_EQ(10, info.selection_end);
  EXPECT_EQ(8, info.composition_start);
  EXPECT_EQ(12, info.composition_end);
  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  frame->SetCompositionFromExistingText(0, 0, empty_ime_text_spans);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(4, info.selection_start);
  EXPECT_EQ(10, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);
}

TEST_F(WebViewTest, SetCompositionFromExistingTextInTextArea) {
  RegisterMockedHttpURLLoad("text_area_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "text_area_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  std::vector<ui::ImeTextSpan> ime_text_spans(static_cast<size_t>(1));
  ime_text_spans[0] =
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kComposition, 0, 4,
                      ui::ImeTextSpan::Thickness::kThin,
                      ui::ImeTextSpan::UnderlineStyle::kSolid, 0, 0);
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  WebInputMethodController* active_input_method_controller =
      frame->FrameWidget()->GetActiveWebInputMethodController();
  frame->SetEditableSelectionOffsets(27, 27);
  std::string new_line_text("\n");
  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  active_input_method_controller->CommitText(
      WebString::FromUtf8(new_line_text), empty_ime_text_spans, WebRange(), 0);
  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("0123456789abcdefghijklmnopq\nrstuvwxyz", info.value.Utf8());

  frame->SetEditableSelectionOffsets(31, 31);
  frame->SetCompositionFromExistingText(30, 34, ime_text_spans);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("0123456789abcdefghijklmnopq\nrstuvwxyz", info.value.Utf8());
  EXPECT_EQ(31, info.selection_start);
  EXPECT_EQ(31, info.selection_end);
  EXPECT_EQ(30, info.composition_start);
  EXPECT_EQ(34, info.composition_end);

  std::string composition_text("yolo");
  active_input_method_controller->CommitText(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      0);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("0123456789abcdefghijklmnopq\nrsyoloxyz", info.value.Utf8());
  EXPECT_EQ(34, info.selection_start);
  EXPECT_EQ(34, info.selection_end);
  EXPECT_EQ(-1, info.composition_start);
  EXPECT_EQ(-1, info.composition_end);
}

TEST_F(WebViewTest, SetCompositionFromExistingTextInRichText) {
  RegisterMockedHttpURLLoad("content_editable_rich_text.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "content_editable_rich_text.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  std::vector<ui::ImeTextSpan> ime_text_spans(static_cast<size_t>(1));
  ime_text_spans[0] =
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kComposition, 0, 4,
                      ui::ImeTextSpan::Thickness::kThin,
                      ui::ImeTextSpan::UnderlineStyle::kSolid, 0, 0);
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetEditableSelectionOffsets(1, 1);
  WebDocument document = web_view->MainFrameImpl()->GetDocument();
  EXPECT_FALSE(document.GetElementById("bold").IsNull());
  frame->SetCompositionFromExistingText(0, 4, ime_text_spans);
  EXPECT_FALSE(document.GetElementById("bold").IsNull());
}

TEST_F(WebViewTest, SetEditableSelectionOffsetsKeepsComposition) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  std::string composition_text_first("hello ");
  std::string composition_text_second("world");
  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();
  active_input_method_controller->CommitText(
      WebString::FromUtf8(composition_text_first), empty_ime_text_spans,
      WebRange(), 0);
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text_second), empty_ime_text_spans,
      WebRange(), 5, 5);

  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello world", info.value.Utf8());
  EXPECT_EQ(11, info.selection_start);
  EXPECT_EQ(11, info.selection_end);
  EXPECT_EQ(6, info.composition_start);
  EXPECT_EQ(11, info.composition_end);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetEditableSelectionOffsets(6, 6);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello world", info.value.Utf8());
  EXPECT_EQ(6, info.selection_start);
  EXPECT_EQ(6, info.selection_end);
  EXPECT_EQ(6, info.composition_start);
  EXPECT_EQ(11, info.composition_end);

  frame->SetEditableSelectionOffsets(8, 8);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello world", info.value.Utf8());
  EXPECT_EQ(8, info.selection_start);
  EXPECT_EQ(8, info.selection_end);
  EXPECT_EQ(6, info.composition_start);
  EXPECT_EQ(11, info.composition_end);

  frame->SetEditableSelectionOffsets(11, 11);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello world", info.value.Utf8());
  EXPECT_EQ(11, info.selection_start);
  EXPECT_EQ(11, info.selection_end);
  EXPECT_EQ(6, info.composition_start);
  EXPECT_EQ(11, info.composition_end);

  frame->SetEditableSelectionOffsets(6, 11);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello world", info.value.Utf8());
  EXPECT_EQ(6, info.selection_start);
  EXPECT_EQ(11, info.selection_end);
  EXPECT_EQ(6, info.composition_start);
  EXPECT_EQ(11, info.composition_end);

  frame->SetEditableSelectionOffsets(2, 2);
  info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ("hello world", info.value.Utf8());
  EXPECT_EQ(2, info.selection_start);
  EXPECT_EQ(2, info.selection_end);
  // Composition range should be reset by browser process or keyboard apps.
  EXPECT_EQ(6, info.composition_start);
  EXPECT_EQ(11, info.composition_end);
}

TEST_F(WebViewTest, IsSelectionAnchorFirst) {
  // TODO(xidachen): crbug.com/1150389, Make this test work with the feature.
  if (RuntimeEnabledFeatures::FractionalScrollOffsetsEnabled()) {
    return;
  }
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  WebLocalFrame* frame = web_view->MainFrameImpl();

  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  frame->SetEditableSelectionOffsets(4, 10);
  EXPECT_TRUE(frame->IsSelectionAnchorFirst());
  gfx::Rect anchor;
  gfx::Rect focus;
  web_view->MainFrameViewWidget()->CalculateSelectionBounds(anchor, focus);
  frame->SelectRange(focus.origin(), anchor.origin());
  EXPECT_FALSE(frame->IsSelectionAnchorFirst());
}

TEST_F(
    WebViewTest,
    MoveFocusToNextFocusableElementForImeWithKeyEventListenersAndNonEditableElements) {
  const std::string test_file =
      "advance_focus_in_form_with_key_event_listeners.html";
  RegisterMockedHttpURLLoad(test_file);
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + test_file);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();
  const int default_text_input_flags = kWebTextInputFlagNone;

  struct FocusedElement {
    AtomicString element_id;
    int next_previous_flags;
  };
  auto focused_elements = std::to_array<FocusedElement>({
      {AtomicString("input1"),
       default_text_input_flags | kWebTextInputFlagHaveNextFocusableElement},
      {AtomicString("contenteditable1"),
       kWebTextInputFlagHaveNextFocusableElement |
           kWebTextInputFlagHavePreviousFocusableElement},
      {AtomicString("input2"),
       default_text_input_flags | kWebTextInputFlagHaveNextFocusableElement |
           kWebTextInputFlagHavePreviousFocusableElement},
      {AtomicString("textarea1"),
       default_text_input_flags | kWebTextInputFlagHaveNextFocusableElement |
           kWebTextInputFlagHavePreviousFocusableElement},
      {AtomicString("input3"),
       default_text_input_flags | kWebTextInputFlagHaveNextFocusableElement |
           kWebTextInputFlagHavePreviousFocusableElement},
      {AtomicString("textarea2"),
       default_text_input_flags |
           kWebTextInputFlagHavePreviousFocusableElement},
  });

  // Forward Navigation in form1 with NEXT
  Element* input1 = document->getElementById(AtomicString("input1"));
  input1->Focus();
  Element* current_focus = nullptr;
  Element* next_focus = nullptr;
  int next_previous_flags;
  for (size_t i = 0; i < std::size(focused_elements); ++i) {
    current_focus = document->getElementById(focused_elements[i].element_id);
    EXPECT_EQ(current_focus, document->FocusedElement());
    next_previous_flags =
        active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
    EXPECT_EQ(focused_elements[i].next_previous_flags, next_previous_flags);
    next_focus =
        document->GetPage()->GetFocusController().NextFocusableElementForIme(
            current_focus, mojom::blink::FocusType::kForward);
    if (next_focus) {
      EXPECT_EQ(next_focus->GetIdAttribute(),
                focused_elements[i + 1].element_id);
    }
    web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
        mojom::blink::FocusType::kForward);
  }
  // Now focus will stay on previous focus itself, because it has no next
  // element.
  EXPECT_EQ(current_focus, document->FocusedElement());

  // Backward Navigation in form1 with PREVIOUS
  for (size_t i = std::size(focused_elements); i-- > 0;) {
    current_focus = document->getElementById(focused_elements[i].element_id);
    EXPECT_EQ(current_focus, document->FocusedElement());
    next_previous_flags =
        active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
    EXPECT_EQ(focused_elements[i].next_previous_flags, next_previous_flags);
    next_focus =
        document->GetPage()->GetFocusController().NextFocusableElementForIme(
            current_focus, mojom::blink::FocusType::kBackward);
    if (next_focus) {
      EXPECT_EQ(next_focus->GetIdAttribute(),
                focused_elements[i - 1].element_id);
    }
    web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
        mojom::blink::FocusType::kBackward);
  }
  // Now focus will stay on previous focus itself, because it has no previous
  // element.
  EXPECT_EQ(current_focus, document->FocusedElement());

  // Setting a non editable element as focus in form1, and ensuring editable
  // navigation is fine in forward and backward.
  Element* button1 = document->getElementById(AtomicString("button1"));
  button1->Focus();
  next_previous_flags =
      active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
  EXPECT_EQ(kWebTextInputFlagHaveNextFocusableElement |
                kWebTextInputFlagHavePreviousFocusableElement,
            next_previous_flags);
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          button1, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next_focus->GetIdAttribute(), "contenteditable1");
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kForward);
  Element* content_editable1 =
      document->getElementById(AtomicString("contenteditable1"));
  EXPECT_EQ(content_editable1, document->FocusedElement());
  button1->Focus();
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          button1, mojom::blink::FocusType::kBackward);
  EXPECT_EQ(next_focus->GetIdAttribute(), "input1");
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kBackward);
  EXPECT_EQ(input1, document->FocusedElement());

  Element* anchor1 = document->getElementById(AtomicString("anchor1"));
  anchor1->Focus();
  next_previous_flags =
      active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
  // No Next/Previous element for elements outside form.
  EXPECT_EQ(0, next_previous_flags);
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          anchor1, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next_focus, nullptr);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kForward);
  // Since anchor is not a form control element, next/previous element will
  // be null, hence focus will stay same as it is.
  EXPECT_EQ(anchor1, document->FocusedElement());

  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          anchor1, mojom::blink::FocusType::kBackward);
  EXPECT_EQ(next_focus, nullptr);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kBackward);
  EXPECT_EQ(anchor1, document->FocusedElement());

  // Navigation of elements which are not a part of any forms. All these
  // elements compose a <form>less form.
  Element* text_area3 = document->getElementById(AtomicString("textarea3"));
  text_area3->Focus();
  next_previous_flags =
      active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
  // Next/Previous elements for an element outside of a form are other
  // <form>less elements.
  EXPECT_EQ(kWebTextInputFlagHaveNextFocusableElement, next_previous_flags);
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          text_area3, mojom::blink::FocusType::kForward);
  Element* text_area4 = document->getElementById(AtomicString("textarea4"));
  Element* content_editable2 =
      document->getElementById(AtomicString("contenteditable2"));
  EXPECT_EQ(next_focus, content_editable2);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kForward);
  EXPECT_EQ(content_editable2, document->FocusedElement());
  // No previous element to this <form>less element because there is no other
  // formless element before. Hence focus won't change wrt PREVIOUS.
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          text_area3, mojom::blink::FocusType::kBackward);
  EXPECT_EQ(next_focus, nullptr);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kBackward);
  EXPECT_EQ(text_area3, document->FocusedElement());

  // Navigation from an element which is part of a form but not an editable
  // element.
  Element* button2 = document->getElementById(AtomicString("button2"));
  button2->Focus();
  next_previous_flags =
      active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
  // No Next element for this element, due to last element outside the form.
  EXPECT_EQ(kWebTextInputFlagHavePreviousFocusableElement, next_previous_flags);
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          button2, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next_focus, nullptr);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kForward);
  // No Next element to this element within form1. Hence focus won't change wrt
  // NEXT.
  EXPECT_EQ(button2, document->FocusedElement());
  Element* text_area2 = document->getElementById(AtomicString("textarea2"));
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          button2, mojom::blink::FocusType::kBackward);
  EXPECT_EQ(next_focus, text_area2);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kBackward);
  // Since button is a form control element from form1, ensuring focus is set
  // at correct position.
  EXPECT_EQ(text_area2, document->FocusedElement());

  document->SetFocusedElement(
      content_editable2, FocusParams(SelectionBehaviorOnFocus::kNone,
                                     mojom::blink::FocusType::kNone, nullptr));
  next_previous_flags =
      active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
  // Next/Previous elements for an element outside of a form are other
  // <form>less elements before and after that element.
  EXPECT_EQ(kWebTextInputFlagHaveNextFocusableElement |
                kWebTextInputFlagHavePreviousFocusableElement,
            next_previous_flags);
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          content_editable2, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next_focus, text_area4);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kForward);
  EXPECT_EQ(text_area4, document->FocusedElement());
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          content_editable2, mojom::blink::FocusType::kBackward);
  document->SetFocusedElement(
      content_editable2, FocusParams(SelectionBehaviorOnFocus::kNone,
                                     mojom::blink::FocusType::kNone, nullptr));
  EXPECT_EQ(next_focus, text_area3);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kBackward);
  EXPECT_EQ(text_area3, document->FocusedElement());

  // Navigation of elements which is having invalid form attribute and hence
  // is a part of the <form>less form.
  text_area4->Focus();
  next_previous_flags =
      active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
  // No next element for an element outside of a form because it is the last
  // <form>less element.
  EXPECT_EQ(kWebTextInputFlagHavePreviousFocusableElement, next_previous_flags);
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          text_area4, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next_focus, nullptr);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kForward);
  // No next element. Hence focus won't change wrt NEXT.
  EXPECT_EQ(text_area4, document->FocusedElement());
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          text_area4, mojom::blink::FocusType::kBackward);
  // The previous element of a formless element is the previous formless
  // element.
  EXPECT_EQ(next_focus, content_editable2);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kBackward);
  EXPECT_EQ(content_editable2, document->FocusedElement());

  web_view_helper_.Reset();
}

TEST_F(
    WebViewTest,
    MoveFocusToNextFocusableElementForImeWithNonEditableNonFormControlElements) {
  const std::string test_file =
      "advance_focus_in_form_with_key_event_listeners.html";
  RegisterMockedHttpURLLoad(test_file);
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + test_file);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();
  const int default_text_input_flags = kWebTextInputFlagNone;

  struct FocusedElement {
    const char* element_id;
    int next_previous_flags;
  };
  auto focused_elements = std::to_array<FocusedElement>({
      {"textarea5",
       default_text_input_flags | kWebTextInputFlagHaveNextFocusableElement},
      {"input4", default_text_input_flags |
                     kWebTextInputFlagHaveNextFocusableElement |
                     kWebTextInputFlagHavePreviousFocusableElement},
      {"contenteditable3", kWebTextInputFlagHaveNextFocusableElement |
                               kWebTextInputFlagHavePreviousFocusableElement},
      {"input5", kWebTextInputFlagHavePreviousFocusableElement},
  });

  // Forward Navigation in form2 with NEXT
  Element* text_area5 = document->getElementById(AtomicString("textarea5"));
  text_area5->Focus();
  Element* current_focus = nullptr;
  Element* next_focus = nullptr;
  int next_previous_flags;
  for (size_t i = 0; i < std::size(focused_elements); ++i) {
    current_focus =
        document->getElementById(AtomicString(focused_elements[i].element_id));
    EXPECT_EQ(current_focus, document->FocusedElement());
    next_previous_flags =
        active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
    EXPECT_EQ(focused_elements[i].next_previous_flags, next_previous_flags);
    next_focus =
        document->GetPage()->GetFocusController().NextFocusableElementForIme(
            current_focus, mojom::blink::FocusType::kForward);
    if (next_focus) {
      EXPECT_EQ(next_focus->GetIdAttribute(),
                focused_elements[i + 1].element_id);
    }
    web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
        mojom::blink::FocusType::kForward);
  }
  // Now focus will stay on previous focus itself, because it has no next
  // element.
  EXPECT_EQ(current_focus, document->FocusedElement());

  // Backward Navigation in form1 with PREVIOUS
  for (size_t i = std::size(focused_elements); i-- > 0;) {
    current_focus =
        document->getElementById(AtomicString(focused_elements[i].element_id));
    EXPECT_EQ(current_focus, document->FocusedElement());
    next_previous_flags =
        active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
    EXPECT_EQ(focused_elements[i].next_previous_flags, next_previous_flags);
    next_focus =
        document->GetPage()->GetFocusController().NextFocusableElementForIme(
            current_focus, mojom::blink::FocusType::kBackward);
    if (next_focus) {
      EXPECT_EQ(next_focus->GetIdAttribute(),
                focused_elements[i - 1].element_id);
    }
    web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
        mojom::blink::FocusType::kBackward);
  }
  // Now focus will stay on previous focus itself, because it has no previous
  // element.
  EXPECT_EQ(current_focus, document->FocusedElement());

  // Setting a non editable element as focus in form1, and ensuring editable
  // navigation is fine in forward and backward.
  Element* anchor2 = document->getElementById(AtomicString("anchor2"));
  anchor2->Focus();
  next_previous_flags =
      active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
  // No Next/Previous element for non-form control elements inside form.
  EXPECT_EQ(0, next_previous_flags);
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          anchor2, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next_focus, nullptr);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kForward);
  // Since anchor is not a form control element, next/previous element will
  // be null, hence focus will stay same as it is.
  EXPECT_EQ(anchor2, document->FocusedElement());
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          anchor2, mojom::blink::FocusType::kBackward);
  EXPECT_EQ(next_focus, nullptr);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kBackward);
  EXPECT_EQ(anchor2, document->FocusedElement());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, MoveFocusToNextFocusableElementForImeWithTabIndexElements) {
  const std::string test_file =
      "advance_focus_in_form_with_tabindex_elements.html";
  RegisterMockedHttpURLLoad(test_file);
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + test_file);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();
  const int default_text_input_flags = kWebTextInputFlagNone;

  struct FocusedElement {
    const char* element_id;
    int next_previous_flags;
  };
  auto focused_elements = std::to_array<FocusedElement>({
      {"textarea6",
       default_text_input_flags | kWebTextInputFlagHaveNextFocusableElement},
      {"input5", default_text_input_flags |
                     kWebTextInputFlagHaveNextFocusableElement |
                     kWebTextInputFlagHavePreviousFocusableElement},
      {"contenteditable4", kWebTextInputFlagHaveNextFocusableElement |
                               kWebTextInputFlagHavePreviousFocusableElement},
      {"input6", default_text_input_flags |
                     kWebTextInputFlagHavePreviousFocusableElement},
  });

  // Forward Navigation in form with NEXT which has tabindex attribute
  // which differs visual order.
  Element* text_area6 = document->getElementById(AtomicString("textarea6"));
  text_area6->Focus();
  Element* current_focus = nullptr;
  Element* next_focus = nullptr;
  int next_previous_flags;
  for (size_t i = 0; i < std::size(focused_elements); ++i) {
    current_focus =
        document->getElementById(AtomicString(focused_elements[i].element_id));
    EXPECT_EQ(current_focus, document->FocusedElement());
    next_previous_flags =
        active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
    EXPECT_EQ(focused_elements[i].next_previous_flags, next_previous_flags);
    next_focus =
        document->GetPage()->GetFocusController().NextFocusableElementForIme(
            current_focus, mojom::blink::FocusType::kForward);
    if (next_focus) {
      EXPECT_EQ(next_focus->GetIdAttribute(),
                focused_elements[i + 1].element_id);
    }
    web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
        mojom::blink::FocusType::kForward);
  }
  // No next editable element which is focusable with proper tab index, hence
  // staying on previous focus.
  EXPECT_EQ(current_focus, document->FocusedElement());

  // Backward Navigation in form with PREVIOUS which has tabindex attribute
  // which differs visual order.
  for (size_t i = std::size(focused_elements); i-- > 0;) {
    current_focus =
        document->getElementById(AtomicString(focused_elements[i].element_id));
    EXPECT_EQ(current_focus, document->FocusedElement());
    next_previous_flags =
        active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
    EXPECT_EQ(focused_elements[i].next_previous_flags, next_previous_flags);
    next_focus =
        document->GetPage()->GetFocusController().NextFocusableElementForIme(
            current_focus, mojom::blink::FocusType::kBackward);
    if (next_focus) {
      EXPECT_EQ(next_focus->GetIdAttribute(),
                focused_elements[i - 1].element_id);
    }
    web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
        mojom::blink::FocusType::kBackward);
  }
  // Now focus will stay on previous focus itself, because it has no previous
  // element.
  EXPECT_EQ(current_focus, document->FocusedElement());

  // Setting an element which has invalid tabindex and ensuring it is not
  // modifying further navigation.
  Element* content_editable5 =
      document->getElementById(AtomicString("contenteditable5"));
  content_editable5->Focus();
  Element* input6 = document->getElementById(AtomicString("input6"));
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          content_editable5, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next_focus, input6);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kForward);
  EXPECT_EQ(input6, document->FocusedElement());
  content_editable5->Focus();
  next_focus =
      document->GetPage()->GetFocusController().NextFocusableElementForIme(
          content_editable5, mojom::blink::FocusType::kBackward);
  EXPECT_EQ(next_focus, text_area6);
  web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
      mojom::blink::FocusType::kBackward);
  EXPECT_EQ(text_area6, document->FocusedElement());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest,
       MoveFocusToNextFocusableElementForImeWithDisabledAndReadonlyElements) {
  const std::string test_file =
      "advance_focus_in_form_with_disabled_and_readonly_elements.html";
  RegisterMockedHttpURLLoad(test_file);
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + test_file);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  WebInputMethodController* active_input_method_controller =
      web_view->MainFrameImpl()
          ->FrameWidget()
          ->GetActiveWebInputMethodController();

  struct FocusedElement {
    const char* element_id;
    int next_previous_flags;
  };
  auto focused_elements = std::to_array<FocusedElement>({
      {"contenteditable6", kWebTextInputFlagHaveNextFocusableElement},
      {"contenteditable7", kWebTextInputFlagHavePreviousFocusableElement},
  });
  // Forward Navigation in form with NEXT which has has disabled/enabled
  // elements which will gets skipped during navigation.
  Element* content_editable6 =
      document->getElementById(AtomicString("contenteditable6"));
  content_editable6->Focus();
  Element* current_focus = nullptr;
  Element* next_focus = nullptr;
  int next_previous_flags;
  for (size_t i = 0; i < std::size(focused_elements); ++i) {
    current_focus =
        document->getElementById(AtomicString(focused_elements[i].element_id));
    EXPECT_EQ(current_focus, document->FocusedElement());
    next_previous_flags =
        active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
    EXPECT_EQ(focused_elements[i].next_previous_flags, next_previous_flags);
    next_focus =
        document->GetPage()->GetFocusController().NextFocusableElementForIme(
            current_focus, mojom::blink::FocusType::kForward);
    if (next_focus) {
      EXPECT_EQ(next_focus->GetIdAttribute(),
                focused_elements[i + 1].element_id);
    }
    web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
        mojom::blink::FocusType::kForward);
  }
  // No next editable element which is focusable, hence staying on previous
  // focus.
  EXPECT_EQ(current_focus, document->FocusedElement());

  // Backward Navigation in form with PREVIOUS which has has
  // disabled/enabled elements which will gets skipped during navigation.
  for (size_t i = std::size(focused_elements); i-- > 0;) {
    current_focus =
        document->getElementById(AtomicString(focused_elements[i].element_id));
    EXPECT_EQ(current_focus, document->FocusedElement());
    next_previous_flags =
        active_input_method_controller->ComputeWebTextInputNextPreviousFlags();
    EXPECT_EQ(focused_elements[i].next_previous_flags, next_previous_flags);
    next_focus =
        document->GetPage()->GetFocusController().NextFocusableElementForIme(
            current_focus, mojom::blink::FocusType::kBackward);
    if (next_focus) {
      EXPECT_EQ(next_focus->GetIdAttribute(),
                focused_elements[i - 1].element_id);
    }
    web_view->MainFrameImpl()->GetFrame()->AdvanceFocusForIME(
        mojom::blink::FocusType::kBackward);
  }
  // Now focus will stay on previous focus itself, because it has no previous
  // element.
  EXPECT_EQ(current_focus, document->FocusedElement());

  web_view_helper_.Reset();
}

TEST_F(WebViewTest, ExitingDeviceEmulationResetsPageScale) {
  RegisterMockedHttpURLLoad("200-by-300.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + "200-by-300.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(200, 300));

  float page_scale_expected = web_view_impl->PageScaleFactor();

  DeviceEmulationParams params;
  params.screen_type = mojom::EmulatedScreenType::kDesktop;
  params.device_scale_factor = 0;
  params.scale = 1;

  web_view_impl->EnableDeviceEmulation(params);

  web_view_impl->SetPageScaleFactor(2);

  web_view_impl->DisableDeviceEmulation();

  EXPECT_EQ(page_scale_expected, web_view_impl->PageScaleFactor());
}

TEST_F(WebViewTest, HistoryResetScrollAndScaleState) {
  RegisterMockedHttpURLLoad("200-by-300.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + "200-by-300.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(100, 150));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(gfx::PointF(), web_view_impl->MainFrameImpl()->GetScrollOffset());

  // Make the page scale and scroll with the given paremeters.
  web_view_impl->SetPageScaleFactor(2.0f);
  web_view_impl->MainFrameImpl()->SetScrollOffset(gfx::PointF(94, 111));
  EXPECT_EQ(2.0f, web_view_impl->PageScaleFactor());
  EXPECT_EQ(94, web_view_impl->MainFrameImpl()->GetScrollOffset().x());
  EXPECT_EQ(111, web_view_impl->MainFrameImpl()->GetScrollOffset().y());
  auto* main_frame_local =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  main_frame_local->Loader().SaveScrollState();
  EXPECT_EQ(2.0f, main_frame_local->Loader()
                      .GetDocumentLoader()
                      ->GetHistoryItem()
                      ->GetViewState()
                      ->page_scale_factor_);
  EXPECT_EQ(94, main_frame_local->Loader()
                    .GetDocumentLoader()
                    ->GetHistoryItem()
                    ->GetViewState()
                    ->scroll_offset_.x());
  EXPECT_EQ(111, main_frame_local->Loader()
                     .GetDocumentLoader()
                     ->GetHistoryItem()
                     ->GetViewState()
                     ->scroll_offset_.y());

  // Confirm that resetting the page state resets the saved scroll position.
  web_view_impl->ResetScrollAndScaleState();
  EXPECT_EQ(1.0f, web_view_impl->PageScaleFactor());
  EXPECT_EQ(gfx::PointF(), web_view_impl->MainFrameImpl()->GetScrollOffset());
  EXPECT_FALSE(main_frame_local->Loader()
                   .GetDocumentLoader()
                   ->GetHistoryItem()
                   ->GetViewState()
                   .has_value());
}

TEST_F(WebViewTest, BackForwardRestoreScroll) {
  RegisterMockedHttpURLLoad("back_forward_restore_scroll.html");
  WebViewImpl* web_view_impl = web_view_helper_.InitializeAndLoad(
      base_url_ + "back_forward_restore_scroll.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(640, 480));
  web_view_impl->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  // Emulate a user scroll
  web_view_impl->MainFrameImpl()->SetScrollOffset(gfx::PointF(0, 900));
  auto* main_frame_local =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  Persistent<HistoryItem> item1 =
      main_frame_local->Loader().GetDocumentLoader()->GetHistoryItem();

  // Click an anchor
  FrameLoadRequest request_a(
      main_frame_local->DomWindow(),
      ResourceRequest(main_frame_local->GetDocument()->CompleteURL("#a")));
  main_frame_local->Loader().StartNavigation(request_a);
  Persistent<HistoryItem> item2 =
      main_frame_local->Loader().GetDocumentLoader()->GetHistoryItem();

  // Go back, then forward, then back again.
  main_frame_local->Loader().GetDocumentLoader()->CommitSameDocumentNavigation(
      item1->Url(), WebFrameLoadType::kBackForward, item1.Get(),
      ClientRedirectPolicy::kNotClientRedirect,
      /*has_transient_user_activation=*/false, /*initiator_origin=*/nullptr,
      /*is_synchronously_committed=*/false, /*source_element=*/nullptr,
      mojom::blink::TriggeringEventInfo::kNotFromEvent,
      /*is_browser_initiated=*/true, /*has_ua_visual_transition,=*/false,
      /*soft_navigation_heuristics_task_id=*/std::nullopt,
      /*should_skip_screenshot=*/false);
  main_frame_local->Loader().GetDocumentLoader()->CommitSameDocumentNavigation(
      item2->Url(), WebFrameLoadType::kBackForward, item2.Get(),
      ClientRedirectPolicy::kNotClientRedirect,
      /*has_transient_user_activation=*/false, /*initiator_origin=*/nullptr,
      /*is_synchronously_committed=*/false, /*source_element=*/nullptr,
      mojom::blink::TriggeringEventInfo::kNotFromEvent,
      /*is_browser_initiated=*/true, /*has_ua_visual_transition,=*/false,
      /*soft_navigation_heuristics_task_id=*/std::nullopt,
      /*should_skip_screenshot=*/false);
  main_frame_local->Loader().GetDocumentLoader()->CommitSameDocumentNavigation(
      item1->Url(), WebFrameLoadType::kBackForward, item1.Get(),
      ClientRedirectPolicy::kNotClientRedirect,
      /*has_transient_user_activation=*/false, /*initiator_origin=*/nullptr,
      /*is_synchronously_committed=*/false, /*source_element=*/nullptr,
      mojom::blink::TriggeringEventInfo::kNotFromEvent,
      /*is_browser_initiated=*/true, /*has_ua_visual_transition,=*/false,
      /*soft_navigation_heuristics_task_id=*/std::nullopt,
      /*should_skip_screenshot=*/false);
  web_view_impl->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  // Click a different anchor
  FrameLoadRequest request_b(
      main_frame_local->DomWindow(),
      ResourceRequest(main_frame_local->GetDocument()->CompleteURL("#b")));
  main_frame_local->Loader().StartNavigation(request_b);
  Persistent<HistoryItem> item3 =
      main_frame_local->Loader().GetDocumentLoader()->GetHistoryItem();
  web_view_impl->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  // Go back, then forward. The scroll position should be properly set on the
  // forward navigation.
  main_frame_local->Loader().GetDocumentLoader()->CommitSameDocumentNavigation(
      item1->Url(), WebFrameLoadType::kBackForward, item1.Get(),
      ClientRedirectPolicy::kNotClientRedirect,
      /*has_transient_user_activation=*/false, /*initiator_origin=*/nullptr,
      /*is_synchronously_committed=*/false, /*source_element=*/nullptr,
      mojom::blink::TriggeringEventInfo::kNotFromEvent,
      /*is_browser_initiated=*/true, /*has_ua_visual_transition,=*/false,
      /*soft_navigation_heuristics_task_id=*/std::nullopt,
      /*should_skip_screenshot=*/false);

  main_frame_local->Loader().GetDocumentLoader()->CommitSameDocumentNavigation(
      item3->Url(), WebFrameLoadType::kBackForward, item3.Get(),
      ClientRedirectPolicy::kNotClientRedirect,
      /*has_transient_user_activation=*/false, /*initiator_origin=*/nullptr,
      /*is_synchronously_committed=*/false, /*source_element=*/nullptr,
      mojom::blink::TriggeringEventInfo::kNotFromEvent,
      /*is_browser_initiated=*/true, /*has_ua_visual_transition,=*/false,
      /*soft_navigation_heuristics_task_id=*/std::nullopt,
      /*should_skip_screenshot=*/false);
  // The scroll offset is only applied via invoking the anchor via the main
  // lifecycle, or a forced layout.
  // TODO(chrishtr): At the moment, WebLocalFrameImpl::GetScrollOffset() does
  // not force a layout. Script-exposed scroll offset-reading methods do,
  // however. It seems wrong not to force a layout.
  EXPECT_EQ(0, web_view_impl->MainFrameImpl()->GetScrollOffset().x());
  EXPECT_GT(web_view_impl->MainFrameImpl()->GetScrollOffset().y(), 2000);
}

// Tests that scroll offset modified during fullscreen is preserved when
// exiting fullscreen.
TEST_F(WebViewTest, FullscreenNoResetScroll) {
  RegisterMockedHttpURLLoad("fullscreen_style.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + "fullscreen_style.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  UpdateAllLifecyclePhases();

  // Scroll the page down.
  web_view_impl->MainFrameImpl()->SetScrollOffset(gfx::PointF(0, 2000));
  ASSERT_EQ(2000, web_view_impl->MainFrameImpl()->GetScrollOffset().y());

  // Enter fullscreen.
  LocalFrame* frame = web_view_impl->MainFrameImpl()->GetFrame();
  Element* element = frame->GetDocument()->documentElement();
  LocalFrame::NotifyUserActivation(
      frame, mojom::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*element);
  web_view_impl->DidEnterFullscreen();
  UpdateAllLifecyclePhases();

  // Assert the scroll position on the document element doesn't change.
  ASSERT_EQ(2000, web_view_impl->MainFrameImpl()->GetScrollOffset().y());

  web_view_impl->MainFrameImpl()->SetScrollOffset(gfx::PointF(0, 2100));

  web_view_impl->DidExitFullscreen();
  UpdateAllLifecyclePhases();

  EXPECT_EQ(2100, web_view_impl->MainFrameImpl()->GetScrollOffset().y());
}

// Tests that background color is read from the backdrop on fullscreen.
TEST_F(WebViewTest, FullscreenBackgroundColor) {
  RegisterMockedHttpURLLoad("fullscreen_style.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + "fullscreen_style.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(SK_ColorWHITE, web_view_impl->BackgroundColor());

  // Enter fullscreen.
  LocalFrame* frame = web_view_impl->MainFrameImpl()->GetFrame();
  Element* element =
      frame->GetDocument()->getElementById(AtomicString("fullscreenElement"));
  ASSERT_TRUE(element);
  LocalFrame::NotifyUserActivation(
      frame, mojom::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*element);
  web_view_impl->DidEnterFullscreen();
  UpdateAllLifecyclePhases();

  EXPECT_EQ(SK_ColorYELLOW, web_view_impl->BackgroundColor());
}

static void ExitFullscreen(Document& document) {
  Fullscreen::FullyExitFullscreen(document);
  Fullscreen::DidExitFullscreen(document);
  EXPECT_EQ(Fullscreen::FullscreenElementFrom(document), nullptr);
}

// Tests that the removal from the top layer is scheduled.
TEST_F(WebViewTest, FullscreenRemovalTiming) {
  RegisterMockedHttpURLLoad("fullscreen_style.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + "fullscreen_style.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  UpdateAllLifecyclePhases();

  // Enter fullscreen.
  LocalFrame* frame = web_view_impl->MainFrameImpl()->GetFrame();
  Document* document = frame->GetDocument();
  ASSERT_TRUE(document);
  Element* element =
      document->getElementById(AtomicString("fullscreenElement"));
  ASSERT_TRUE(element);
  LocalFrame::NotifyUserActivation(
      frame, mojom::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*element);
  web_view_impl->DidEnterFullscreen();
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(element->IsInTopLayer());

  ExitFullscreen(*document);
  EXPECT_TRUE(element->IsInTopLayer());
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(element->IsInTopLayer());
}

class PrintWebLocalFrameObserver : public WebLocalFrameObserver {
 public:
  explicit PrintWebLocalFrameObserver(WebLocalFrame* frame)
      : WebLocalFrameObserver(frame) {}

  // WebLocalFrameObserver overrides:
  void OnFrameDetached() override {}
  void ScriptedPrint(bool user_initiated) override { print_called_ = true; }

  bool PrintCalled() const { return print_called_; }

 private:
  bool print_called_ = false;
};

TEST_F(WebViewTest, PrintWithXHRInFlight) {
  RegisterMockedHttpURLLoad("print_with_xhr_inflight.html");
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();
  PrintWebLocalFrameObserver observer(web_view_impl->MainFrameImpl());
  frame_test_helpers::LoadFrame(web_view_impl->MainFrameImpl(),
                                base_url_ + "print_with_xhr_inflight.html");

  ASSERT_TRUE(To<LocalFrame>(web_view_impl->GetPage()->MainFrame())
                  ->GetDocument()
                  ->LoadEventFinished());
  EXPECT_TRUE(observer.PrintCalled());
  web_view_helper_.Reset();
}

static void DragAndDropURL(WebViewImpl* web_view, const std::string& url) {
  WebDragData drag_data;
  WebDragData::StringItem item;
  item.type = "text/uri-list";
  item.data = WebString::FromUtf8(url);
  drag_data.AddItem(item);

  const gfx::PointF client_point;
  const gfx::PointF screen_point;
  WebFrameWidget* widget = web_view->MainFrameImpl()->FrameWidget();
  widget->DragTargetDragEnter(drag_data, client_point, screen_point,
                              kDragOperationCopy, 0, base::DoNothing());
  widget->DragTargetDrop(drag_data, client_point, screen_point, 0,
                         base::DoNothing());
  frame_test_helpers::PumpPendingRequestsForFrameToLoad(
      web_view->MainFrameImpl());
}

// This test verifies that the pointer event stream is correctly suppressed
// after a drag starts. Per the HTML spec, to suppress a pointer event stream
// the UA should send the following events to the drag source: pointercancel,
// pointerout, pointerleave. See
// https://w3c.github.io/pointerevents/#suppressing-a-pointer-event-stream
TEST_F(WebViewTest, MouseDragDropSuppressesPointerStream) {
  RegisterMockedHttpURLLoad("drag_suppresses_pointer_stream.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "drag_suppresses_pointer_stream.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();
  WebMouseEvent mouse_event(WebInputEvent::Type::kMouseDown,
                            WebInputEvent::kNoModifiers,
                            WebInputEvent::GetStaticTimeStampForTests());
  const gfx::PointF center = GetElementCenterPoint(
      web_view->MainFrameImpl()->GetDocument().GetElementById("target"));
  mouse_event.SetPositionInWidget(center.x(), center.y());
  mouse_event.SetPositionInScreen(center.x(), center.y());
  mouse_event.button = WebMouseEvent::Button::kLeft;
  mouse_event.click_count = 1;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
  RunPendingTasks();
  WebMouseEvent mouse_drag_event(WebInputEvent::Type::kMouseMove,
                                 WebInputEvent::Modifiers::kNoModifiers,
                                 WebInputEvent::GetStaticTimeStampForTests());
  mouse_drag_event.SetPositionInWidget(center.x() + 50, center.y());
  mouse_drag_event.SetPositionInScreen(center.x() + 50, center.y());
  mouse_drag_event.button = WebMouseEvent::Button::kLeft;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_drag_event, ui::LatencyInfo()));
  UpdateAllLifecyclePhases();
  RunPendingTasks();
  auto get_element_text = [&](const WebString id) {
    return web_view->MainFrameImpl()
        ->GetDocument()
        .GetElementById(id)
        .TextContent();
  };
  // When a drag starts, the html will set the text "true" on different <p>
  // elements when the drag source receives the corresponding event.
  const WebString true_string = WebString("true");
  EXPECT_EQ(true_string, get_element_text("dragstart"));
  EXPECT_EQ(true_string, get_element_text("pointercancel"));
  EXPECT_EQ(true_string, get_element_text("pointerout"));
  EXPECT_EQ(true_string, get_element_text("pointerleave"));
}

// Similar to MouseDragDropSuppressesPointerStream but with a touch initiated
// drag.
TEST_F(WebViewTest, TouchDragDropSuppressesPointerStream) {
  RegisterMockedHttpURLLoad("drag_suppresses_pointer_stream.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "drag_suppresses_pointer_stream.html");
  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  const WebString target_id = WebString("target");
  const gfx::PointF center = GetElementCenterPoint(
      web_view->MainFrameImpl()->GetDocument().GetElementById(target_id));
  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_down.SetPositionInWidget(center.x(), center.y());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();

  // Send long press to start dragging
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));

  UpdateAllLifecyclePhases();
  RunPendingTasks();
  auto get_element_text = [&](const WebString id) {
    return web_view->MainFrameImpl()
        ->GetDocument()
        .GetElementById(id)
        .TextContent();
  };
  // When a drag starts, the html will set the text "true" on different <p>
  // elements when the drag source receives the corresponding event.
  const WebString true_string = WebString("true");
  EXPECT_EQ(true_string, get_element_text("dragstart"));
  EXPECT_EQ(true_string, get_element_text("pointercancel"));
  EXPECT_EQ(true_string, get_element_text("pointerout"));
  EXPECT_EQ(true_string, get_element_text("pointerleave"));
}

class WebViewDragWithLayoutChangeTest
    : public WebViewTest,
      public ::testing::WithParamInterface</*use_touch=*/bool> {
 public:
  bool UseTouch() const { return GetParam(); }

 protected:
  WebViewImpl* SetUpDragTest() {
    RegisterMockedHttpURLLoad("drag_start_causes_layout_shift.html");
    RegisterMockedHttpURLLoad("notifications/110x110.png");
    WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
        base_url_ + "drag_start_causes_layout_shift.html");
    if (UseTouch()) {
      web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
      web_view->SettingsImpl()->SetTouchDragEndContextMenu(true);
    }
    web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
    UpdateAllLifecyclePhases();
    RunPendingTasks();
    return web_view;
  }

  void StartDragOnElement(WebViewImpl* web_view, const WebString& element_id) {
    const gfx::PointF center = GetElementCenterPoint(
        web_view->MainFrameImpl()->GetDocument().GetElementById(element_id));
    if (UseTouch()) {
      WebPointerEvent pointer_down(
          WebInputEvent::Type::kPointerDown,
          WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5,
          5);
      pointer_down.SetPositionInWidget(center.x(), center.y());
      web_view->MainFrameWidget()->HandleInputEvent(
          WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
      web_view->MainFrameWidget()->DispatchBufferedTouchEvents();

      EXPECT_TRUE(SimulateGestureAtElementById(
          WebInputEvent::Type::kGestureLongPress, element_id));
    } else {
      WebMouseEvent mouse_event(WebInputEvent::Type::kMouseDown,
                                WebInputEvent::kNoModifiers,
                                WebInputEvent::GetStaticTimeStampForTests());
      mouse_event.SetPositionInWidget(center.x(), center.y());
      mouse_event.SetPositionInScreen(center.x(), center.y());
      mouse_event.button = WebMouseEvent::Button::kLeft;
      mouse_event.click_count = 1;
      web_view->MainFrameWidget()->HandleInputEvent(
          WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
      RunPendingTasks();

      WebMouseEvent mouse_drag_event(
          WebInputEvent::Type::kMouseMove,
          WebInputEvent::Modifiers::kNoModifiers,
          WebInputEvent::GetStaticTimeStampForTests());
      mouse_drag_event.SetPositionInWidget(center.x() + 50, center.y());
      mouse_drag_event.SetPositionInScreen(center.x() + 50, center.y());
      mouse_drag_event.button = WebMouseEvent::Button::kLeft;
      web_view->MainFrameWidget()->HandleInputEvent(
          WebCoalescedInputEvent(mouse_drag_event, ui::LatencyInfo()));
    }
    UpdateAllLifecyclePhases();
    RunPendingTasks();
  }

  void ExpectDragInProgress(WebViewImpl* web_view) {
    DragState& drag_state =
        web_view->GetPage()->GetDragController().GetDragState();
    EXPECT_TRUE(drag_state.drag_data_transfer_);
    EXPECT_TRUE(drag_state.drag_src_);
    EXPECT_EQ(drag_state.drag_type_, kDragSourceActionImage);
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         WebViewDragWithLayoutChangeTest,
                         ::testing::Bool());

// Verifies that if the drag source element is moved on `dragstart` by a layout
// shift, the drag still starts (for both mouse and touch).
TEST_P(WebViewDragWithLayoutChangeTest, ShiftLayoutOnDrag) {
  WebViewImpl* web_view = SetUpDragTest();
  EXPECT_FALSE(
      web_view->MainFrameImpl()->GetDocument().GetElementById("red-square"));

  const WebString target_id("shift-target");
  const gfx::PointF center = GetElementCenterPoint(
      web_view->MainFrameImpl()->GetDocument().GetElementById(target_id));
  EXPECT_EQ(target_id.Utf8(),
            HitTestElementId(web_view, center.x(), center.y()));
  StartDragOnElement(web_view, target_id);

  // The target should've been moved on `dragstart`, but a drag should still
  // be in progress.
  EXPECT_TRUE(
      web_view->MainFrameImpl()->GetDocument().GetElementById("red-square"));
  EXPECT_NE(target_id.Utf8(),
            HitTestElementId(web_view, center.x(), center.y()));
  ExpectDragInProgress(web_view);
}

// Verifies that if the drag source element is removed on `dragstart`, the drag
// still starts (for both mouse and touch).
TEST_P(WebViewDragWithLayoutChangeTest, RemoveImageOnDrag) {
  WebViewImpl* web_view = SetUpDragTest();

  const WebString target_id("remove-target");
  const gfx::PointF center = GetElementCenterPoint(
      web_view->MainFrameImpl()->GetDocument().GetElementById(target_id));
  EXPECT_EQ(target_id.Utf8(),
            HitTestElementId(web_view, center.x(), center.y()));
  StartDragOnElement(web_view, target_id);

  // The target should've been removed on `dragstart`, but a drag should still
  // be in progress.
  EXPECT_FALSE(
      web_view->MainFrameImpl()->GetDocument().GetElementById(target_id));
  EXPECT_NE(target_id.Utf8(),
            HitTestElementId(web_view, center.x(), center.y()));
  ExpectDragInProgress(web_view);
}

TEST_F(WebViewTest, DragDropURL) {
  RegisterMockedHttpURLLoad("foo.html");
  RegisterMockedHttpURLLoad("bar.html");

  const std::string foo_url = base_url_ + "foo.html";
  const std::string bar_url = base_url_ + "bar.html";

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(foo_url);

  ASSERT_TRUE(web_view);

  // Drag and drop barUrl and verify that we've navigated to it.
  DragAndDropURL(web_view, bar_url);
  EXPECT_EQ(bar_url,
            web_view->MainFrameImpl()->GetDocument().Url().GetString().Utf8());

  // Drag and drop fooUrl and verify that we've navigated back to it.
  DragAndDropURL(web_view, foo_url);
  EXPECT_EQ(foo_url,
            web_view->MainFrameImpl()->GetDocument().Url().GetString().Utf8());

  // Disable navigation on drag-and-drop.
  auto renderer_preferences = web_view->GetRendererPreferences();
  renderer_preferences.can_accept_load_drops = false;
  web_view->SetRendererPreferences(renderer_preferences);

  // Attempt to drag and drop to barUrl and verify that no navigation has
  // occurred.
  DragAndDropURL(web_view, bar_url);
  EXPECT_EQ(foo_url,
            web_view->MainFrameImpl()->GetDocument().Url().GetString().Utf8());
}

bool WebViewTest::SimulateGestureAtElement(
    WebInputEvent::Type type,
    Element* element,
    WebPointerProperties::PointerType primary_pointer_type) {
  if (!element || !element->GetLayoutObject()) {
    return false;
  }

  DCHECK(web_view_helper_.GetWebView());
  element->scrollIntoViewIfNeeded();

  WebGestureEvent event(type, WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.primary_pointer_type = primary_pointer_type;

  event.SetPositionInWidget(GetElementCenterPoint(element));

  web_view_helper_.GetWebView()->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(event, ui::LatencyInfo()));
  RunPendingTasks();
  return true;
}

gfx::PointF WebViewTest::GetElementCenterPoint(const Element* element) {
  return GetElementCenterPointInFrame(
      element, web_view_helper_.GetWebView()->MainFrameImpl());
}

gfx::PointF WebViewTest::GetElementCenterPointInFrame(
    const Element* element,
    const WebLocalFrameImpl* frame) {
  return gfx::PointF(
      frame->GetFrameView()
          ->FrameToScreen(element->GetLayoutObject()->AbsoluteBoundingBoxRect())
          .CenterPoint());
}

bool WebViewTest::SimulateGestureAtElementById(
    WebInputEvent::Type type,
    const WebString& id,
    WebPointerProperties::PointerType primary_pointer_type) {
  DCHECK(web_view_helper_.GetWebView());
  Element* element = static_cast<Element*>(
      web_view_helper_.LocalMainFrame()->GetDocument().GetElementById(id));
  return SimulateGestureAtElement(type, element, primary_pointer_type);
}

WebGestureEvent WebViewTest::BuildTapEvent(
    WebInputEvent::Type type,
    int tap_event_count,
    const gfx::PointF& position_in_widget) {
  WebGestureEvent event(type, WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(position_in_widget);

  switch (type) {
    case WebInputEvent::Type::kGestureTapDown:
      event.data.tap_down.tap_down_count = tap_event_count;
      break;
    case WebInputEvent::Type::kGestureTap:
      event.data.tap.tap_count = tap_event_count;
      break;
    default:
      break;
  }
  return event;
}

bool WebViewTest::SimulateTapEventAtElement(WebInputEvent::Type type,
                                            int tap_event_count,
                                            Element* element) {
  if (!element || !element->GetLayoutObject()) {
    return false;
  }

  DCHECK(web_view_helper_.GetWebView());
  element->scrollIntoViewIfNeeded();

  const WebGestureEvent event =
      BuildTapEvent(type, tap_event_count, GetElementCenterPoint(element));
  web_view_helper_.GetWebView()->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(event, ui::LatencyInfo()));
  RunPendingTasks();
  return true;
}

bool WebViewTest::SimulateTapEventAtElementById(WebInputEvent::Type type,
                                                int tap_event_count,
                                                const WebString& id) {
  DCHECK(web_view_helper_.GetWebView());
  auto* element = static_cast<Element*>(
      web_view_helper_.LocalMainFrame()->GetDocument().GetElementById(id));
  return SimulateTapEventAtElement(type, tap_event_count, element);
}

ExternalDateTimeChooser* WebViewTest::GetExternalDateTimeChooser(
    WebViewImpl* web_view_impl) {
  return web_view_impl->GetChromeClient()
      .GetExternalDateTimeChooserForTesting();
}

TEST_F(WebViewTest, ClientTapHandlingNullWebViewClient) {
  // Note: this test doesn't use WebViewHelper since WebViewHelper creates an
  // internal WebViewClient on demand if the supplied WebViewClient is null.
  WebViewImpl* web_view = web_view_helper_.CreateWebView(
      /*web_view_client=*/nullptr, /*compositing_enabled=*/false);
  frame_test_helpers::TestWebFrameClient web_frame_client;
  WebLocalFrame* local_frame = WebLocalFrame::CreateMainFrame(
      web_view, &web_frame_client, nullptr, mojo::NullRemote(),
      LocalFrameToken(), DocumentToken(), base::UnguessableToken::Create(),
      InitiatorStateToken(), nullptr);
  web_frame_client.Bind(local_frame);
  WebNonCompositedWidgetClient widget_client;
  frame_test_helpers::TestWebFrameWidget* widget =
      web_view_helper_.CreateFrameWidget(local_frame);
  widget->InitializeNonCompositing(&widget_client);
  web_view->DidAttachLocalMainFrame();

  WebGestureEvent event(WebInputEvent::Type::kGestureTap,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(3, 8));
  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
  web_view->Close();
}

TEST_F(WebViewTest, LongPressEmptyDiv) {
  RegisterMockedHttpURLLoad("long_press_empty_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_empty_div.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(250, 150));

  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
}

TEST_F(WebViewTest, LongPressEmptyDivAlwaysShow) {
  RegisterMockedHttpURLLoad("long_press_empty_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_empty_div.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(250, 150));

  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
}

TEST_F(WebViewTest, LongPressObject) {
  RegisterMockedHttpURLLoad("long_press_object.html");

  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "long_press_object.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(10, 10));

  EXPECT_NE(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));

  auto* element = To<HTMLElement>(static_cast<Node*>(
      web_view->MainFrameImpl()->GetDocument().GetElementById("obj")));
  EXPECT_FALSE(element->CanStartSelection());
}

TEST_F(WebViewTest, LongPressObjectFallback) {
  RegisterMockedHttpURLLoad("long_press_object_fallback.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_object_fallback.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(10, 10));

  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));

  auto* element = To<HTMLElement>(static_cast<Node*>(
      web_view->MainFrameImpl()->GetDocument().GetElementById("obj")));
  EXPECT_TRUE(element->CanStartSelection());
}

TEST_F(WebViewTest, LongPressImage) {
  RegisterMockedHttpURLLoad("long_press_image.html");

  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "long_press_image.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(10, 10));

  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
  EXPECT_TRUE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));
}

TEST_F(WebViewTest, LongPressVideo) {
  RegisterMockedHttpURLLoad("long_press_video.html");

  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "long_press_video.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(10, 10));

  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
}

TEST_F(WebViewTest, LongPressLink) {
  RegisterMockedHttpURLLoad("long_press_link.html");

  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "long_press_link.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(499, 299));

  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
}

// Tests that we send touchcancel when drag start by long press.
TEST_F(WebViewTest, TouchCancelOnStartDragging) {
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  url_test_helpers::RegisterMockedURLLoad(
      ToKURL("http://www.test.com/foo.png"),
      test::CoreTestDataPath("white-1x1.png"));
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_down.SetPositionInWidget(250, 8);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();

  WebString target_id = WebString("target");

  // Send long press to start dragging
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());

  // Check pointer cancel is sent to dom.
  WebPointerEvent pointer_cancel(
      WebInputEvent::Type::kPointerCancel,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_cancel.SetPositionInWidget(250, 8);
  EXPECT_NE(WebInputEventResult::kHandledSuppressed,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(pointer_cancel, ui::LatencyInfo())));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();
  EXPECT_EQ("touchcancel", web_view->MainFrameImpl()->GetDocument().Title());
}

// Tests that a touch drag context menu is enabled, a dragend shows a context
// menu when there is no drag.
TEST_F(WebViewTest, TouchDragContextMenuWithoutDrag) {
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(true);
  web_view->GetPage()->GetFocusController().SetActive(true);
  web_view->GetPage()->GetFocusController().SetFocused(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_down.SetPositionInWidget(250, 8);
  pointer_down.SetPositionInScreen(250, 8);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();

  WebString target_id = WebString("target");

  // Simulate long press to start dragging.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());

  // Simulate the end of a non-moving drag.
  const gfx::PointF dragend_point(250, 8);
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      dragend_point, dragend_point, ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  EXPECT_TRUE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));
}

// Tests that a dragend does not show a context menu after a drag when
// touch-drag-context-menu is enabled.
TEST_F(WebViewTest, TouchDragContextMenuAtDragEnd) {
  ScopedTouchDragAndContextMenuForTest touch_drag_and_context_menu(false);
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(true);
  web_view->GetPage()->GetFocusController().SetActive(true);
  web_view->GetPage()->GetFocusController().SetFocused(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_down.SetPositionInWidget(250, 8);
  pointer_down.SetPositionInScreen(250, 8);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();

  WebString target_id = WebString("target");

  // Simulate long press to start dragging.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());

  // Simulate the end of a drag.
  const gfx::PointF dragend_point(270, 28);
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      dragend_point, dragend_point, ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());

  // TODO(https://crbug.com/1290905): When TouchDragAndContextMenu is enabled,
  // this becomes true.  This shouldn't be the case.
  EXPECT_FALSE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));
}

// Tests the conditions that make a touch drag not open a context menu, when
// `TouchDragEndContextMenu` is enabled. The conditions are three:
// 1) The drop happened far away from the initial drag point.
// 2) The drop happened in a different window than the browser's.
// 3) The drop had an effect (move, copy).
TEST_F(WebViewTest, TouchDragContextMenuConditions) {
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(true);
  web_view->GetPage()->GetFocusController().SetActive(true);
  web_view->GetPage()->GetFocusController().SetFocused(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  const WebString target_id = WebString("target");
  Element* target_element =
      web_view->MainFrameImpl()->GetDocument().GetElementById(target_id);
  const gfx::PointF center = gfx::PointF(
      web_view->MainFrameImpl()
          ->GetFrameView()
          ->FrameToScreen(
              target_element->GetLayoutObject()->AbsoluteBoundingBoxRect())
          .CenterPoint());
  pointer_down.SetPositionInWidget(center.x(), center.y());
  pointer_down.SetPositionInScreen(center.x(), center.y());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();

  // 1) Initiate drag and drop it far away from the initial drag point.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      center + gfx::Vector2dF(30, 30), center + gfx::Vector2dF(30, 30),
      ui::mojom::blink::DragOperation::kNone, base::DoNothing());
  EXPECT_FALSE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));

  // 2) Initiate a drag and make it end with an action.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      center, center, ui::mojom::blink::DragOperation::kMove,
      base::DoNothing());
  EXPECT_FALSE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));

  // 3) Initiate a drag and make it end in a different window.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  web_view->GetPage()->GetFocusController().SetActive(false);
  web_view->GetPage()->GetFocusController().SetFocused(false);
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      center, center, ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  EXPECT_FALSE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));
}

TEST_F(WebViewTest, DragSourceEndedAtWithoutCoordinatesAfterMouseDrag) {
  base::HistogramTester histogram_tester;
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  web_view->MainFrameImpl()->ExecuteScript(WebScriptSource(
      "document.getElementById('target').addEventListener('dragend', "
      "function(e) { document.title = 'dragend:' + e.clientX + ',' + e.clientY "
      "+ ':' + e.screenX + ',' + e.screenY; });"));

  WebMouseEvent mouse_down(WebInputEvent::Type::kMouseDown, gfx::PointF(250, 8),
                           gfx::PointF(350, 108),
                           WebPointerProperties::Button::kLeft, 1,
                           WebInputEvent::Modifiers::kLeftButtonDown,
                           WebInputEvent::GetStaticTimeStampForTests());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_down, ui::LatencyInfo()));

  WebMouseEvent mouse_move(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(280, 12), gfx::PointF(380, 112),
                           WebPointerProperties::Button::kLeft, 1,
                           WebInputEvent::Modifiers::kLeftButtonDown,
                           WebInputEvent::GetStaticTimeStampForTests());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_move, ui::LatencyInfo()));

  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  EXPECT_TRUE(web_view->GetPage()->GetDragController().did_initiate_drag());

  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      std::nullopt, std::nullopt, ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());

  EXPECT_EQ("dragend:280,12:380,112",
            web_view->MainFrameImpl()->GetDocument().Title());
  EXPECT_FALSE(web_view->GetPage()->GetDragController().did_initiate_drag());
  EXPECT_EQ(std::nullopt,
            web_view->GetPage()->GetDragController().drag_pointer_id());
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 1);
}

TEST_F(WebViewTest, DragSourceEndedAtWithoutCoordinatesAfterTouchDrag) {
  base::HistogramTester histogram_tester;
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");
  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(true);
  web_view->GetPage()->GetFocusController().SetActive(true);
  web_view->GetPage()->GetFocusController().SetFocused(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  web_view->MainFrameImpl()->ExecuteScript(WebScriptSource(
      "document.getElementById('target').addEventListener('dragend', "
      "function(e) { document.title = 'dragend:' + e.clientX + ',' + e.clientY "
      "+ ':' + e.screenX + ',' + e.screenY; });"));

  Element* target_element =
      web_view->MainFrameImpl()->GetDocument().GetElementById("target");
  const gfx::PointF center = GetElementCenterPoint(target_element);
  const gfx::PointF screen_pos = center + gfx::Vector2dF(100, 100);

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_down.SetPositionInWidget(center);
  pointer_down.SetPositionInScreen(screen_pos);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();

  WebGestureEvent long_press(WebInputEvent::Type::kGestureLongPress,
                             WebInputEvent::kNoModifiers,
                             WebInputEvent::GetStaticTimeStampForTests(),
                             WebGestureDevice::kTouchscreen);
  long_press.primary_pointer_type = WebPointerProperties::PointerType::kTouch;
  long_press.SetPositionInWidget(center);
  long_press.SetPositionInScreen(screen_pos);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(long_press, ui::LatencyInfo()));
  RunPendingTasks();
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  EXPECT_TRUE(web_view->GetPage()->GetDragController().did_initiate_drag());

  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      std::nullopt, std::nullopt, ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());

  EXPECT_EQ(WebString::FromUtf8(
                base::StringPrintf("dragend:%g,%g:%g,%g", center.x(),
                                   center.y(), screen_pos.x(), screen_pos.y())),
            web_view->MainFrameImpl()->GetDocument().Title());
  EXPECT_FALSE(web_view->GetPage()->GetDragController().did_initiate_drag());
  EXPECT_EQ(std::nullopt,
            web_view->GetPage()->GetDragController().drag_pointer_id());
  EXPECT_FALSE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 1);
}

TEST_F(WebViewTest, DragSourceEndedAtWithoutCoordinatesAfterSubframeMouseDrag) {
  base::HistogramTester histogram_tester;
  WebViewImpl* web_view = web_view_helper_.Initialize();
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<body style='margin: 0'>"
      "<iframe style='margin-left: 50px; margin-top: 40px; width: 300px; "
      "height: 200px; border: 0'></iframe></body>",
      url_test_helpers::ToKURL("http://example.com/"));

  WebLocalFrameImpl* subframe =
      To<WebLocalFrameImpl>(web_view->MainFrame()->FirstChild());
  frame_test_helpers::LoadHTMLString(
      subframe,
      "<body style='margin: 0'>"
      "<div id='target' draggable='true' style='width: 100px; height: 100px'>"
      "drag</div>"
      "<script>"
      "  var target = document.getElementById('target');"
      "  target.addEventListener('dragstart', function(e) {"
      "    document.title = 'subframe-dragstart';"
      "    e.dataTransfer.setData('text', 'hello');"
      "  });"
      "  target.addEventListener('dragend', function(e) {"
      "    document.title = 'subframe-dragend:' + e.clientX + ',' + e.clientY +"
      "        ':' + e.screenX + ',' + e.screenY;"
      "  });"
      "</script></body>",
      url_test_helpers::ToKURL("http://example.com/iframe.html"));

  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebMouseEvent mouse_down(WebInputEvent::Type::kMouseDown, gfx::PointF(80, 70),
                           gfx::PointF(180, 170),
                           WebPointerProperties::Button::kLeft, 1,
                           WebInputEvent::Modifiers::kLeftButtonDown,
                           WebInputEvent::GetStaticTimeStampForTests());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_down, ui::LatencyInfo()));

  WebMouseEvent mouse_move(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(100, 85), gfx::PointF(200, 185),
                           WebPointerProperties::Button::kLeft, 1,
                           WebInputEvent::Modifiers::kLeftButtonDown,
                           WebInputEvent::GetStaticTimeStampForTests());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_move, ui::LatencyInfo()));

  EXPECT_EQ("subframe-dragstart", subframe->GetDocument().Title());
  EXPECT_TRUE(web_view->GetPage()->GetDragController().did_initiate_drag());

  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      std::nullopt, std::nullopt, ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());

  EXPECT_EQ("subframe-dragend:50,45:200,185", subframe->GetDocument().Title());
  EXPECT_FALSE(web_view->GetPage()->GetDragController().did_initiate_drag());
  EXPECT_EQ(std::nullopt,
            web_view->GetPage()->GetDragController().drag_pointer_id());
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 1);
}

TEST_P(WebViewTestTouchDragEndContextMenuWithPointerType,
       ContextMenuOnLinkAndImageLongPress) {
  ScopedTouchDragAndContextMenuForTest touch_drag_and_context_menu(false);
  RegisterMockedHttpURLLoad("long_press_links_and_images.html");

  url_test_helpers::RegisterMockedURLLoad(
      ToKURL("http://www.test.com/foo.png"),
      test::CoreTestDataPath("white-1x1.png"));
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_links_and_images.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  const bool set_touch_drag_end_context_menu = std::get<0>(GetParam());
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(
      set_touch_drag_end_context_menu);
  web_view->GetPage()->GetFocusController().SetActive(true);
  web_view->GetPage()->GetFocusController().SetFocused(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString anchor_tag_id = WebString("anchorTag");
  WebString image_tag_id = WebString("imageTag");
  const WebPointerProperties::PointerType primary_pointer_type(
      std::get<1>(GetParam()));

  EXPECT_TRUE(
      SimulateGestureAtElementById(WebInputEvent::Type::kGestureLongPress,
                                   anchor_tag_id, primary_pointer_type));
  if (set_touch_drag_end_context_menu) {
    EXPECT_EQ("dragstart@a,", web_view->MainFrameImpl()->GetDocument().Title());
    const Element* element = static_cast<Element*>(
        web_view_helper_.LocalMainFrame()->GetDocument().GetElementById(
            anchor_tag_id));
    const gfx::PointF center = GetElementCenterPoint(element);
    web_view->MainFrameViewWidget()->DragSourceEndedAt(
        center, center, ui::mojom::blink::DragOperation::kNone,
        base::DoNothing());
    EXPECT_EQ("dragstart@a,contextmenu@a,",
              web_view->MainFrameImpl()->GetDocument().Title());
  } else {
    EXPECT_EQ("contextmenu@a,",
              web_view->MainFrameImpl()->GetDocument().Title());
  }

  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, image_tag_id));
  if (set_touch_drag_end_context_menu) {
    EXPECT_EQ("dragstart@a,contextmenu@a,dragstart@img,",
              web_view->MainFrameImpl()->GetDocument().Title());
    const Element* element = static_cast<Element*>(
        web_view_helper_.LocalMainFrame()->GetDocument().GetElementById(
            image_tag_id));
    const gfx::PointF center = GetElementCenterPoint(element);
    web_view->MainFrameViewWidget()->DragSourceEndedAt(
        center, center, ui::mojom::blink::DragOperation::kNone,
        base::DoNothing());
    EXPECT_EQ("dragstart@a,contextmenu@a,dragstart@img,contextmenu@img,",
              web_view->MainFrameImpl()->GetDocument().Title());
  } else {
    EXPECT_EQ("contextmenu@a,contextmenu@img,",
              web_view->MainFrameImpl()->GetDocument().Title());
  }
}

TEST_P(WebViewTestWithPointerType, ContextMenuAndDragOnImageLongPress) {
  ScopedTouchDragOnShortPressForTest touch_drag_on_short_press(true);
  ScopedTouchDragAndDropForTest touch_drag_and_drop(true);
  RegisterMockedHttpURLLoad("long_press_links_and_images.html");

  url_test_helpers::RegisterMockedURLLoad(
      ToKURL("http://www.test.com/foo.png"),
      test::CoreTestDataPath("white-1x1.png"));
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_links_and_images.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetModalContextMenu(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString image_tag_id = WebString("imageTag");
  const WebPointerProperties::PointerType primary_pointer_type(GetParam());

  EXPECT_TRUE(
      SimulateGestureAtElementById(WebInputEvent::Type::kGestureShortPress,
                                   image_tag_id, primary_pointer_type));
  EXPECT_EQ("dragstart@img,",
            web_view->MainFrameImpl()->GetDocument().Title().Ascii());
  EXPECT_TRUE(
      SimulateGestureAtElementById(WebInputEvent::Type::kGestureLongPress,
                                   image_tag_id, primary_pointer_type));
  EXPECT_EQ("dragstart@img,contextmenu@img,",
            web_view->MainFrameImpl()->GetDocument().Title().Ascii());
}

TEST_P(WebViewTestWithPointerType, ContextMenuAndDragOnLinkLongPress) {
  ScopedTouchDragAndDropForTest touch_drag_and_drop(true);
  ScopedTouchDragOnShortPressForTest touch_drag_on_short_press(true);

  RegisterMockedHttpURLLoad("long_press_links_and_images.html");

  url_test_helpers::RegisterMockedURLLoad(
      ToKURL("http://www.test.com/foo.png"),
      test::CoreTestDataPath("white-1x1.png"));
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_links_and_images.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetModalContextMenu(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString anchor_tag_id = WebString("anchorTag");
  const WebPointerProperties::PointerType primary_pointer_type(GetParam());

  EXPECT_TRUE(
      SimulateGestureAtElementById(WebInputEvent::Type::kGestureShortPress,
                                   anchor_tag_id, primary_pointer_type));
  EXPECT_EQ("dragstart@a,",
            web_view->MainFrameImpl()->GetDocument().Title().Ascii());
  EXPECT_TRUE(
      SimulateGestureAtElementById(WebInputEvent::Type::kGestureLongPress,
                                   anchor_tag_id, primary_pointer_type));
  EXPECT_EQ("dragstart@a,contextmenu@a,",
            web_view->MainFrameImpl()->GetDocument().Title().Ascii());
}

TEST_F(WebViewTest, LongPressEmptyEditableSelection) {
  RegisterMockedHttpURLLoad("long_press_empty_editable_selection.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_empty_editable_selection.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(10, 10));

  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
}

TEST_F(WebViewTest, LongPressEmptyNonEditableSelection) {
  RegisterMockedHttpURLLoad("long_press_image.html");

  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "long_press_image.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 500));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(300, 300));
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();

  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
  EXPECT_TRUE(frame->SelectionAsText().IsEmpty());
}

TEST_F(WebViewTest, LongPressSelection) {
  RegisterMockedHttpURLLoad("longpress_selection.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "longpress_selection.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString target = WebString("target");
  WebString onselectstartfalse = WebString("onselectstartfalse");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();

  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, onselectstartfalse));
  EXPECT_EQ("", frame->SelectionAsText().Utf8());
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target));
  EXPECT_EQ("testword", frame->SelectionAsText().Utf8());
}

TEST_F(WebViewTest, DoublePressSelection) {
  ScopedTouchTextEditingRedesignForTest touch_text_editing_redesign(true);
  RegisterMockedHttpURLLoad("double_press_selection.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "double_press_selection.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString target = WebString("target");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();

  // Double press should select nearest word.
  EXPECT_TRUE(SimulateTapEventAtElementById(
      WebInputEvent::Type::kGestureTapDown, 1, target));
  EXPECT_TRUE(SimulateTapEventAtElementById(WebInputEvent::Type::kGestureTap, 1,
                                            target));
  EXPECT_TRUE(SimulateTapEventAtElementById(
      WebInputEvent::Type::kGestureTapDown, 2, target));
  EXPECT_EQ("selection", frame->SelectionAsText().Utf8());

  // Releasing double tap should keep the selection.
  EXPECT_TRUE(SimulateTapEventAtElementById(WebInputEvent::Type::kGestureTap, 2,
                                            target));
  EXPECT_EQ("selection", frame->SelectionAsText().Utf8());
}

TEST_F(WebViewTest, DoublePressSelectionOnSelectStartFalse) {
  ScopedTouchTextEditingRedesignForTest touch_text_editing_redesign(true);
  RegisterMockedHttpURLLoad("double_press_selection.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "double_press_selection.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString onselectstartfalse = WebString("onselectstartfalse");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();

  // Should not select anything when onselectstart is false.
  EXPECT_TRUE(SimulateTapEventAtElementById(
      WebInputEvent::Type::kGestureTapDown, 1, onselectstartfalse));
  EXPECT_TRUE(SimulateTapEventAtElementById(WebInputEvent::Type::kGestureTap, 1,
                                            onselectstartfalse));
  EXPECT_TRUE(SimulateTapEventAtElementById(
      WebInputEvent::Type::kGestureTapDown, 2, onselectstartfalse));
  EXPECT_EQ("", frame->SelectionAsText().Utf8());
  EXPECT_TRUE(SimulateTapEventAtElementById(WebInputEvent::Type::kGestureTap, 2,
                                            onselectstartfalse));
  EXPECT_EQ("", frame->SelectionAsText().Utf8());
}

TEST_F(WebViewTest, DoublePressSelectionPreventDefaultMouseDown) {
  ScopedTouchTextEditingRedesignForTest touch_text_editing_redesign(true);
  RegisterMockedHttpURLLoad("double_press_selection.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "double_press_selection.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  web_view->MainFrameImpl()->ExecuteScript(
      WebScriptSource("document.getElementById('targetdiv').addEventListener("
                      "'mousedown', function(e) { e.preventDefault();});"));

  WebString target = WebString("target");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();

  // Double press should not select anything.
  EXPECT_TRUE(SimulateTapEventAtElementById(
      WebInputEvent::Type::kGestureTapDown, 1, target));
  EXPECT_TRUE(SimulateTapEventAtElementById(WebInputEvent::Type::kGestureTap, 1,
                                            target));
  EXPECT_TRUE(SimulateTapEventAtElementById(
      WebInputEvent::Type::kGestureTapDown, 2, target));
  EXPECT_EQ("", frame->SelectionAsText().Utf8());

  // Releasing double tap also should not select anything.
  EXPECT_TRUE(SimulateTapEventAtElementById(WebInputEvent::Type::kGestureTap, 2,
                                            target));
  EXPECT_EQ("", frame->SelectionAsText().Utf8());
}

TEST_F(WebViewTest, FinishComposingTextDoesNotDismissHandles) {
  RegisterMockedHttpURLLoad("longpress_selection.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "longpress_selection.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString target = WebString("target");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  web_view->SetIsActive(true);
  web_view->SetPageFocus(true);
  WebInputMethodController* active_input_method_controller =
      frame->FrameWidget()->GetActiveWebInputMethodController();
  EXPECT_TRUE(
      SimulateGestureAtElementById(WebInputEvent::Type::kGestureTap, target));
  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  frame->SetEditableSelectionOffsets(8, 8);
  EXPECT_TRUE(active_input_method_controller->SetComposition(
      "12345", empty_ime_text_spans, WebRange(), 8, 13));
  EXPECT_TRUE(frame->GetFrame()->GetInputMethodController().HasComposition());
  EXPECT_EQ("", frame->SelectionAsText().Utf8());
  EXPECT_FALSE(frame->GetFrame()->Selection().IsHandleVisible());
  EXPECT_TRUE(frame->GetFrame()->GetInputMethodController().HasComposition());

  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target));
  EXPECT_EQ("testword12345", frame->SelectionAsText().Utf8());
  EXPECT_TRUE(frame->GetFrame()->Selection().IsHandleVisible());
  EXPECT_TRUE(frame->GetFrame()->GetInputMethodController().HasComposition());

  // Check that finishComposingText(KeepSelection) does not dismiss handles.
  active_input_method_controller->FinishComposingText(
      WebInputMethodController::kKeepSelection);
  EXPECT_TRUE(frame->GetFrame()->Selection().IsHandleVisible());
}

#if !BUILDFLAG(IS_MAC)
TEST_F(WebViewTest, TouchDoesntSelectEmptyTextarea) {
  RegisterMockedHttpURLLoad("longpress_textarea.html");

  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "longpress_textarea.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString blanklinestextbox = WebString("blanklinestextbox");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();

  // Long-press on carriage returns.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, blanklinestextbox));
  EXPECT_TRUE(frame->SelectionAsText().IsEmpty());

  // Double-tap on carriage returns.
  WebGestureEvent event(WebInputEvent::Type::kGestureTap,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(100, 25));
  event.data.tap.tap_count = 2;

  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(event, ui::LatencyInfo()));
  EXPECT_TRUE(frame->SelectionAsText().IsEmpty());

  auto* text_area_element = To<HTMLTextAreaElement>(static_cast<Node*>(
      web_view->MainFrameImpl()->GetDocument().GetElementById(
          blanklinestextbox)));
  text_area_element->SetValue("hello");

  // Long-press past last word of textbox.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, blanklinestextbox));
  EXPECT_TRUE(frame->SelectionAsText().IsEmpty());

  // Double-tap past last word of textbox.
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(event, ui::LatencyInfo()));
  EXPECT_TRUE(frame->SelectionAsText().IsEmpty());
}
#endif

TEST_F(WebViewTest, LongPressImageTextarea) {
  RegisterMockedHttpURLLoad("longpress_image_contenteditable.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "longpress_image_contenteditable.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString image = WebString("purpleimage");

  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, image));
  WebRange range = web_view->MainFrameImpl()
                       ->GetInputMethodController()
                       ->GetSelectionOffsets();
  EXPECT_FALSE(range.IsNull());
  EXPECT_EQ(0, range.StartOffset());
  EXPECT_EQ(1, range.length());
}

TEST_F(WebViewTest, BlinkCaretAfterLongPress) {
  RegisterMockedHttpURLLoad("blink_caret_on_typing_after_long_press.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "blink_caret_on_typing_after_long_press.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(640, 480));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebString target = WebString("target");
  WebLocalFrameImpl* main_frame = web_view->MainFrameImpl();

  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target));
  EXPECT_FALSE(main_frame->GetFrame()->Selection().IsCaretBlinkingSuspended());
}

TEST_F(WebViewTest, BlinkCaretOnClosingContextMenu) {
  RegisterMockedHttpURLLoad("form.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "form.html");

  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);
  RunPendingTasks();

  // We suspend caret blinking when pressing with mouse right button.
  // Note that we do not send MouseUp event here since it will be consumed
  // by the context menu once it shows up.
  WebMouseEvent mouse_event(WebInputEvent::Type::kMouseDown,
                            WebInputEvent::kNoModifiers,
                            WebInputEvent::GetStaticTimeStampForTests());

  mouse_event.button = WebMouseEvent::Button::kRight;
  mouse_event.SetPositionInWidget(1, 1);
  mouse_event.click_count = 1;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
  RunPendingTasks();

  WebLocalFrameImpl* main_frame = web_view->MainFrameImpl();
  EXPECT_TRUE(main_frame->GetFrame()->Selection().IsCaretBlinkingSuspended());

  // Caret blinking is still suspended after showing context menu.
  web_view->MainFrameImpl()->LocalRootFrameWidget()->ShowContextMenu(
      ui::mojom::blink::MenuSourceType::kMouse,
      web_view->MainFrameImpl()->GetPositionInViewportForTesting());

  EXPECT_TRUE(main_frame->GetFrame()->Selection().IsCaretBlinkingSuspended());

  // Caret blinking will be resumed only after context menu is closed.
  web_view->DidCloseContextMenu();

  EXPECT_FALSE(main_frame->GetFrame()->Selection().IsCaretBlinkingSuspended());
}

TEST_F(WebViewTest, SelectionOnReadOnlyInput) {
  RegisterMockedHttpURLLoad("selection_readonly.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "selection_readonly.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(640, 480));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  std::string test_word = "This text should be selected.";

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  EXPECT_EQ(test_word, frame->SelectionAsText().Utf8());

  WebRange range = web_view->MainFrameImpl()
                       ->GetInputMethodController()
                       ->GetSelectionOffsets();
  EXPECT_FALSE(range.IsNull());
  EXPECT_EQ(0, range.StartOffset());
  EXPECT_EQ(static_cast<int>(test_word.length()), range.length());
}

TEST_F(WebViewTest, KeyDownScrollsHandled) {
  RegisterMockedHttpURLLoad("content-width-1000.html");

  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "content-width-1000.html");
  web_view->MainFrameViewWidget()->Resize(gfx::Size(100, 100));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebKeyboardEvent key_event(WebInputEvent::Type::kRawKeyDown,
                             WebInputEvent::kNoModifiers,
                             WebInputEvent::GetStaticTimeStampForTests());

  // RawKeyDown pagedown should be handled.
  key_event.windows_key_code = VKEY_NEXT;
  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  // Coalesced KeyDown arrow-down should be handled.
  key_event.windows_key_code = VKEY_DOWN;
  key_event.SetType(WebInputEvent::Type::kKeyDown);
  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  // Ctrl-Home should be handled...
  key_event.windows_key_code = VKEY_HOME;
  key_event.SetModifiers(WebInputEvent::kControlKey);
  key_event.SetType(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  // But Ctrl-Down should not.
  key_event.windows_key_code = VKEY_DOWN;
  key_event.SetModifiers(WebInputEvent::kControlKey);
  key_event.SetType(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  // Shift, meta, and alt should not be handled.
  key_event.windows_key_code = VKEY_NEXT;
  key_event.SetModifiers(WebInputEvent::kShiftKey);
  key_event.SetType(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  key_event.windows_key_code = VKEY_NEXT;
  key_event.SetModifiers(WebInputEvent::kMetaKey);
  key_event.SetType(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  key_event.windows_key_code = VKEY_NEXT;
  key_event.SetModifiers(WebInputEvent::kAltKey);
  key_event.SetType(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  // System-key labeled Alt-Down (as in Windows) should do nothing,
  // but non-system-key labeled Alt-Down (as in Mac) should be handled
  // as a page-down.
  key_event.windows_key_code = VKEY_DOWN;
  key_event.SetModifiers(WebInputEvent::kAltKey);
  key_event.is_system_key = true;
  key_event.SetType(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  key_event.windows_key_code = VKEY_DOWN;
  key_event.SetModifiers(WebInputEvent::kAltKey);
  key_event.is_system_key = false;
  key_event.SetType(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(key_event, ui::LatencyInfo())));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));
}

class MiddleClickAutoscrollWebFrameWidget
    : public frame_test_helpers::TestWebFrameWidget {
 public:
  template <typename... Args>
  explicit MiddleClickAutoscrollWebFrameWidget(Args&&... args)
      : frame_test_helpers::TestWebFrameWidget(std::forward<Args>(args)...) {}

  // FrameWidget overrides:
  void DidChangeCursor(const ui::Cursor& cursor) override {
    last_cursor_type_ = cursor.type();
  }

  ui::mojom::blink::CursorType GetLastCursorType() const {
    return last_cursor_type_;
  }

 private:
  ui::mojom::blink::CursorType last_cursor_type_ =
      ui::mojom::blink::CursorType::kPointer;
};

class MiddleClickWebViewTest : public WebViewTest {
 public:
  MiddleClickWebViewTest()
      : WebViewTest(blink::BindRepeating(
            &frame_test_helpers::WebViewHelper::CreateTestWebFrameWidget<
                MiddleClickAutoscrollWebFrameWidget>)) {}
};

TEST_F(MiddleClickWebViewTest, MiddleClickAutoscrollCursor) {
  ScopedMiddleClickAutoscrollForTest middle_click_autoscroll(true);
  RegisterMockedHttpURLLoad("content-width-1000.html");

  // We will be changing the size of the page to test each of the panning
  // cursor variations. For reference, content-width-1000.html is 1000px wide
  // and 2000px tall.
  // 1. 100 x 100 - The page will be scrollable in both x and y directions, so
  //      we expect to see the cursor with arrows in all four directions.
  // 2. 1010 x 100 - The page will be scrollable in the y direction, but not x,
  //      so we expect to see the cursor with only the vertical arrows.
  // 3. 100 x 2010 - The page will be scrollable in the x direction, but not y,
  //      so we expect to see the cursor with only the horizontal arrows.
  struct CursorTests {
    int resize_width;
    int resize_height;
    ui::mojom::blink::CursorType expected_cursor;
  } cursor_tests[] = {{100, 100, MiddlePanningCursor().type()},
                      {1010, 100, MiddlePanningVerticalCursor().type()},
                      {100, 2010, MiddlePanningHorizontalCursor().type()}};

  for (const CursorTests current_test : cursor_tests) {
    WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
        base_url_ + "content-width-1000.html", nullptr, nullptr);
    web_view->MainFrameWidget()->Resize(
        gfx::Size(current_test.resize_width, current_test.resize_height));
    UpdateAllLifecyclePhases();
    RunPendingTasks();

    MiddleClickAutoscrollWebFrameWidget* widget =
        static_cast<MiddleClickAutoscrollWebFrameWidget*>(
            web_view_helper_.GetMainFrameWidget());
    LocalFrame* local_frame =
        To<WebLocalFrameImpl>(web_view->MainFrame())->GetFrame();

    // Setup a mock clipboard.  On linux, middle click can paste from the
    // clipboard, so the input handler below will access the clipboard.
    PageTestBase::MockClipboardHostProvider mock_clip_host_provider(
        local_frame->GetBrowserInterfaceBroker());

    WebMouseEvent mouse_event(WebInputEvent::Type::kMouseDown,
                              WebInputEvent::kNoModifiers,
                              WebInputEvent::GetStaticTimeStampForTests());
    mouse_event.button = WebMouseEvent::Button::kMiddle;
    mouse_event.SetPositionInWidget(1, 1);
    mouse_event.click_count = 1;

    // Start middle-click autoscroll.
    web_view->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
    mouse_event.SetType(WebInputEvent::Type::kMouseUp);
    web_view->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));

    EXPECT_EQ(current_test.expected_cursor, widget->GetLastCursorType());

    // Even if a plugin tries to change the cursor type, that should be ignored
    // during middle-click autoscroll.
    web_view->GetChromeClient().SetCursorForPlugin(PointerCursor(),
                                                   local_frame);
    EXPECT_EQ(current_test.expected_cursor, widget->GetLastCursorType());

    // End middle-click autoscroll.
    mouse_event.SetType(WebInputEvent::Type::kMouseDown);
    web_view->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
    mouse_event.SetType(WebInputEvent::Type::kMouseUp);
    web_view->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));

    web_view->GetChromeClient().SetCursorForPlugin(IBeamCursor(), local_frame);
    EXPECT_EQ(IBeamCursor().type(), widget->GetLastCursorType());
  }

  // Explicitly reset to break dependency on locally scoped client.
  web_view_helper_.Reset();
}

TEST_F(MiddleClickWebViewTest,
       MiddleClickAutoscrollPreservesEditablePasteOnUnix) {
  ScopedMiddleClickAutoscrollForTest middle_click_autoscroll(true);

  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameWidget()->Resize(gfx::Size(400, 400));

  web_view->GetPage()->GetSettings().SetEditingBehaviorType(
      mojom::EditingBehavior::kEditingUnixBehavior);
  web_view->GetPage()->GetSettings().SetMiddleClickPasteAllowed(true);

  LocalFrame* local_frame =
      To<WebLocalFrameImpl>(web_view->MainFrame())->GetFrame();
  PageTestBase::MockClipboardHostProvider mock_clip_host_provider(
      local_frame->GetBrowserInterfaceBroker());

  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<!DOCTYPE html>"
      "<style>"
      "  body { margin: 0; width: 1000px; height: 2000px; }"
      "  input, textarea, div, a {"
      "    box-sizing: border-box;"
      "    margin: 0;"
      "  }"
      "</style>"
      "<input id='input' value='hello' style='display:block; width:200px; "
      "height:40px;'>"
      "<textarea id='textarea' style='display:block; width:200px; "
      "height:40px;'>world</textarea>"
      "<div id='editable' contenteditable='true' style='width:200px; "
      "height:40px;'>edit</div>"
      "<div id='plain' style='width:200px; height:100px;'>plain</div>",
      url_test_helpers::ToKURL("http://example.com/"));

  UpdateAllLifecyclePhases();
  RunPendingTasks();

  MiddleClickAutoscrollWebFrameWidget* widget =
      static_cast<MiddleClickAutoscrollWebFrameWidget*>(
          web_view_helper_.GetMainFrameWidget());

  auto middle_click = [&](int x, int y) {
    WebMouseEvent mouse_down(WebInputEvent::Type::kMouseDown,
                             WebInputEvent::kNoModifiers,
                             WebInputEvent::GetStaticTimeStampForTests());
    mouse_down.button = WebMouseEvent::Button::kMiddle;
    mouse_down.SetPositionInWidget(x, y);
    mouse_down.click_count = 1;
    web_view->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(mouse_down, ui::LatencyInfo()));

    WebMouseEvent mouse_up(WebInputEvent::Type::kMouseUp,
                           WebInputEvent::kNoModifiers,
                           WebInputEvent::GetStaticTimeStampForTests());
    mouse_up.button = WebMouseEvent::Button::kMiddle;
    mouse_up.SetPositionInWidget(x, y);
    mouse_up.click_count = 1;
    web_view->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(mouse_up, ui::LatencyInfo()));
  };

  // Clicking an <input> should not start autoscroll.
  middle_click(20, 20);
  EXPECT_FALSE(web_view->GetPage()
                   ->GetAutoscrollController()
                   .MiddleClickAutoscrollInProgress());

  // Clicking a <textarea> should not start autoscroll.
  middle_click(20, 60);
  EXPECT_FALSE(web_view->GetPage()
                   ->GetAutoscrollController()
                   .MiddleClickAutoscrollInProgress());

  // Clicking a contenteditable element should not start autoscroll.
  middle_click(20, 100);
  EXPECT_FALSE(web_view->GetPage()
                   ->GetAutoscrollController()
                   .MiddleClickAutoscrollInProgress());

  // Clicking plain non-editable scrollable content should start autoscroll.
  middle_click(20, 140);
  EXPECT_TRUE(web_view->GetPage()
                  ->GetAutoscrollController()
                  .MiddleClickAutoscrollInProgress());
  EXPECT_EQ(MiddlePanningCursor().type(), widget->GetLastCursorType());

  // Stop autoscroll before tearing down helper.
  web_view->GetPage()->GetAutoscrollController().StopAutoscroll();
  web_view_helper_.Reset();
}

#if BUILDFLAG(IS_LINUX)
TEST_F(MiddleClickWebViewTest, MiddleClickAutoscrollFeatureFlagOnLinux) {
  RuntimeEnabledFeatures::Backup backup;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kMiddleClickAutoscroll);

  frame_test_helpers::WebViewHelper helper;
  WebViewImpl* web_view = helper.Initialize();
  web_pref::WebPreferences prefs;
  WebView::ApplyWebPreferences(prefs, web_view);
  EXPECT_TRUE(RuntimeEnabledFeatures::MiddleClickAutoscrollEnabled());
  helper.Reset();
  backup.Restore();
}
#endif  // BUILDFLAG(IS_LINUX)

TEST_F(WebViewTest, ShowPressOnTransformedLink) {
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl = web_view_helper.Initialize();
  web_view_impl->GetPage()
      ->GetSettings()
      .SetPreferCompositingToLCDTextForTesting(true);

  int page_width = 640;
  int page_height = 480;
  web_view_impl->MainFrameViewWidget()->Resize(
      gfx::Size(page_width, page_height));

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view_impl->MainFrameImpl(),
      "<a href='http://www.test.com' style='position: absolute; left: 20px; "
      "top: 20px; width: 200px; transform:translateZ(0);'>A link to "
      "highlight</a>",
      base_url);

  WebGestureEvent event(WebInputEvent::Type::kGestureShowPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(20, 20));

  // Just make sure we don't hit any asserts.
  web_view_impl->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(event, ui::LatencyInfo()));
}

class MockAutofillClient : public WebAutofillClient {
 public:
  MockAutofillClient() = default;

  ~MockAutofillClient() override = default;

  void TextFieldValueChanged(const WebFormControlElement&) override {
    ++text_changes_;
  }
  void UserGestureObserved() override { ++user_gesture_notifications_count_; }

  void ClearChangeCounts() { text_changes_ = 0; }

  int TextChanges() { return text_changes_; }
  int GetUserGestureNotificationsCount() {
    return user_gesture_notifications_count_;
  }

 private:
  int text_changes_ = 0;
  int user_gesture_notifications_count_ = 0;
};

TEST_F(WebViewTest, LosingFocusDoesNotTriggerAutofillTextChange) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  MockAutofillClient client;
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetAutofillClient(&client);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  // Set up a composition that needs to be committed.
  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  frame->SetEditableSelectionOffsets(4, 10);
  frame->SetCompositionFromExistingText(8, 12, empty_ime_text_spans);
  WebTextInputInfo info = frame->GetInputMethodController()->TextInputInfo();
  EXPECT_EQ(4, info.selection_start);
  EXPECT_EQ(10, info.selection_end);
  EXPECT_EQ(8, info.composition_start);
  EXPECT_EQ(12, info.composition_end);

  // Clear the focus and track that the subsequent composition commit does not
  // trigger a text changed notification for autofill.
  client.ClearChangeCounts();
  web_view->MainFrameWidget()->SetFocus(false);
  EXPECT_EQ(0, client.TextChanges());

  frame->SetAutofillClient(nullptr);
}

static void VerifySelectionAndComposition(WebViewImpl* web_view,
                                          int selection_start,
                                          int selection_end,
                                          int composition_start,
                                          int composition_end,
                                          const char* fail_message) {
  WebTextInputInfo info =
      web_view->MainFrameImpl()->GetInputMethodController()->TextInputInfo();
  EXPECT_EQ(selection_start, info.selection_start) << fail_message;
  EXPECT_EQ(selection_end, info.selection_end) << fail_message;
  EXPECT_EQ(composition_start, info.composition_start) << fail_message;
  EXPECT_EQ(composition_end, info.composition_end) << fail_message;
}

TEST_F(WebViewTest, CompositionNotCancelledByBackspace) {
  RegisterMockedHttpURLLoad("composition_not_cancelled_by_backspace.html");
  MockAutofillClient client;
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "composition_not_cancelled_by_backspace.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetAutofillClient(&client);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  // Test both input elements.
  for (int i = 0; i < 2; ++i) {
    // Select composition and do sanity check.
    std::vector<ui::ImeTextSpan> empty_ime_text_spans;
    frame->SetEditableSelectionOffsets(6, 6);
    WebInputMethodController* active_input_method_controller =
        frame->FrameWidget()->GetActiveWebInputMethodController();
    EXPECT_TRUE(active_input_method_controller->SetComposition(
        "fghij", empty_ime_text_spans, WebRange(), 0, 5));
    frame->SetEditableSelectionOffsets(11, 11);
    VerifySelectionAndComposition(web_view, 11, 11, 6, 11, "initial case");

    // Press Backspace and verify composition didn't get cancelled. This is to
    // verify the fix for crbug.com/429916.
    WebKeyboardEvent key_event(WebInputEvent::Type::kRawKeyDown,
                               WebInputEvent::kNoModifiers,
                               WebInputEvent::GetStaticTimeStampForTests());
    key_event.dom_key = ui::DomKey::BACKSPACE;
    key_event.windows_key_code = VKEY_BACK;
    web_view->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

    frame->SetEditableSelectionOffsets(6, 6);
    EXPECT_TRUE(active_input_method_controller->SetComposition(
        "fghi", empty_ime_text_spans, WebRange(), 0, 4));
    frame->SetEditableSelectionOffsets(10, 10);
    VerifySelectionAndComposition(web_view, 10, 10, 6, 10,
                                  "after pressing Backspace");

    key_event.SetType(WebInputEvent::Type::kKeyUp);
    web_view->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

    web_view->AdvanceFocus(false);
  }

  frame->SetAutofillClient(nullptr);
}

TEST_F(WebViewTest, FinishComposingTextDoesntTriggerAutofillTextChange) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  MockAutofillClient client;
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetAutofillClient(&client);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  WebDocument document = web_view->MainFrameImpl()->GetDocument();
  auto* form = To<HTMLFormControlElement>(
      static_cast<Element*>(document.GetElementById("sample")));

  WebInputMethodController* active_input_method_controller =
      frame->FrameWidget()->GetActiveWebInputMethodController();
  // Set up a composition that needs to be committed.
  std::string composition_text("testingtext");

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;
  active_input_method_controller->SetComposition(
      WebString::FromUtf8(composition_text), empty_ime_text_spans, WebRange(),
      0, static_cast<int>(composition_text.length()));

  WebTextInputInfo info = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(0, info.selection_start);
  EXPECT_EQ((int)composition_text.length(), info.selection_end);
  EXPECT_EQ(0, info.composition_start);
  EXPECT_EQ((int)composition_text.length(), info.composition_end);

  form->SetAutofillState(blink::WebAutofillState::kAutofilled);
  client.ClearChangeCounts();

  active_input_method_controller->FinishComposingText(
      WebInputMethodController::kKeepSelection);
  EXPECT_EQ(0, client.TextChanges());

  EXPECT_TRUE(form->IsAutofilled());

  frame->SetAutofillClient(nullptr);
}

TEST_F(WebViewTest,
       SetCompositionFromExistingTextDoesntTriggerAutofillTextChange) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  MockAutofillClient client;
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetAutofillClient(&client);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;

  client.ClearChangeCounts();
  frame->SetCompositionFromExistingText(8, 12, empty_ime_text_spans);

  WebTextInputInfo info = frame->GetInputMethodController()->TextInputInfo();
  EXPECT_EQ("0123456789abcdefghijklmnopqrstuvwxyz", info.value.Utf8());
  EXPECT_EQ(8, info.composition_start);
  EXPECT_EQ(12, info.composition_end);

  EXPECT_EQ(0, client.TextChanges());

  WebDocument document = web_view->MainFrameImpl()->GetDocument();
  EXPECT_EQ(WebString("none"),
            document.GetElementById("inputEvent").FirstChild().NodeValue());

  frame->SetAutofillClient(nullptr);
}

class ViewCreatingWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  // WebLocalFrameClient overrides.
  WebView* CreateNewWindow(
      const WebURLRequest&,
      const WebWindowFeatures&,
      const WebString& name,
      const gfx::Rect& requested_screen_rect,
      WebNavigationPolicy,
      network::mojom::blink::WebSandboxFlags,
      const SessionStorageNamespaceId&,
      bool& consumed_user_gesture,
      const std::optional<WebPictureInPictureWindowOptions>&,
      const WebURL&) override {
    return web_view_helper_.InitializeWithOpener(Frame());
  }
  WebView* CreatedWebView() const { return web_view_helper_.GetWebView(); }

 private:
  frame_test_helpers::WebViewHelper web_view_helper_;
};

class ViewCreatingWebViewClient : public WebViewClient {
 public:
  ViewCreatingWebViewClient() = default;

  void DidFocus() override { did_focus_called_ = true; }

  bool DidFocusCalled() const { return did_focus_called_; }

 private:
  bool did_focus_called_ = false;
};

TEST_F(WebViewTest, DoNotFocusCurrentFrameOnNavigateFromLocalFrame) {
  ViewCreatingWebFrameClient frame_client;
  ViewCreatingWebViewClient client;
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl =
      web_view_helper.Initialize(&frame_client, &client);

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view_impl->MainFrameImpl(),
      "<html><body><iframe src=\"about:blank\"></iframe></body></html>",
      base_url);

  // Make a request from a local frame.
  WebURLRequest web_url_request_with_target_start(KURL("about:blank"));
  LocalFrame* local_frame =
      To<WebLocalFrameImpl>(web_view_impl->MainFrame()->FirstChild())
          ->GetFrame();
  FrameLoadRequest request_with_target_start(
      local_frame->DomWindow(),
      web_url_request_with_target_start.ToResourceRequest());
  local_frame->Tree().FindOrCreateFrameForNavigation(request_with_target_start,
                                                     AtomicString("_top"));
  EXPECT_FALSE(client.DidFocusCalled());

  web_view_helper.Reset();  // Remove dependency on locally scoped client.
}

TEST_F(WebViewTest, FocusExistingFrameOnNavigate) {
  ViewCreatingWebFrameClient frame_client;
  ViewCreatingWebViewClient client;
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl =
      web_view_helper.Initialize(&frame_client, &client);
  WebLocalFrameImpl* frame = web_view_impl->MainFrameImpl();
  frame->SetName("_start");

  // Make a request that will open a new window
  WebURLRequest web_url_request(KURL("about:blank"));
  FrameLoadRequest request(nullptr, web_url_request.ToResourceRequest());
  To<LocalFrame>(web_view_impl->GetPage()->MainFrame())
      ->Tree()
      .FindOrCreateFrameForNavigation(request, AtomicString("_blank"));
  ASSERT_TRUE(frame_client.CreatedWebView());
  EXPECT_FALSE(client.DidFocusCalled());

  // Make a request from the new window that will navigate the original window.
  // The original window should be focused.
  WebURLRequest web_url_request_with_target_start(KURL("about:blank"));
  FrameLoadRequest request_with_target_start(
      nullptr, web_url_request_with_target_start.ToResourceRequest());
  To<LocalFrame>(static_cast<WebViewImpl*>(frame_client.CreatedWebView())
                     ->GetPage()
                     ->MainFrame())
      ->Tree()
      .FindOrCreateFrameForNavigation(request_with_target_start,
                                      AtomicString("_start"));
  EXPECT_TRUE(client.DidFocusCalled());

  web_view_helper.Reset();  // Remove dependency on locally scoped client.
}

class ViewReusingWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  ViewReusingWebFrameClient() = default;

  // WebLocalFrameClient methods
  WebView* CreateNewWindow(
      const WebURLRequest&,
      const WebWindowFeatures&,
      const WebString& name,
      const gfx::Rect& requested_screen_rect,
      WebNavigationPolicy,
      network::mojom::blink::WebSandboxFlags,
      const SessionStorageNamespaceId&,
      bool& consumed_user_gesture,
      const std::optional<WebPictureInPictureWindowOptions>&,
      const WebURL&) override {
    return web_view_;
  }

  void SetWebView(WebView* view) { web_view_ = view; }

 private:
  raw_ptr<WebView, UnprotectedInRelease | DanglingUntriaged> web_view_ =
      nullptr;
};

TEST_F(WebViewTest,
       ReuseExistingWindowOnCreateViewUsesCorrectNavigationPolicy) {
  ViewReusingWebFrameClient frame_client;
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl = web_view_helper.Initialize(&frame_client);
  frame_client.SetWebView(web_view_impl);
  LocalFrame* frame = To<LocalFrame>(web_view_impl->GetPage()->MainFrame());

  // Request a new window, but the WebViewClient will decline to and instead
  // return the current window.
  WebURLRequest web_url_request(KURL("about:blank"));
  FrameLoadRequest request(frame->DomWindow(),
                           web_url_request.ToResourceRequest());
  FrameTree::FindResult result = frame->Tree().FindOrCreateFrameForNavigation(
      request, AtomicString("_blank"));
  EXPECT_EQ(frame, result.frame);
  EXPECT_EQ(kNavigationPolicyCurrentTab, request.GetNavigationPolicy());
}

TEST_F(WebViewTest, DispatchesFocusOutFocusInOnViewToggleFocus) {
  RegisterMockedHttpURLLoad("focusout_focusin_events.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "focusout_focusin_events.html");

  web_view->MainFrameWidget()->SetFocus(true);
  web_view->MainFrameWidget()->SetFocus(false);
  web_view->MainFrameWidget()->SetFocus(true);

  WebElement element =
      web_view->MainFrameImpl()->GetDocument().GetElementById("message");
  EXPECT_EQ("focusoutfocusin", element.TextContent());
}

TEST_F(WebViewTest, DispatchesDomFocusOutDomFocusInOnViewToggleFocus) {
  RegisterMockedHttpURLLoad("domfocusout_domfocusin_events.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "domfocusout_domfocusin_events.html");

  web_view->MainFrameWidget()->SetFocus(true);
  web_view->MainFrameWidget()->SetFocus(false);
  web_view->MainFrameWidget()->SetFocus(true);

  WebElement element =
      web_view->MainFrameImpl()->GetDocument().GetElementById("message");
  EXPECT_EQ("DOMFocusOutDOMFocusIn", element.TextContent());
}

static void OpenDateTimeChooser(WebView* web_view,
                                HTMLInputElement* input_element) {
  input_element->Focus();

  WebKeyboardEvent key_event(WebInputEvent::Type::kRawKeyDown,
                             WebInputEvent::kNoModifiers,
                             WebInputEvent::GetStaticTimeStampForTests());
  key_event.dom_key = ui::DomKey::FromCharacter(' ');
  key_event.windows_key_code = VKEY_SPACE;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));
}

// TODO(crbug.com/529822615): Delete this test when the input multiple fields
// flags are removed.
TEST_F(WebViewTest, ChooseValueFromDateTimeChooser) {
  ScopedInputMultipleFieldsUIForTest input_multiple_fields_ui(false);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest
      input_multiple_fields_with_pointer_checks(false);
  std::string url = RegisterMockedHttpURLLoad("date_time_chooser.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(url, nullptr, nullptr);

  Document* document =
      web_view_impl->MainFrameImpl()->GetFrame()->GetDocument();

  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("date")));
  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)->ResponseHandler(true, 0);
  EXPECT_EQ("1970-01-01", input_element->Value());

  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)
      ->ResponseHandler(true, std::numeric_limits<double>::quiet_NaN());
  EXPECT_EQ("", input_element->Value());

  input_element = To<HTMLInputElement>(
      document->getElementById(AtomicString("datetimelocal")));
  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)->ResponseHandler(true, 0);
  EXPECT_EQ("1970-01-01T00:00", input_element->Value());

  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)
      ->ResponseHandler(true, std::numeric_limits<double>::quiet_NaN());
  EXPECT_EQ("", input_element->Value());

  input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("month")));
  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)->ResponseHandler(true, 0);
  EXPECT_EQ("1970-01", input_element->Value());

  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)
      ->ResponseHandler(true, std::numeric_limits<double>::quiet_NaN());
  EXPECT_EQ("", input_element->Value());

  input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("time")));
  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)->ResponseHandler(true, 0);
  EXPECT_EQ("00:00", input_element->Value());

  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)
      ->ResponseHandler(true, std::numeric_limits<double>::quiet_NaN());
  EXPECT_EQ("", input_element->Value());

  input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("week")));
  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)->ResponseHandler(true, 0);
  EXPECT_EQ("1970-W01", input_element->Value());

  OpenDateTimeChooser(web_view_impl, input_element);
  GetExternalDateTimeChooser(web_view_impl)
      ->ResponseHandler(true, std::numeric_limits<double>::quiet_NaN());
  EXPECT_EQ("", input_element->Value());

  // Clear the WebViewClient from the webViewHelper to avoid use-after-free in
  // the WebViewHelper destructor.
  web_view_helper_.Reset();
}

TEST_F(WebViewTest, DispatchesFocusBlurOnViewToggle) {
  RegisterMockedHttpURLLoad("focus_blur_events.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "focus_blur_events.html");

  web_view->MainFrameWidget()->SetFocus(true);
  web_view->MainFrameWidget()->SetFocus(false);
  web_view->MainFrameWidget()->SetFocus(true);

  WebElement element =
      web_view->MainFrameImpl()->GetDocument().GetElementById("message");
  // Expect not to see duplication of events.
  EXPECT_EQ("blurfocus", element.TextContent());
}

class CreateChildCounterFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  CreateChildCounterFrameClient() : count_(0) {}
  WebLocalFrame* CreateChildFrame(
      mojom::blink::TreeScopeType,
      const WebString& name,
      const WebString& unique_name,
      bool is_created_by_script,
      const FramePolicy&,
      const WebFrameOwnerProperties&,
      FrameOwnerElementType,
      WebPolicyContainerBindParams policy_container_bind_params,
      ukm::SourceId document_ukm_source_id,
      FinishChildFrameCreationFn complete_initialization) override;

  int Count() const { return count_; }

 private:
  int count_;
};

WebLocalFrame* CreateChildCounterFrameClient::CreateChildFrame(
    mojom::blink::TreeScopeType scope,
    const WebString& name,
    const WebString& unique_name,
    bool is_created_by_script,
    const FramePolicy& frame_policy,
    const WebFrameOwnerProperties& frame_owner_properties,
    FrameOwnerElementType frame_owner_element_type,
    WebPolicyContainerBindParams policy_container_bind_params,
    ukm::SourceId document_ukm_source_id,
    FinishChildFrameCreationFn complete_initialization) {
  ++count_;
  return TestWebFrameClient::CreateChildFrame(
      scope, name, unique_name, is_created_by_script, frame_policy,
      frame_owner_properties, frame_owner_element_type,
      std::move(policy_container_bind_params), document_ukm_source_id,
      complete_initialization);
}

TEST_F(WebViewTest, ChangeDisplayMode) {
  RegisterMockedHttpURLLoad("display_mode.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "display_mode.html");

  String content = TestWebFrameContentDumper::DumpWebViewAsText(web_view, 21);
  EXPECT_EQ("regular-ui", content);

  web_view->MainFrameImpl()->LocalRootFrameWidget()->SetDisplayMode(
      mojom::blink::DisplayMode::kMinimalUi);
  content = TestWebFrameContentDumper::DumpWebViewAsText(web_view, 21);
  EXPECT_EQ("minimal-ui", content);
  web_view_helper_.Reset();
}

TEST_F(WebViewTest, ChangeDisplayModeChildFrame) {
  RegisterMockedHttpURLLoad("iframe-display_mode.html");
  RegisterMockedHttpURLLoad("display_mode.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "iframe-display_mode.html");

  String content = TestWebFrameContentDumper::DumpWebViewAsText(web_view, 21);
  // An iframe inserts whitespace into the content.
  EXPECT_EQ("regular-ui", content.StripWhiteSpace());

  web_view->MainFrameImpl()->LocalRootFrameWidget()->SetDisplayMode(
      mojom::blink::DisplayMode::kMinimalUi);
  content = TestWebFrameContentDumper::DumpWebViewAsText(web_view, 21);
  // An iframe inserts whitespace into the content.
  EXPECT_EQ("minimal-ui", content.StripWhiteSpace());
  web_view_helper_.Reset();
}

TEST_F(WebViewTest, ChangeDisplayModeAlertsListener) {
  RegisterMockedHttpURLLoad("display_mode_listener.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "display_mode_listener.html");

  String content = TestWebFrameContentDumper::DumpWebViewAsText(web_view, 21);
  EXPECT_EQ("regular-ui", content);

  web_view->MainFrameImpl()->LocalRootFrameWidget()->SetDisplayMode(
      mojom::blink::DisplayMode::kMinimalUi);
  content = TestWebFrameContentDumper::DumpWebViewAsText(web_view, 21);
  EXPECT_EQ("minimal-ui", content);
  web_view_helper_.Reset();
}

TEST_F(WebViewTest, ChangeDisplayModeChildFrameAlertsListener) {
  RegisterMockedHttpURLLoad("iframe-display_mode_listener.html");
  RegisterMockedHttpURLLoad("display_mode_listener.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "iframe-display_mode_listener.html");

  String content = TestWebFrameContentDumper::DumpWebViewAsText(web_view, 21);
  // An iframe inserts whitespace into the content.
  EXPECT_EQ("regular-ui", content.StripWhiteSpace());

  web_view->MainFrameImpl()->LocalRootFrameWidget()->SetDisplayMode(
      mojom::blink::DisplayMode::kMinimalUi);
  content = TestWebFrameContentDumper::DumpWebViewAsText(web_view, 21);
  // An iframe inserts whitespace into the content.
  EXPECT_EQ("minimal-ui", content.StripWhiteSpace());
  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AddFrameInCloseUnload) {
  CreateChildCounterFrameClient frame_client;
  RegisterMockedHttpURLLoad("add_frame_in_unload.html");
  web_view_helper_.InitializeAndLoad(base_url_ + "add_frame_in_unload.html",
                                     &frame_client);
  web_view_helper_.Reset();
  EXPECT_EQ(0, frame_client.Count());
}

TEST_F(WebViewTest, AddFrameInCloseURLUnload) {
  CreateChildCounterFrameClient frame_client;
  RegisterMockedHttpURLLoad("add_frame_in_unload.html");
  web_view_helper_.InitializeAndLoad(base_url_ + "add_frame_in_unload.html",
                                     &frame_client);
  // Dispatch unload event.
  web_view_helper_.LocalMainFrame()->GetFrame()->ClosePageForTesting();
  EXPECT_EQ(0, frame_client.Count());
  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AddFrameInNavigateUnload) {
  CreateChildCounterFrameClient frame_client;
  RegisterMockedHttpURLLoad("add_frame_in_unload.html");
  web_view_helper_.InitializeAndLoad(base_url_ + "add_frame_in_unload.html",
                                     &frame_client);
  frame_test_helpers::LoadFrame(web_view_helper_.GetWebView()->MainFrameImpl(),
                                "about:blank");
  EXPECT_EQ(0, frame_client.Count());
  web_view_helper_.Reset();
}

TEST_F(WebViewTest, AddFrameInChildInNavigateUnload) {
  CreateChildCounterFrameClient frame_client;
  RegisterMockedHttpURLLoad("add_frame_in_unload_wrapper.html");
  RegisterMockedHttpURLLoad("add_frame_in_unload.html");
  web_view_helper_.InitializeAndLoad(
      base_url_ + "add_frame_in_unload_wrapper.html", &frame_client);
  frame_test_helpers::LoadFrame(web_view_helper_.GetWebView()->MainFrameImpl(),
                                "about:blank");
  EXPECT_EQ(1, frame_client.Count());
  web_view_helper_.Reset();
}

class TouchEventConsumersWebFrameWidgetHost
    : public frame_test_helpers::TestWebFrameWidgetHost {
 public:
  int GetAndResetHasTouchEventHandlerCallCount(bool state) {
    int value = has_touch_event_handler_count_[state];
    has_touch_event_handler_count_[state] = 0;
    return value;
  }

  // mojom::FrameWidgetHost overrides:
  void SetHasTouchEventConsumers(
      mojom::blink::TouchEventConsumersPtr consumers) override {
    // Only count the times the state changes.
    bool state = consumers->has_touch_event_handlers;
    if (state != has_touch_event_handler_) {
      has_touch_event_handler_count_[state]++;
    }
    has_touch_event_handler_ = state;
  }

 private:
  std::array<int, 2> has_touch_event_handler_count_ = {};
  bool has_touch_event_handler_ = false;
};

class TouchEventConsumersWebFrameWidget
    : public frame_test_helpers::TestWebFrameWidget {
 public:
  template <typename... Args>
  explicit TouchEventConsumersWebFrameWidget(Args&&... args)
      : frame_test_helpers::TestWebFrameWidget(std::forward<Args>(args)...) {}

  // frame_test_helpers::TestWebFrameWidget overrides.
  std::unique_ptr<frame_test_helpers::TestWebFrameWidgetHost> CreateWidgetHost()
      override {
    return std::make_unique<TouchEventConsumersWebFrameWidgetHost>();
  }

  TouchEventConsumersWebFrameWidgetHost& TouchEventWidgetHost() {
    return static_cast<TouchEventConsumersWebFrameWidgetHost&>(WidgetHost());
  }
};

class TouchEventConsumersWebViewTest : public WebViewTest {
 public:
  TouchEventConsumersWebViewTest()
      : WebViewTest(blink::BindRepeating(
            &frame_test_helpers::WebViewHelper::CreateTestWebFrameWidget<
                TouchEventConsumersWebFrameWidget>)) {}
};

// This test verifies that FrameWidgetHost::SetHasTouchEventConsumers is called
// accordingly for various calls to EventHandlerRegistry::did{Add|Remove|
// RemoveAll}EventHandler(..., TouchEvent). Verifying that those calls are made
// correctly is the job of web_tests/fast/events/event-handler-count.html.
TEST_F(TouchEventConsumersWebViewTest, SetHasTouchEventConsumers) {
  std::string url = RegisterMockedHttpURLLoad("has_touch_event_handlers.html");
  WebViewImpl* web_view_impl = web_view_helper_.InitializeAndLoad(url);

  TouchEventConsumersWebFrameWidget* widget =
      static_cast<TouchEventConsumersWebFrameWidget*>(
          web_view_helper_.GetMainFrameWidget());
  TouchEventConsumersWebFrameWidgetHost& frame_widget_host =
      widget->TouchEventWidgetHost();

  const EventHandlerRegistry::EventHandlerClass kTouchEvent =
      EventHandlerRegistry::kTouchStartOrMoveEventBlocking;

  // The page is initialized with at least one no-handlers call.
  // In practice we get two such calls because WebViewHelper::initializeAndLoad
  // first initializes an empty frame, and then loads a document into it, so
  // there are two FrameLoader::commitProvisionalLoad calls.
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding the first document handler results in a has-handlers call.
  Document* document =
      web_view_impl->MainFrameImpl()->GetFrame()->GetDocument();
  EventHandlerRegistry* registry =
      &document->GetFrame()->GetEventHandlerRegistry();
  registry->DidAddEventHandler(*document, kTouchEvent);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding another handler has no effect.
  registry->DidAddEventHandler(*document, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Removing the duplicate handler has no effect.
  registry->DidRemoveEventHandler(*document, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Removing the final handler results in a no-handlers call.
  registry->DidRemoveEventHandler(*document, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding a handler on a div results in a has-handlers call.
  Element* parent_div = document->getElementById(AtomicString("parentdiv"));
  DCHECK(parent_div);
  registry->DidAddEventHandler(*parent_div, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding a duplicate handler on the div, clearing all document handlers
  // (of which there are none) and removing the extra handler on the div
  // all have no effect.
  registry->DidAddEventHandler(*parent_div, kTouchEvent);
  registry->DidRemoveAllEventHandlers(*document);
  registry->DidRemoveEventHandler(*parent_div, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Removing the final handler on the div results in a no-handlers call.
  registry->DidRemoveEventHandler(*parent_div, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding two handlers then clearing them in a single call results in a
  // has-handlers then no-handlers call.
  registry->DidAddEventHandler(*parent_div, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));
  registry->DidAddEventHandler(*parent_div, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));
  registry->DidRemoveAllEventHandlers(*parent_div);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding a handler inside of a child iframe results in a has-handlers call.
  Element* child_frame = document->getElementById(AtomicString("childframe"));
  DCHECK(child_frame);
  Document* child_document =
      To<HTMLIFrameElement>(child_frame)->contentDocument();
  Element* child_div = child_document->getElementById(AtomicString("childdiv"));
  DCHECK(child_div);
  registry->DidAddEventHandler(*child_div, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding and clearing handlers in the parent doc or elsewhere in the child
  // doc has no impact.
  registry->DidAddEventHandler(*document, kTouchEvent);
  registry->DidAddEventHandler(*child_frame, kTouchEvent);
  registry->DidAddEventHandler(*child_document, kTouchEvent);
  registry->DidRemoveAllEventHandlers(*document);
  registry->DidRemoveAllEventHandlers(*child_frame);
  registry->DidRemoveAllEventHandlers(*child_document);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Removing the final handler inside the child frame results in a no-handlers
  // call.
  registry->DidRemoveAllEventHandlers(*child_div);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding a handler inside the child frame results in a has-handlers call.
  registry->DidAddEventHandler(*child_document, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Adding a handler in the parent document and removing the one in the frame
  // has no effect.
  registry->DidAddEventHandler(*child_frame, kTouchEvent);
  registry->DidRemoveEventHandler(*child_document, kTouchEvent);
  registry->DidRemoveAllEventHandlers(*child_document);
  registry->DidRemoveAllEventHandlers(*document);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));

  // Now removing the handler in the parent document results in a no-handlers
  // call.
  registry->DidRemoveEventHandler(*child_frame, kTouchEvent);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(false));
  EXPECT_EQ(0,
            frame_widget_host.GetAndResetHasTouchEventHandlerCallCount(true));
}

// This test checks that deleting nodes which have only non-JS-registered touch
// handlers also removes them from the event handler registry. Note that this
// is different from detaching and re-attaching the same node, which is covered
// by web tests under fast/events/.
TEST_F(WebViewTest, DeleteElementWithRegisteredHandler) {
  std::string url = RegisterMockedHttpURLLoad("simple_div.html");
  WebViewImpl* web_view_impl = web_view_helper_.InitializeAndLoad(url);

  Persistent<Document> document =
      web_view_impl->MainFrameImpl()->GetFrame()->GetDocument();
  Element* div = document->getElementById(AtomicString("div"));
  EventHandlerRegistry& registry =
      document->GetFrame()->GetEventHandlerRegistry();

  registry.DidAddEventHandler(*div, EventHandlerRegistry::kScrollEvent);
  EXPECT_TRUE(registry.HasEventHandlers(EventHandlerRegistry::kScrollEvent));

  DummyExceptionStateForTesting exception_state;
  div->remove(exception_state);

  // For oilpan we have to force a GC to ensure the event handlers have been
  // removed when checking below. We do a precise GC (collectAllGarbage does not
  // scan the stack) to ensure the div element dies. This is also why the
  // Document is in a Persistent since we want that to stay around.
  ThreadState::Current()->CollectAllGarbageForTesting();

  EXPECT_FALSE(registry.HasEventHandlers(EventHandlerRegistry::kScrollEvent));
}

// This test verifies the text input flags are correctly exposed to script.
TEST_F(WebViewTest, TextInputFlags) {
  std::string url = RegisterMockedHttpURLLoad("text_input_flags.html");
  WebViewImpl* web_view_impl = web_view_helper_.InitializeAndLoad(url);
  web_view_impl->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  WebLocalFrameImpl* frame = web_view_impl->MainFrameImpl();
  WebInputMethodController* active_input_method_controller =
      frame->GetInputMethodController();
  Document* document = frame->GetFrame()->GetDocument();

  // (A) <input>
  // (A.1) Verifies autocorrect/autocomplete/spellcheck flags are Off and
  // autocapitalize is set to none.
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("input")));
  document->SetFocusedElement(
      input_element, FocusParams(SelectionBehaviorOnFocus::kNone,
                                 mojom::blink::FocusType::kNone, nullptr));
  web_view_impl->MainFrameWidget()->SetFocus(true);
  WebTextInputInfo info1 = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(kWebTextInputFlagAutocompleteOff | kWebTextInputFlagAutocorrectOff |
                kWebTextInputFlagSpellcheckOff |
                kWebTextInputFlagAutocapitalizeNone,
            info1.flags);

  // (A.2) Verifies autocorrect/autocomplete/spellcheck flags are On and
  // autocapitalize is set to sentences.
  input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("input2")));
  document->SetFocusedElement(
      input_element, FocusParams(SelectionBehaviorOnFocus::kNone,
                                 mojom::blink::FocusType::kNone, nullptr));
  web_view_impl->MainFrameWidget()->SetFocus(true);
  WebTextInputInfo info2 = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(kWebTextInputFlagAutocompleteOn | kWebTextInputFlagAutocorrectOn |
                kWebTextInputFlagSpellcheckOn |
                kWebTextInputFlagAutocapitalizeSentences,
            info2.flags);

  // (B) <textarea> Verifies the default text input flags are
  // WebTextInputFlagAutocapitalizeSentences.
  auto* text_area_element = To<HTMLTextAreaElement>(
      document->getElementById(AtomicString("textarea")));
  document->SetFocusedElement(
      text_area_element, FocusParams(SelectionBehaviorOnFocus::kNone,
                                     mojom::blink::FocusType::kNone, nullptr));
  web_view_impl->MainFrameWidget()->SetFocus(true);
  WebTextInputInfo info3 = active_input_method_controller->TextInputInfo();
  EXPECT_EQ(kWebTextInputFlagAutocapitalizeSentences, info3.flags);

  // (C) Verifies the WebTextInputInfo's don't equal.
  EXPECT_FALSE(info1.Equals(info2));
  EXPECT_FALSE(info2.Equals(info3));

  // Free the webView before freeing the NonUserInputTextUpdateWebViewClient.
  web_view_helper_.Reset();
}

// Check that the WebAutofillClient is correctly notified about first user
// gestures after load, following various input events.
TEST_F(WebViewTest, FirstUserGestureObservedKeyEvent) {
  RegisterMockedHttpURLLoad("form.html");
  MockAutofillClient client;
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "form.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetAutofillClient(&client);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  EXPECT_EQ(0, client.GetUserGestureNotificationsCount());

  WebKeyboardEvent key_event(WebInputEvent::Type::kRawKeyDown,
                             WebInputEvent::kNoModifiers,
                             WebInputEvent::GetStaticTimeStampForTests());
  key_event.dom_key = ui::DomKey::FromCharacter(' ');
  key_event.windows_key_code = VKEY_SPACE;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));
  key_event.SetType(WebInputEvent::Type::kKeyUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  EXPECT_EQ(1, client.GetUserGestureNotificationsCount());
  frame->SetAutofillClient(nullptr);
}

TEST_F(WebViewTest, FirstUserGestureObservedMouseEvent) {
  RegisterMockedHttpURLLoad("form.html");
  MockAutofillClient client;
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "form.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetAutofillClient(&client);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  EXPECT_EQ(0, client.GetUserGestureNotificationsCount());

  WebMouseEvent mouse_event(WebInputEvent::Type::kMouseDown,
                            WebInputEvent::kNoModifiers,
                            WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = WebMouseEvent::Button::kLeft;
  mouse_event.SetPositionInWidget(1, 1);
  mouse_event.click_count = 1;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
  mouse_event.SetType(WebInputEvent::Type::kMouseUp);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));

  EXPECT_EQ(1, client.GetUserGestureNotificationsCount());
  frame->SetAutofillClient(nullptr);
}

TEST_F(WebViewTest, CompositionIsUserGesture) {
  RegisterMockedHttpURLLoad("input_field_populated.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_populated.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  MockAutofillClient client;
  frame->SetAutofillClient(&client);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  EXPECT_EQ(0, client.TextChanges());
  EXPECT_TRUE(
      frame->FrameWidget()->GetActiveWebInputMethodController()->SetComposition(
          WebString("hello"), std::vector<ui::ImeTextSpan>(), WebRange(), 3,
          3));
  EXPECT_TRUE(frame->HasTransientUserActivation());
  EXPECT_EQ(1, client.TextChanges());
  EXPECT_TRUE(frame->HasMarkedText());

  frame->SetAutofillClient(nullptr);
}

// Currently, SelectionAsText() is built upon TextIterator, but
// TestWebFrameContentDumper is built upon TextDumperForTests. Their results can
// be different, making the test fail.
// TODO(crbug.com/781434): Build a selection serializer upon TextDumperForTests.
TEST_F(WebViewTest, DISABLED_CompareSelectAllToContentAsText) {
  RegisterMockedHttpURLLoad("longpress_selection.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "longpress_selection.html");

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->ExecuteScript(WebScriptSource(
      WebString("document.execCommand('SelectAll', false, null)")));
  std::string actual = frame->SelectionAsText().Utf8();

  const int kMaxOutputCharacters = 1024;
  std::string expected = TestWebFrameContentDumper::DumpWebViewAsText(
                             web_view, kMaxOutputCharacters)
                             .Utf8();
  EXPECT_EQ(expected, actual);
}

TEST_F(WebViewTest, AutoResizeSubtreeLayout) {
  std::string url = RegisterMockedHttpURLLoad("subtree-layout.html");
  WebViewImpl* web_view = web_view_helper_.Initialize();

  web_view->EnableAutoResizeMode(gfx::Size(200, 200), gfx::Size(200, 200));
  LoadFrame(web_view->MainFrameImpl(), url);

  LocalFrameView* frame_view =
      web_view_helper_.LocalMainFrame()->GetFrameView();

  // Auto-resizing used to DCHECK(needsLayout()) in LayoutBlockFlow::layout.
  // This EXPECT is merely a dummy. The real test is that we don't trigger
  // asserts in debug builds.
  EXPECT_FALSE(frame_view->NeedsLayout());
}

TEST_F(WebViewTest, PreferredSize) {
  std::string url = base_url_ + "specify_size.html?100px:100px";
  url_test_helpers::RegisterMockedURLLoad(
      ToKURL(url), test::CoreTestDataPath("specify_size.html"));
  WebView* web_view = web_view_helper_.InitializeAndLoad(url);

  gfx::Size size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(100, size.width());
  EXPECT_EQ(100, size.height());

  web_view->MainFrameWidget()->SetZoomLevel(ZoomFactorToZoomLevel(2.0));
  UpdateAllLifecyclePhases();
  size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(200, size.width());
  EXPECT_EQ(200, size.height());

  // Verify that both width and height are rounded (in this case up)
  web_view->MainFrameWidget()->SetZoomLevel(ZoomFactorToZoomLevel(0.9995));
  UpdateAllLifecyclePhases();
  size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(100, size.width());
  EXPECT_EQ(100, size.height());

  // Verify that both width and height are rounded (in this case down)
  web_view->MainFrameWidget()->SetZoomLevel(ZoomFactorToZoomLevel(1.0005));
  UpdateAllLifecyclePhases();
  size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(100, size.width());
  EXPECT_EQ(100, size.height());

  url = base_url_ + "specify_size.html?1.5px:1.5px";
  url_test_helpers::RegisterMockedURLLoad(
      ToKURL(url), test::CoreTestDataPath("specify_size.html"));
  web_view = web_view_helper_.InitializeAndLoad(url);

  web_view->MainFrameWidget()->SetZoomLevel(ZoomFactorToZoomLevel(1));
  UpdateAllLifecyclePhases();
  size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(2, size.width());
  EXPECT_EQ(2, size.height());
}

TEST_F(WebViewTest, PreferredMinimumSizeQuirksMode) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      R"HTML(<html>
        <body style="margin: 0px;">
          <div style="width: 99px; height: 100px; display: inline-block;"></div>
        </body>
      </html>)HTML",
      url_test_helpers::ToKURL("http://example.com/"));

  gfx::Size size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(99, size.width());
  // When in quirks mode the preferred height stretches to fill the viewport.
  EXPECT_EQ(600, size.height());
}

TEST_F(WebViewTest, PreferredSizeWithGrid) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     R"HTML(<!DOCTYPE html>
    <style>
      html { writing-mode: vertical-rl; }
      body { margin: 0px; }
    </style>
    <div style="width: 100px;">
      <div style="display: grid; width: 100%;">
        <div style="writing-mode: horizontal-tb; height: 100px;"></div>
      </div>
    </div>
                                   )HTML",
                                     base_url);

  gfx::Size size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(0, size.width());
  EXPECT_EQ(100, size.height());
}

TEST_F(WebViewTest, PreferredSizeWithNGGridSkipped) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     R"HTML(<!DOCTYPE html>
    <style>
      body { margin: 0px; }
    </style>
    <div style="display: inline-grid;
                padding: 1%;
                border: 5px solid black;
                grid-template-rows: 1fr 2fr">
      <svg id="target" viewBox="0 0 1 1" style="background: green;
                                                height: 100%;" >
        <circle id="c1" cx="50" cy="50" r="50"/>
      </svg>
    </div>
                                   )HTML",
                                     base_url);

  gfx::Size size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(10, size.width());
  EXPECT_EQ(10, size.height());
}

TEST_F(WebViewTest, PreferredSizeWithGridMinWidth) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     R"HTML(<!DOCTYPE html>
    <body style="margin: 0px;">
      <div style="display: inline-grid; min-width: 200px;">
        <div>item</div>
      </div>
    </body>
                                   )HTML",
                                     base_url);

  gfx::Size size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(200, size.width());
}

TEST_F(WebViewTest, PreferredSizeWithGridMinWidthFlexibleTracks) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     R"HTML(<!DOCTYPE html>
    <body style="margin: 0px;">
      <div style="display: inline-grid; min-width: 200px; grid-template-columns: 1fr;">
        <div>item</div>
      </div>
    </body>
                                   )HTML",
                                     base_url);

  gfx::Size size = web_view->ContentsPreferredMinimumSize();
  EXPECT_EQ(200, size.width());
}

#if BUILDFLAG(ENABLE_UNHANDLED_TAP)

// Helps set up any test that uses a mock Mojo implementation.
class MojoTestHelper {
 public:
  MojoTestHelper(const String& test_file,
                 frame_test_helpers::WebViewHelper& web_view_helper)
      : web_view_helper_(web_view_helper) {
    web_view_ =
        web_view_helper.InitializeAndLoad(test_file.Utf8(), &web_frame_client_);
  }

  ~MojoTestHelper() {
    web_view_helper_->Reset();  // Remove dependency on locally scoped client.
  }

  WebViewImpl* WebView() const { return web_view_; }

 private:
  raw_ptr<WebViewImpl, UnprotectedInRelease | DanglingUntriaged> web_view_;
  const raw_ref<frame_test_helpers::WebViewHelper,
                UnprotectedInRelease | DanglingUntriaged>
      web_view_helper_;
  frame_test_helpers::TestWebFrameClient web_frame_client_;
};

// Mock implementation of the UnhandledTapNotifier Mojo receiver, for testing
// the ShowUnhandledTapUIIfNeeded notification.
class MockUnhandledTapNotifierImpl : public mojom::blink::UnhandledTapNotifier {
 public:
  MockUnhandledTapNotifierImpl() = default;
  ~MockUnhandledTapNotifierImpl() override = default;

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(mojo::PendingReceiver<mojom::blink::UnhandledTapNotifier>(
        std::move(handle)));
  }

  void ShowUnhandledTapUIIfNeeded(
      mojom::blink::UnhandledTapInfoPtr unhandled_tap_info) override {
    was_unhandled_tap_ = true;
    tapped_position_ = unhandled_tap_info->tapped_position_in_viewport;
  }
  bool WasUnhandledTap() const { return was_unhandled_tap_; }
  int GetTappedXPos() const { return tapped_position_.x(); }
  int GetTappedYPos() const { return tapped_position_.y(); }
  void Reset() {
    was_unhandled_tap_ = false;
    tapped_position_ = gfx::Point();
    receiver_.reset();
  }

 private:
  bool was_unhandled_tap_ = false;
  gfx::Point tapped_position_;

  mojo::Receiver<mojom::blink::UnhandledTapNotifier> receiver_{this};
};

// A Test Fixture for testing ShowUnhandledTapUIIfNeeded usages.
class ShowUnhandledTapTest : public WebViewTest {
 public:
  void SetUp() override {
    WebViewTest::SetUp();
    std::string test_file = "show_unhandled_tap.html";
    RegisterMockedHttpURLLoad("Ahem.ttf");
    RegisterMockedHttpURLLoad(test_file);

    mojo_test_helper_ = std::make_unique<MojoTestHelper>(
        WebString::FromUtf8(base_url_ + test_file), web_view_helper_);

    web_view_ = mojo_test_helper_->WebView();
    web_view_->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
    web_view_->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
    RunPendingTasks();

    WebLocalFrameImpl* web_local_frame = web_view_->MainFrameImpl();
    web_local_frame->GetFrame()
        ->GetBrowserInterfaceBroker()
        .SetBinderForTesting(mojom::blink::UnhandledTapNotifier::Name_,
                             BindRepeating(&MockUnhandledTapNotifierImpl::Bind,
                                           Unretained(&mock_notifier_)));
  }

  void TearDown() override {
    WebLocalFrameImpl* web_local_frame = web_view_->MainFrameImpl();
    web_local_frame->GetFrame()
        ->GetBrowserInterfaceBroker()
        .SetBinderForTesting(mojom::blink::UnhandledTapNotifier::Name_, {});

    WebViewTest::TearDown();
  }

 protected:
  // Tap on the given element by ID.
  void Tap(const String& element_id) {
    mock_notifier_.Reset();
    EXPECT_TRUE(SimulateGestureAtElementById(WebInputEvent::Type::kGestureTap,
                                             element_id));
  }

  // Set up a test script for the given |operation| with the given |handler|.
  void SetTestScript(const String& operation, const String& handler) {
    String test_key = operation + "-" + handler;
    web_view_->MainFrameImpl()->ExecuteScript(
        WebScriptSource(String("setTest('" + test_key + "');")));
  }

  // Test each mouse event combination with the given |handler|, and verify the
  // |expected| outcome.
  void TestEachMouseEvent(const String& handler, bool expected) {
    SetTestScript("mousedown", handler);
    Tap("target");
    EXPECT_EQ(expected, mock_notifier_.WasUnhandledTap());

    SetTestScript("mouseup", handler);
    Tap("target");
    EXPECT_EQ(expected, mock_notifier_.WasUnhandledTap());

    SetTestScript("click", handler);
    Tap("target");
    EXPECT_EQ(expected, mock_notifier_.WasUnhandledTap());
  }

  raw_ptr<WebViewImpl, UnprotectedInRelease | DanglingUntriaged> web_view_;
  MockUnhandledTapNotifierImpl mock_notifier_;

 private:
  std::unique_ptr<MojoTestHelper> mojo_test_helper_;
};

TEST_F(ShowUnhandledTapTest, ShowUnhandledTapUIIfNeeded) {
  // Scroll the bottom into view so we can distinguish window coordinates from
  // document coordinates.
  Tap("bottom");
  EXPECT_TRUE(mock_notifier_.WasUnhandledTap());
  EXPECT_EQ(64, mock_notifier_.GetTappedXPos());
  EXPECT_EQ(278, mock_notifier_.GetTappedYPos());

  // Test basic tap handling and notification.
  Tap("target");
  EXPECT_TRUE(mock_notifier_.WasUnhandledTap());
  EXPECT_EQ(144, mock_notifier_.GetTappedXPos());
  EXPECT_EQ(82, mock_notifier_.GetTappedYPos());

  // Test correct conversion of coordinates to viewport space under pinch-zoom.
  constexpr float scale = 1.5f;
  constexpr float visual_x = 6.f;
  constexpr float visual_y = 10.f;

  web_view_->SetPageScaleFactor(scale);
  web_view_->SetVisualViewportOffset(gfx::PointF(visual_x, visual_y));

  Tap("target");

  // Ensure position didn't change as a result of scroll into view.
  ASSERT_EQ(visual_x, web_view_->VisualViewportOffset().x());
  ASSERT_EQ(visual_y, web_view_->VisualViewportOffset().y());

  EXPECT_TRUE(mock_notifier_.WasUnhandledTap());

  constexpr float expected_x = 144 * scale - (scale * visual_x);
  constexpr float expected_y = 82 * scale - (scale * visual_y);
  EXPECT_EQ(expected_x, mock_notifier_.GetTappedXPos());
  EXPECT_EQ(expected_y, mock_notifier_.GetTappedYPos());
}

TEST_F(ShowUnhandledTapTest, ShowUnhandledTapUIIfNeededWithMutateDom) {
  // Test dom mutation.
  TestEachMouseEvent("mutateDom", false);

  // Test without any DOM mutation.
  TestEachMouseEvent("none", true);
}

TEST_F(ShowUnhandledTapTest, ShowUnhandledTapUIIfNeededWithMutateStyle) {
  // Test style mutation.
  TestEachMouseEvent("mutateStyle", false);

  // Test checkbox:indeterminate style mutation.
  TestEachMouseEvent("mutateIndeterminate", false);

  // Test click div with :active style.
  Tap("style_active");
  EXPECT_FALSE(mock_notifier_.WasUnhandledTap());
}

TEST_F(ShowUnhandledTapTest, ShowUnhandledTapUIIfNeededWithPreventDefault) {
  // Test swallowing.
  TestEachMouseEvent("preventDefault", false);

  // Test without any preventDefault.
  TestEachMouseEvent("none", true);
}

TEST_F(ShowUnhandledTapTest, ShowUnhandledTapUIIfNeededWithNonTriggeringNodes) {
  Tap("image");
  EXPECT_FALSE(mock_notifier_.WasUnhandledTap());

  Tap("editable");
  EXPECT_FALSE(mock_notifier_.WasUnhandledTap());

  Tap("focusable");
  EXPECT_FALSE(mock_notifier_.WasUnhandledTap());
}

#endif  // BUILDFLAG(ENABLE_UNHANDLED_TAP)

TEST_F(WebViewTest, PasswordFieldEditingIsUserGesture) {
  RegisterMockedHttpURLLoad("input_field_password.html");
  MockAutofillClient client;
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "input_field_password.html");
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame->SetAutofillClient(&client);
  web_view->MainFrameImpl()->GetFrame()->SetInitialFocus(false);

  std::vector<ui::ImeTextSpan> empty_ime_text_spans;

  EXPECT_EQ(0, client.TextChanges());
  EXPECT_TRUE(
      frame->FrameWidget()->GetActiveWebInputMethodController()->CommitText(
          WebString("hello"), empty_ime_text_spans, WebRange(), 0));
  EXPECT_TRUE(frame->HasTransientUserActivation());
  EXPECT_EQ(1, client.TextChanges());
  frame->SetAutofillClient(nullptr);
}

// Verify that a WebView created with a ScopedPagePauser already on the
// stack defers its loads.
TEST_F(WebViewTest, CreatedDuringPagePause) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPausePagesPerBrowsingContextGroup);

  {
    WebViewImpl* web_view = web_view_helper_.Initialize();
    EXPECT_FALSE(web_view->GetPage()->Paused());
  }

  {
    ScopedPagePauser pauser(/*isolate=*/nullptr);
    WebViewImpl* web_view = web_view_helper_.Initialize();
    EXPECT_TRUE(web_view->GetPage()->Paused());
  }
}

// Similar to CreatedDuringPagePause, but pauses only pages that belong to the
// same browsing context group.
TEST_F(WebViewTest, CreatedDuringBrowsingContextGroupPause) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPausePagesPerBrowsingContextGroup);

  WebViewImpl* opener_webview = web_view_helper_.Initialize();
  EXPECT_FALSE(opener_webview->GetPage()->Paused());

  auto pauser = std::make_unique<ScopedBrowsingContextGroupPauser>(
      *opener_webview->GetPage());
  EXPECT_TRUE(opener_webview->GetPage()->Paused());

  frame_test_helpers::WebViewHelper web_view_helper2;
  WebViewImpl* webview2 =
      web_view_helper2.InitializeWithOpener(opener_webview->MainFrame());
  EXPECT_TRUE(webview2->GetPage()->Paused());

  // The following page does not belong to the same browsing context group so
  // it should not be paused.
  frame_test_helpers::WebViewHelper web_view_helper3;
  WebViewImpl* webview3 = web_view_helper3.Initialize();
  EXPECT_FALSE(webview3->GetPage()->Paused());

  // Removing the pauser should unpause pages.
  pauser.reset();
  EXPECT_FALSE(opener_webview->GetPage()->Paused());
  EXPECT_FALSE(webview2->GetPage()->Paused());
}

// Make sure the SubframeBeforeUnloadUseCounter is only incremented on subframe
// unloads. crbug.com/635029.
TEST_F(WebViewTest, SubframeBeforeUnloadUseCounter) {
  RegisterMockedHttpURLLoad("visible_iframe.html");
  RegisterMockedHttpURLLoad("single_iframe.html");
  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "single_iframe.html");

  WebLocalFrame* frame = web_view_helper_.LocalMainFrame();
  Document* document =
      To<LocalFrame>(web_view_helper_.GetWebView()->GetPage()->MainFrame())
          ->GetDocument();

  // Add a beforeunload handler in the main frame. Make sure firing
  // beforeunload doesn't increment the subframe use counter.
  {
    frame->ExecuteScript(
        WebScriptSource("addEventListener('beforeunload', function() {});"));
    base::TimeTicks before_unload_dialog_opened_time;
    base::TimeTicks before_unload_dialog_closed_time;
    web_view->MainFrameImpl()->DispatchBeforeUnloadEvent(
        false, before_unload_dialog_opened_time,
        before_unload_dialog_closed_time);
    EXPECT_FALSE(
        document->IsUseCounted(WebFeature::kSubFrameBeforeUnloadFired));
  }

  // Add a beforeunload handler in the iframe and dispatch. Make sure we do
  // increment the use counter for subframe beforeunloads.
  {
    frame->ExecuteScript(WebScriptSource(
        "document.getElementsByTagName('iframe')[0].contentWindow."
        "addEventListener('beforeunload', function() {});"));
    base::TimeTicks before_unload_dialog_opened_time;
    base::TimeTicks before_unload_dialog_closed_time;
    To<WebLocalFrameImpl>(
        web_view->MainFrame()->FirstChild()->ToWebLocalFrame())
        ->DispatchBeforeUnloadEvent(false, before_unload_dialog_opened_time,
                                    before_unload_dialog_closed_time);

    Document* child_document = To<LocalFrame>(web_view_helper_.GetWebView()
                                                  ->GetPage()
                                                  ->MainFrame()
                                                  ->Tree()
                                                  .FirstChild())
                                   ->GetDocument();
    EXPECT_TRUE(
        child_document->IsUseCounted(WebFeature::kSubFrameBeforeUnloadFired));
  }
}

TEST_F(WebViewTest, SandboxedIframeBeforeUnloadModal) {
  RegisterMockedHttpURLLoad("visible_iframe.html");
  RegisterMockedHttpURLLoad("single_sandboxed_iframe.html");
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "single_sandboxed_iframe.html");

  LocalFrame* main_frame = To<LocalFrame>(web_view->GetPage()->MainFrame());
  web_view->MainFrame()->FirstChild()->ToWebLocalFrame()->ExecuteScript(
      WebScriptSource("addEventListener('beforeunload', function(evt) {"
                      "  evt.preventDefault();"
                      "  evt.returnValue = 'confirm';"
                      "});"));

  To<LocalFrame>(web_view->GetPage()->MainFrame()->Tree().FirstChild())
      ->SetStickyUserActivationState();

  ScriptState* script_state = ToScriptStateForMainWorld(main_frame);
  ScriptState::Scope entered_context_scope(script_state);
  v8::Context::BackupIncumbentScope incumbent_context_scope(
      script_state->GetContext());

  base::HistogramTester histogram_tester;
  main_frame->DomWindow()->close(script_state->GetIsolate());
  histogram_tester.ExpectBucketCount(
      "Document.BeforeUnloadDialog",
      Document::BeforeUnloadUse::kNoDialogSandboxedIframe, 1);
}

// Verify that page loads are deferred until all ScopedPagePausers are
// destroyed.
TEST_F(WebViewTest, NestedPagePauses) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPausePagesPerBrowsingContextGroup);

  WebViewImpl* web_view = web_view_helper_.Initialize();
  EXPECT_FALSE(web_view->GetPage()->Paused());

  {
    v8::Isolate* isolate =
        web_view->GetPage()->GetAgentGroupScheduler().Isolate();
    ScopedPagePauser pauser(isolate);
    EXPECT_TRUE(web_view->GetPage()->Paused());

    {
      ScopedPagePauser pauser2(isolate);
      EXPECT_TRUE(web_view->GetPage()->Paused());
    }

    EXPECT_TRUE(web_view->GetPage()->Paused());
  }

  EXPECT_FALSE(web_view->GetPage()->Paused());
}

// Similar to NestedPagePauses but uses ScopedBrowsingContextGroupPauser
// instead.
TEST_F(WebViewTest, NestedPagePausesPerBrowsingContextGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPausePagesPerBrowsingContextGroup);

  WebViewImpl* web_view = web_view_helper_.Initialize();
  EXPECT_FALSE(web_view->GetPage()->Paused());

  {
    ScopedBrowsingContextGroupPauser pauser(*web_view->GetPage());
    EXPECT_TRUE(web_view->GetPage()->Paused());

    {
      ScopedBrowsingContextGroupPauser pauser2(*web_view->GetPage());
      EXPECT_TRUE(web_view->GetPage()->Paused());
    }

    EXPECT_TRUE(web_view->GetPage()->Paused());
  }

  EXPECT_FALSE(web_view->GetPage()->Paused());
}

TEST_F(WebViewTest, ClosingPageIsPaused) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  Page* page = web_view_helper_.GetWebView()->GetPage();
  EXPECT_FALSE(page->Paused());

  web_view->SetOpenedByDOM();

  auto* main_frame = To<LocalFrame>(page->MainFrame());
  EXPECT_FALSE(main_frame->DomWindow()->closed());

  ScriptState* script_state = ToScriptStateForMainWorld(main_frame);
  ScriptState::Scope entered_context_scope(script_state);
  v8::Context::BackupIncumbentScope incumbent_context_scope(
      script_state->GetContext());

  main_frame->DomWindow()->close(script_state->GetIsolate());
  // The window should be marked closed...
  EXPECT_TRUE(main_frame->DomWindow()->closed());
  // EXPECT_TRUE(page->isClosing());
  // ...but not yet detached.
  EXPECT_TRUE(main_frame->GetPage());

  {
    ScopedPagePauser pauser(script_state->GetIsolate());
    EXPECT_TRUE(page->Paused());
  }
}

TEST_F(WebViewTest, ForceAndResetViewport) {
  RegisterMockedHttpURLLoad("200-by-300.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + "200-by-300.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(100, 150));
  SetViewportSize(gfx::Size(100, 150));
  DevToolsEmulator* dev_tools_emulator = web_view_impl->GetDevToolsEmulator();

  gfx::Transform expected_matrix;
  expected_matrix.MakeIdentity();
  EXPECT_EQ(expected_matrix, web_view_impl->GetDeviceEmulationTransform());

  // Override applies transform, sets visible rect, and disables
  // visual viewport clipping.
  gfx::Transform matrix =
      dev_tools_emulator->ForceViewportForTesting(gfx::PointF(50, 55), 2.f);
  expected_matrix = gfx::Transform::MakeScale(2.f);
  expected_matrix.Translate(-50, -55);
  EXPECT_EQ(expected_matrix, matrix);

  // Setting new override discards previous one.
  matrix = dev_tools_emulator->ForceViewportForTesting(gfx::PointF(5.4f, 10.5f),
                                                       1.5f);
  expected_matrix = gfx::Transform::MakeScale(1.5f);
  expected_matrix.Translate(-5.4f, -10.5f);
  EXPECT_EQ(expected_matrix, matrix);

  // Clearing override restores original transform, visible rect and
  // visual viewport clipping.
  matrix = dev_tools_emulator->ResetViewportForTesting();
  expected_matrix.MakeIdentity();
  EXPECT_EQ(expected_matrix, matrix);
}

TEST_F(WebViewTest, TouchEmulationSurvivesWebPreferencesRepush) {
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();
  Settings& settings = web_view_impl->GetPage()->GetSettings();
  DevToolsEmulator* emulator = web_view_impl->GetDevToolsEmulator();

  web_pref::WebPreferences prefs;
  prefs.pointer_events_max_touch_points = 0;
  WebView::ApplyWebPreferences(prefs, web_view_impl);
  EXPECT_EQ(0, settings.GetMaxTouchPoints());

  constexpr int kEmulatedMaxTouchPoints = 5;
  emulator->SetTouchEventEmulationEnabled(true, kEmulatedMaxTouchPoints);
  EXPECT_EQ(kEmulatedMaxTouchPoints, settings.GetMaxTouchPoints());

  // Android can push new WebPreferences while emulation is active. The
  // override remains visible, while the latest embedder value is retained for
  // restoration.
  constexpr int kUpdatedEmbedderMaxTouchPoints = 2;
  prefs.pointer_events_max_touch_points = kUpdatedEmbedderMaxTouchPoints;
  WebView::ApplyWebPreferences(prefs, web_view_impl);
  EXPECT_EQ(kEmulatedMaxTouchPoints, settings.GetMaxTouchPoints());

  emulator->SetTouchEventEmulationEnabled(false, 0);
  EXPECT_EQ(kUpdatedEmbedderMaxTouchPoints, settings.GetMaxTouchPoints());
}

// Command line settings (--blink-settings) are re-applied on every
// WebPreferences update, through WebSettings::SetFromStrings(). Like
// WebPreferences, they must go through DevToolsEmulator so that they do not
// clobber active emulation overrides.
TEST_F(WebViewTest, SetFromStringsRespectsTouchEmulation) {
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();
  Settings& settings = web_view_impl->GetPage()->GetSettings();
  DevToolsEmulator* emulator = web_view_impl->GetDevToolsEmulator();
  WebSettings* web_settings = web_view_impl->GetSettings();

  const String kFine = String::Number(
      static_cast<int>(mojom::blink::PointerType::kPointerFineType));
  web_settings->SetFromStrings("primaryPointerType", kFine);
  web_settings->SetFromStrings("maxTouchPoints", "0");
  EXPECT_EQ(mojom::blink::PointerType::kPointerFineType,
            settings.GetPrimaryPointerType());
  EXPECT_EQ(0, settings.GetMaxTouchPoints());

  constexpr int kEmulatedMaxTouchPoints = 5;
  emulator->SetTouchEventEmulationEnabled(true, kEmulatedMaxTouchPoints);
  EXPECT_EQ(mojom::blink::PointerType::kPointerCoarseType,
            settings.GetPrimaryPointerType());
  EXPECT_EQ(kEmulatedMaxTouchPoints, settings.GetMaxTouchPoints());

  // Re-applying the command line while emulation is active keeps the
  // override visible.
  web_settings->SetFromStrings("primaryPointerType", kFine);
  web_settings->SetFromStrings("maxTouchPoints", "0");
  EXPECT_EQ(mojom::blink::PointerType::kPointerCoarseType,
            settings.GetPrimaryPointerType());
  EXPECT_EQ(kEmulatedMaxTouchPoints, settings.GetMaxTouchPoints());

  // The embedder values are restored once emulation ends.
  emulator->SetTouchEventEmulationEnabled(false, 0);
  EXPECT_EQ(mojom::blink::PointerType::kPointerFineType,
            settings.GetPrimaryPointerType());
  EXPECT_EQ(0, settings.GetMaxTouchPoints());

  // A plain setting is applied as well.
  web_settings->SetFromStrings("scrollAnimatorEnabled", "false");
  EXPECT_FALSE(settings.GetScrollAnimatorEnabled());
  web_settings->SetFromStrings("scrollAnimatorEnabled", "true");
  EXPECT_TRUE(settings.GetScrollAnimatorEnabled());
}

// Like other emulated settings, the scrollbar type from --blink-settings must
// not clobber an active emulation override, and is restored afterwards.
TEST_F(WebViewTest, SetFromStringsRespectsScrollbarTypeEmulation) {
  if (!IsScrollbarTypeOverrideSupported(
          mojom::ScrollbarTypeOverride::kClassic)) {
    GTEST_SKIP();
  }
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();
  Settings& settings = web_view_impl->GetPage()->GetSettings();
  WebSettings* web_settings = web_view_impl->GetSettings();

  const String kOverlay = String::Number(
      static_cast<int>(mojom::blink::ScrollbarTypeOverride::kOverlay));
  web_settings->SetFromStrings("scrollbarTypeOverride", kOverlay);
  EXPECT_EQ(mojom::blink::ScrollbarTypeOverride::kOverlay,
            settings.GetScrollbarTypeOverride());

  DeviceEmulationParams params;
  params.scrollbar_type_override = mojom::ScrollbarTypeOverride::kClassic;
  web_view_impl->EnableDeviceEmulation(params);
  EXPECT_EQ(mojom::blink::ScrollbarTypeOverride::kClassic,
            settings.GetScrollbarTypeOverride());

  // Re-applying the command line keeps the override visible.
  web_settings->SetFromStrings("scrollbarTypeOverride", kOverlay);
  EXPECT_EQ(mojom::blink::ScrollbarTypeOverride::kClassic,
            settings.GetScrollbarTypeOverride());

  // Emulation without an explicit scrollbar type uses the embedder value.
  params.scrollbar_type_override = mojom::ScrollbarTypeOverride::kDefault;
  web_view_impl->EnableDeviceEmulation(params);
  EXPECT_EQ(mojom::blink::ScrollbarTypeOverride::kOverlay,
            settings.GetScrollbarTypeOverride());

  params.scrollbar_type_override = mojom::ScrollbarTypeOverride::kClassic;
  web_view_impl->EnableDeviceEmulation(params);
  web_view_impl->DisableDeviceEmulation();
  EXPECT_EQ(mojom::blink::ScrollbarTypeOverride::kOverlay,
            settings.GetScrollbarTypeOverride());
}

TEST_F(WebViewTest, ApplyWebPreferencesSkipsPrewarmingEmptyFontFamilies) {
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();
  GenericFontFamilySettings& font_settings =
      web_view_impl->GetPage()->GetSettings().GetGenericFontFamilySettings();

  web_pref::WebPreferences empty_font_prefs;
  empty_font_prefs.standard_font_family_map.clear();
  empty_font_prefs.fixed_font_family_map.clear();
  empty_font_prefs.serif_font_family_map.clear();
  empty_font_prefs.sans_serif_font_family_map.clear();
  empty_font_prefs.cursive_font_family_map.clear();
  empty_font_prefs.fantasy_font_family_map.clear();
  empty_font_prefs.math_font_family_map.clear();

#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(FontCache::GetFontPrewarmer(), nullptr);
#endif

  {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
    test::ScopedTestFontPrewarmer prewarmer;
#endif
    WebView::ApplyWebPreferences(empty_font_prefs, web_view_impl);
    EXPECT_TRUE(font_settings.Get(GenericFontFamily::kSerif).empty());
    EXPECT_TRUE(font_settings.Get(GenericFontFamily::kSansSerif).empty());
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
    EXPECT_TRUE(prewarmer.PrewarmedFamilyNames().empty());
#endif
  }

  {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
    test::ScopedTestFontPrewarmer prewarmer;
#endif
    web_pref::WebPreferences default_prefs;
    WebView::ApplyWebPreferences(default_prefs, web_view_impl);
    EXPECT_EQ("Times New Roman", font_settings.Get(GenericFontFamily::kSerif));
    EXPECT_EQ("Arial", font_settings.Get(GenericFontFamily::kSansSerif));
#if BUILDFLAG(IS_WIN)
    ASSERT_EQ(2u, prewarmer.PrewarmedFamilyNames().size());
    EXPECT_EQ("Times New Roman", prewarmer.PrewarmedFamilyNames()[0]);
    EXPECT_EQ("Arial", prewarmer.PrewarmedFamilyNames()[1]);
#elif BUILDFLAG(IS_ANDROID)
    ASSERT_EQ(1u, prewarmer.PrewarmedFamilyNames().size());
    EXPECT_EQ("Arial", prewarmer.PrewarmedFamilyNames()[0]);
#endif
  }
}

TEST_F(WebViewTest, ViewportOverrideIntegratesDeviceMetricsOffsetAndScale) {
  RegisterMockedHttpURLLoad("200-by-300.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + "200-by-300.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(100, 150));

  gfx::Transform expected_matrix;
  expected_matrix.MakeIdentity();
  EXPECT_EQ(expected_matrix, web_view_impl->GetDeviceEmulationTransform());

  DeviceEmulationParams emulation_params;
  emulation_params.scale = 2.f;
  web_view_impl->EnableDeviceEmulation(emulation_params);
  expected_matrix = gfx::Transform::MakeScale(2.f);
  EXPECT_EQ(expected_matrix, web_view_impl->GetDeviceEmulationTransform());

  // Device metrics offset and scale are applied before viewport override.
  emulation_params.viewport_offset = gfx::PointF(5, 10);
  emulation_params.viewport_scale = 1.5f;
  web_view_impl->EnableDeviceEmulation(emulation_params);
  expected_matrix = gfx::Transform::MakeScale(1.5f);
  expected_matrix.Translate(-5, -10);
  expected_matrix.Scale(2.f);
  EXPECT_EQ(expected_matrix, web_view_impl->GetDeviceEmulationTransform());
}

TEST_F(WebViewTest, ViewportOverrideAdaptsToScaleAndScroll) {
  RegisterMockedHttpURLLoad("200-by-300.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad(base_url_ + "200-by-300.html");
  web_view_impl->MainFrameViewWidget()->Resize(gfx::Size(100, 150));
  SetViewportSize(gfx::Size(100, 150));
  LocalFrameView* frame_view =
      web_view_impl->MainFrameImpl()->GetFrame()->View();

  gfx::Transform expected_matrix;
  expected_matrix.MakeIdentity();
  EXPECT_EQ(expected_matrix, web_view_impl->GetDeviceEmulationTransform());

  // Initial transform takes current page scale and scroll position into
  // account.
  web_view_impl->SetPageScaleFactor(1.5f);
  frame_view->LayoutViewport()->SetScrollOffset(
      ScrollOffset(100, 150), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone, mojom::blink::ScrollBehavior::kInstant);

  DeviceEmulationParams emulation_params;
  emulation_params.viewport_offset = gfx::PointF(50, 55);
  emulation_params.viewport_scale = 2.f;
  web_view_impl->EnableDeviceEmulation(emulation_params);
  expected_matrix = gfx::Transform::MakeScale(2.f);
  expected_matrix.Translate(-50, -55);
  expected_matrix.Translate(100, 150);
  expected_matrix.Scale(1. / 1.5f);
  EXPECT_EQ(expected_matrix, web_view_impl->GetDeviceEmulationTransform());

  // Transform adapts to scroll changes.
  frame_view->LayoutViewport()->SetScrollOffset(
      ScrollOffset(50, 55), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone, mojom::blink::ScrollBehavior::kInstant);
  expected_matrix = gfx::Transform::MakeScale(2.f);
  expected_matrix.Translate(-50, -55);
  expected_matrix.Translate(50, 55);
  expected_matrix.Scale(1. / 1.5f);
  EXPECT_EQ(expected_matrix, web_view_impl->GetDeviceEmulationTransform());

  // Transform adapts to page scale changes.
  web_view_impl->SetPageScaleFactor(2.f);
  expected_matrix = gfx::Transform::MakeScale(2.f);
  expected_matrix.Translate(-50, -55);
  expected_matrix.Translate(50, 55);
  expected_matrix.Scale(1. / 2.f);
  EXPECT_EQ(expected_matrix, web_view_impl->GetDeviceEmulationTransform());
}

TEST_F(WebViewTest, ResizeForPrintingViewportUnits) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<style>"
                                     "  body { margin: 0px; }"
                                     "  #vw { width: 100vw; height: 100vh; }"
                                     "</style>"
                                     "<div id=vw></div>",
                                     base_url);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  Document* document = frame->GetFrame()->GetDocument();
  Element* vw_element = document->getElementById(AtomicString("vw"));

  EXPECT_EQ(800, vw_element->OffsetWidth());

  gfx::Size page_size(300, 360);

  WebPrintParams print_params((gfx::SizeF(page_size)));

  gfx::Size expected_size = page_size;

  frame->PrintBegin(print_params, WebNode());

  EXPECT_EQ(expected_size.width(), vw_element->OffsetWidth());
  EXPECT_EQ(expected_size.height(), vw_element->OffsetHeight());

  web_view->MainFrameWidget()->Resize(page_size);

  EXPECT_EQ(expected_size.width(), vw_element->OffsetWidth());
  EXPECT_EQ(expected_size.height(), vw_element->OffsetHeight());

  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  frame->PrintEnd();

  EXPECT_EQ(800, vw_element->OffsetWidth());
}

TEST_F(WebViewTest, WidthMediaQueryWithPageZoomAfterPrinting) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  web_view->MainFrameWidget()->SetZoomLevel(ZoomFactorToZoomLevel(2.0));

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<style>"
                                     "  @media (max-width: 600px) {"
                                     "    div { color: green }"
                                     "  }"
                                     "</style>"
                                     "<div id=d></div>",
                                     base_url);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  Document* document = frame->GetFrame()->GetDocument();
  Element* div = document->getElementById(AtomicString("d"));

  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      div->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  gfx::SizeF page_size(300, 360);

  WebPrintParams print_params(page_size);

  frame->PrintBegin(print_params, WebNode());
  frame->PrintEnd();

  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      div->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(WebViewTest, ViewportUnitsPrintingWithPageZoom) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  web_view->MainFrameWidget()->SetZoomLevel(ZoomFactorToZoomLevel(2.0));

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<style>"
                                     "  body { margin: 0 }"
                                     "  #t1 { width: 100% }"
                                     "  #t2 { width: 100vw }"
                                     "</style>"
                                     "<div id=t1></div>"
                                     "<div id=t2></div>",
                                     base_url);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  Document* document = frame->GetFrame()->GetDocument();
  Element* t1 = document->getElementById(AtomicString("t1"));
  Element* t2 = document->getElementById(AtomicString("t2"));

  EXPECT_EQ(400, t1->OffsetWidth());
  EXPECT_EQ(400, t2->OffsetWidth());

  gfx::Size page_size(600, 720);
  int expected_width = page_size.width();

  WebPrintParams print_params((gfx::SizeF(page_size)));

  frame->PrintBegin(print_params, WebNode());

  EXPECT_EQ(expected_width, t1->OffsetWidth());
  EXPECT_EQ(expected_width, t2->OffsetWidth());

  frame->PrintEnd();
}

TEST_F(WebViewTest, ResizeWithFixedPosCrash) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<div style='position:fixed;'></div>",
                                     base_url);
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  gfx::Size page_size(300, 360);
  WebPrintParams print_params((gfx::SizeF(page_size)));
  frame->PrintBegin(print_params, WebNode());
  web_view->MainFrameWidget()->Resize(page_size);
  frame->PrintEnd();
}

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
class OverlayScrollbarWebViewTest : public WebViewTest {
 protected:
  void SetUp() override {
    WebViewTest::SetUp();
    if (!non_overlay_scrollbars_.IsSuccessful()) {
      GTEST_SKIP();
    }
  }

  void TearDown() override {
    if (WebViewImpl* web_view = web_view_helper_.GetWebView()) {
      auto renderer_preferences = web_view->GetRendererPreferences();
      renderer_preferences.use_overlay_scrollbar = false;
      web_view->SetRendererPreferences(renderer_preferences);
      UpdateAllLifecyclePhases();
    }
    WebViewTest::TearDown();
  }

 private:
  ScopedMockOverlayScrollbars non_overlay_scrollbars_{false};
};

// Verifies that `Page::UsesOverlayScrollbarsChanged()` does not get called
// when the overlay settings did not change.
TEST_F(OverlayScrollbarWebViewTest,
       UnchangedOverlayScrollbarPreferenceKeepsScrollbars) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<style>body { margin: 0; height: 3000px; }</style>", base_url);
  UpdateAllLifecyclePhases();

  auto renderer_preferences = web_view->GetRendererPreferences();
  renderer_preferences.use_overlay_scrollbar = false;
  web_view->SetRendererPreferences(renderer_preferences);
  UpdateAllLifecyclePhases();

  auto* layout_viewport =
      web_view->MainFrameImpl()->GetFrameView()->LayoutViewport();
  auto* vertical_scrollbar = layout_viewport->VerticalScrollbar();
  ASSERT_NE(nullptr, vertical_scrollbar);

  web_view->SetRendererPreferences(renderer_preferences);

  // If `Page::UsesOverlayScrollbarsChanged()` were called, the existing
  // scrollbar would have been removed for reconstruction.
  EXPECT_EQ(vertical_scrollbar, layout_viewport->VerticalScrollbar());
}

// Verifies that `Page::UsesOverlayScrollbarsChanged()` does get called
// when the overlay settings change.
TEST_F(OverlayScrollbarWebViewTest,
       ChangedOverlayScrollbarPreferenceUpdatesScrollbar) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<style>body { margin: 0; height: 3000px; }</style>", base_url);
  UpdateAllLifecyclePhases();

  auto renderer_preferences = web_view->GetRendererPreferences();
  renderer_preferences.use_overlay_scrollbar = false;
  web_view->SetRendererPreferences(renderer_preferences);
  UpdateAllLifecyclePhases();

  auto* layout_viewport =
      web_view->MainFrameImpl()->GetFrameView()->LayoutViewport();
  ASSERT_NE(nullptr, layout_viewport->VerticalScrollbar());
  ASSERT_FALSE(layout_viewport->VerticalScrollbar()->IsOverlayScrollbar());

  renderer_preferences.use_overlay_scrollbar = true;
  web_view->SetRendererPreferences(renderer_preferences);
  UpdateAllLifecyclePhases();

  // After calling `Page::UsesOverlayScrollbarsChanged()`, the page
  // will now have overlay scrollbars.
  ASSERT_NE(nullptr, layout_viewport->VerticalScrollbar());
  EXPECT_TRUE(layout_viewport->VerticalScrollbar()->IsOverlayScrollbar());
}
#endif  // (BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN))

TEST_F(WebViewTest, DeviceEmulationResetScrollbars) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameViewWidget()->Resize(gfx::Size(800, 600));

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<!doctype html>"
                                     "<meta name='viewport'"
                                     "    content='width=device-width'>"
                                     "<style>"
                                     "  body {margin: 0px; height:3000px;}"
                                     "</style>",
                                     base_url);
  UpdateAllLifecyclePhases();

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  auto* frame_view = frame->GetFrameView();
  EXPECT_FALSE(
      frame_view->LayoutViewport()->VisualViewportSuppliesScrollbars());
  EXPECT_NE(nullptr, frame_view->LayoutViewport()->VerticalScrollbar());

  DeviceEmulationParams params;
  params.screen_type = mojom::EmulatedScreenType::kMobile;
  params.device_scale_factor = 0;
  params.scale = 1;

  web_view->EnableDeviceEmulation(params);

  // The visual viewport should now proivde the scrollbars instead of the view.
  EXPECT_TRUE(frame_view->LayoutViewport()->VisualViewportSuppliesScrollbars());
  EXPECT_EQ(nullptr, frame_view->LayoutViewport()->VerticalScrollbar());

  web_view->DisableDeviceEmulation();

  // The view should once again provide the scrollbars.
  EXPECT_FALSE(
      frame_view->LayoutViewport()->VisualViewportSuppliesScrollbars());
  EXPECT_NE(nullptr, frame_view->LayoutViewport()->VerticalScrollbar());
}

TEST_F(WebViewTest, SetZoomLevelWhilePluginFocused) {
  class PluginCreatingWebFrameClient
      : public frame_test_helpers::TestWebFrameClient {
   public:
    // WebLocalFrameClient overrides:
    WebPlugin* CreatePlugin(const WebPluginParams& params) override {
      return new FakeWebPlugin(params);
    }
  };
  PluginCreatingWebFrameClient frame_client;
  WebViewImpl* web_view = web_view_helper_.Initialize(&frame_client);
  WebURL base_url = url_test_helpers::ToKURL("https://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<!DOCTYPE html><html><body>"
      "<object type='application/x-webkit-test-plugin'></object>"
      "</body></html>",
      base_url);
  // Verify the plugin is loaded.
  LocalFrame* main_frame = web_view->MainFrameImpl()->GetFrame();
  auto* plugin_element =
      To<HTMLObjectElement>(main_frame->GetDocument()->body()->firstChild());
  EXPECT_TRUE(plugin_element->OwnedPlugin());
  // Focus the plugin element, and then change the zoom level on the WebView.
  plugin_element->Focus();
  EXPECT_FLOAT_EQ(1.0f, main_frame->LayoutZoomFactor());
  web_view->MainFrameWidget()->SetZoomLevel(-1.0);
  // Even though the plugin is focused, the entire frame's zoom factor should
  // still be updated.
  EXPECT_FLOAT_EQ(5.0f / 6.0f, main_frame->LayoutZoomFactor());
  web_view_helper_.Reset();  // Remove dependency on locally scoped client.
}

// Tests that a layout update that detaches a plugin doesn't crash if the
// plugin tries to execute script while being destroyed, and that script
// execution is forbidden during plugin disposal.
TEST_F(WebViewTest, DetachPluginInLayout) {
  class ScriptInDestroyPlugin : public FakeWebPlugin {
   public:
    ScriptInDestroyPlugin(WebLocalFrame* frame,
                          const WebPluginParams& params,
                          bool* destroyed)
        : FakeWebPlugin(params), frame_(frame), destroyed_(destroyed) {}

    // WebPlugin overrides:
    void Destroy() override {
      *destroyed_ = true;
      frame_->ExecuteScript(WebScriptSource("console.log('done')"));
      // Deletes this.
      FakeWebPlugin::Destroy();
    }

   private:
    raw_ptr<WebLocalFrame, UnprotectedInRelease | DanglingUntriaged>
        frame_;  // Unowned
    raw_ptr<bool> destroyed_;
  };

  class PluginCreatingWebFrameClient
      : public frame_test_helpers::TestWebFrameClient {
   public:
    // WebLocalFrameClient overrides:
    WebPlugin* CreatePlugin(const WebPluginParams& params) override {
      return new ScriptInDestroyPlugin(Frame(), params, &plugin_destroyed_);
    }

    // frame_test_helpers::TestWebFrameClient overrides:
    void DidAddMessageToConsole(const WebConsoleMessage& message,
                                const WebString& source_name,
                                unsigned source_line,
                                const WebString& stack_trace) override {
      message_ = message.text;
    }

    const String& Message() const { return message_; }
    bool PluginDestroyed() const { return plugin_destroyed_; }

   private:
    String message_;
    bool plugin_destroyed_ = false;
  };

  PluginCreatingWebFrameClient frame_client;
  WebViewImpl* web_view = web_view_helper_.Initialize(&frame_client);
  WebURL base_url = url_test_helpers::ToKURL("https://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<!DOCTYPE html><html><body>"
      "<object type='application/x-webkit-test-plugin'></object>"
      "</body></html>",
      base_url);
  // Verify the plugin is loaded.
  LocalFrame* main_frame = web_view->MainFrameImpl()->GetFrame();
  auto* plugin_element =
      To<HTMLObjectElement>(main_frame->GetDocument()->body()->firstChild());
  EXPECT_TRUE(plugin_element->OwnedPlugin());

  plugin_element->style()->setCSSText(main_frame->DomWindow(), "display: none",
                                      ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(plugin_element->OwnedPlugin());
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(plugin_element->OwnedPlugin());
  EXPECT_TRUE(frame_client.PluginDestroyed());
  EXPECT_TRUE(frame_client.Message().IsNull());
  web_view_helper_.Reset();  // Remove dependency on locally scoped client.
}

// Check that first input delay is correctly reported to the document.
TEST_F(WebViewTest, FirstInputDelayReported) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<html><body></body></html>", base_url);

  LocalFrame* main_frame = web_view->MainFrameImpl()->GetFrame();
  ASSERT_NE(nullptr, main_frame);

  Document* document = main_frame->GetDocument();
  ASSERT_NE(nullptr, document);

  base::TimeTicks start_time = base::TimeTicks::Now();
  task_environment_.FastForwardBy(base::Milliseconds(70));

  InteractiveDetector* interactive_detector =
      GetTestInteractiveDetector(*document);

  EXPECT_FALSE(interactive_detector->GetFirstInputDelay().has_value());

  WebKeyboardEvent key_event1(WebInputEvent::Type::kRawKeyDown,
                              WebInputEvent::kNoModifiers,
                              WebInputEvent::GetStaticTimeStampForTests());
  key_event1.dom_key = ui::DomKey::FromCharacter(' ');
  key_event1.windows_key_code = VKEY_SPACE;
  key_event1.SetTimeStamp(base::TimeTicks::Now());
  task_environment_.FastForwardBy(base::Milliseconds(50));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event1, ui::LatencyInfo()));

  EXPECT_TRUE(interactive_detector->GetFirstInputDelay().has_value());
  EXPECT_NEAR(50,
              (*interactive_detector->GetFirstInputDelay()).InMillisecondsF(),
              0.01);
  EXPECT_EQ(70, (*interactive_detector->GetFirstInputTimestamp() - start_time)
                    .InMillisecondsF());

  // Sending a second event won't change the FirstInputDelay.
  WebKeyboardEvent key_event2(WebInputEvent::Type::kRawKeyDown,
                              WebInputEvent::kNoModifiers,
                              WebInputEvent::GetStaticTimeStampForTests());
  key_event2.dom_key = ui::DomKey::FromCharacter(' ');
  key_event2.windows_key_code = VKEY_SPACE;
  task_environment_.FastForwardBy(base::Milliseconds(60));
  key_event2.SetTimeStamp(base::TimeTicks::Now());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event2, ui::LatencyInfo()));

  EXPECT_NEAR(50,
              (*interactive_detector->GetFirstInputDelay()).InMillisecondsF(),
              0.01);
  EXPECT_EQ(70, (*interactive_detector->GetFirstInputTimestamp() - start_time)
                    .InMillisecondsF());
}

TEST_F(WebViewTest, InputDelayReported) {
  task_environment_.FastForwardBy(base::Milliseconds(50));

  WebViewImpl* web_view = web_view_helper_.Initialize();

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<html><body></body></html>", base_url);

  LocalFrame* main_frame = web_view->MainFrameImpl()->GetFrame();
  ASSERT_NE(nullptr, main_frame);
  Document* document = main_frame->GetDocument();
  ASSERT_NE(nullptr, document);
  GetTestInteractiveDetector(*document);

  task_environment_.FastForwardBy(base::Milliseconds(70));

  base::HistogramTester histogram_tester;
  WebKeyboardEvent key_event1(WebInputEvent::Type::kRawKeyDown,
                              WebInputEvent::kNoModifiers,
                              WebInputEvent::GetStaticTimeStampForTests());
  key_event1.dom_key = ui::DomKey::FromCharacter(' ');
  key_event1.windows_key_code = VKEY_SPACE;
  key_event1.SetTimeStamp(base::TimeTicks::Now());
  task_environment_.FastForwardBy(base::Milliseconds(50));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event1, ui::LatencyInfo()));

  WebKeyboardEvent key_event2(WebInputEvent::Type::kRawKeyDown,
                              WebInputEvent::kNoModifiers,
                              WebInputEvent::GetStaticTimeStampForTests());
  key_event2.dom_key = ui::DomKey::FromCharacter(' ');
  key_event2.windows_key_code = VKEY_SPACE;
  key_event2.SetTimeStamp(base::TimeTicks::Now());
  task_environment_.FastForwardBy(base::Milliseconds(50));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event2, ui::LatencyInfo()));

  WebKeyboardEvent key_event3(WebInputEvent::Type::kRawKeyDown,
                              WebInputEvent::kNoModifiers,
                              WebInputEvent::GetStaticTimeStampForTests());
  key_event3.dom_key = ui::DomKey::FromCharacter(' ');
  key_event3.windows_key_code = VKEY_SPACE;
  key_event3.SetTimeStamp(base::TimeTicks::Now());
  task_environment_.FastForwardBy(base::Milliseconds(70));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event3, ui::LatencyInfo()));

  histogram_tester.ExpectTotalCount("PageLoad.InteractiveTiming.InputDelay3",
                                    3);
  histogram_tester.ExpectBucketCount("PageLoad.InteractiveTiming.InputDelay3",
                                     50, 2);
  histogram_tester.ExpectBucketCount("PageLoad.InteractiveTiming.InputDelay3",
                                     70, 1);

  histogram_tester.ExpectTotalCount(
      "PageLoad.InteractiveTiming.InputTimestamp3", 3);
  histogram_tester.ExpectBucketCount(
      "PageLoad.InteractiveTiming.InputTimestamp3", 70, 1);
  histogram_tester.ExpectBucketCount(
      "PageLoad.InteractiveTiming.InputTimestamp3", 120, 1);
  histogram_tester.ExpectBucketCount(
      "PageLoad.InteractiveTiming.InputTimestamp3", 170, 1);
}

// TODO: Improve this test to receive real input sequences and avoid hacks.
// Check that first input delay is correctly reported to the document when the
// first input is a pointer down event, and we receive a pointer up event.
TEST_F(WebViewTest, PointerDownUpFirstInputDelay) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<html><body></body></html>", base_url);
  // Add an event listener for pointerdown to ensure it is not optimized out
  // before reaching the EventDispatcher.
  WebLocalFrame* frame = web_view_helper_.LocalMainFrame();
  frame->ExecuteScript(
      WebScriptSource("addEventListener('pointerdown', function() {});"));

  LocalFrame* main_frame = web_view->MainFrameImpl()->GetFrame();
  ASSERT_NE(nullptr, main_frame);

  Document* document = main_frame->GetDocument();
  ASSERT_NE(nullptr, document);

  base::TimeTicks start_time = base::TimeTicks::Now();
  task_environment_.FastForwardBy(base::Milliseconds(70));

  InteractiveDetector* interactive_detector =
      GetTestInteractiveDetector(*document);

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_down.SetTimeStamp(base::TimeTicks::Now());
  // Set this to the left button, needed for testing to behave properly.
  pointer_down.SetModifiers(WebInputEvent::kLeftButtonDown);
  pointer_down.button = WebPointerProperties::Button::kLeft;
  task_environment_.FastForwardBy(base::Milliseconds(50));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));

  // We don't know if this pointer event will result in a scroll or not, so we
  // can't report its delay. We don't consider a scroll to be meaningful input.
  EXPECT_FALSE(interactive_detector->GetFirstInputDelay().has_value());

  // When we receive a pointer up, we report the delay of the pointer down.
  WebPointerEvent pointer_up(
      WebInputEvent::Type::kPointerUp,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  task_environment_.FastForwardBy(base::Milliseconds(60));
  pointer_up.SetTimeStamp(base::TimeTicks::Now());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_up, ui::LatencyInfo()));

  EXPECT_NEAR(50,
              (*interactive_detector->GetFirstInputDelay()).InMillisecondsF(),
              0.01);
  EXPECT_EQ(70, (*interactive_detector->GetFirstInputTimestamp() - start_time)
                    .InMillisecondsF());
}

// We need a way for JS to advance the mock clock. Hook into console.log, so
// that logging advances the clock by |event_handling_delay| seconds.
class MockClockAdvancingWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  MockClockAdvancingWebFrameClient(
      base::test::TaskEnvironment& task_environment,
      base::TimeDelta event_handling_delay)
      : task_environment_(task_environment),
        event_handling_delay_(event_handling_delay) {}
  // frame_test_helpers::TestWebFrameClient overrides:
  void DidAddMessageToConsole(const WebConsoleMessage& message,
                              const WebString& source_name,
                              unsigned source_line,
                              const WebString& stack_trace) override {
    task_environment_->FastForwardBy(event_handling_delay_);
  }

 private:
  const raw_ref<base::test::TaskEnvironment,
                UnprotectedInRelease | DanglingUntriaged>
      task_environment_;
  base::TimeDelta event_handling_delay_;
};

// Check that the input delay is correctly reported to the document.
TEST_F(WebViewTest, FirstInputDelayExcludesProcessingTime) {
  // Page load timing logic depends on the time not being zero.
  task_environment_.FastForwardBy(base::Milliseconds(1));
  MockClockAdvancingWebFrameClient frame_client(task_environment_,
                                                base::Milliseconds(6000));
  WebViewImpl* web_view = web_view_helper_.Initialize(&frame_client);
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<html><body></body></html>", base_url);

  LocalFrame* main_frame = web_view->MainFrameImpl()->GetFrame();
  ASSERT_NE(nullptr, main_frame);

  Document* document = main_frame->GetDocument();
  ASSERT_NE(nullptr, document);

  WebLocalFrame* frame = web_view_helper_.LocalMainFrame();
  // console.log will advance the mock clock.
  frame->ExecuteScript(
      WebScriptSource("document.addEventListener('keydown', "
                      "() => {console.log('advancing timer');})"));

  InteractiveDetector* interactive_detector =
      GetTestInteractiveDetector(*document);

  WebKeyboardEvent key_event(WebInputEvent::Type::kRawKeyDown,
                             WebInputEvent::kNoModifiers,
                             WebInputEvent::GetStaticTimeStampForTests());
  key_event.dom_key = ui::DomKey::FromCharacter(' ');
  key_event.windows_key_code = VKEY_SPACE;
  key_event.SetTimeStamp(base::TimeTicks::Now());

  task_environment_.FastForwardBy(base::Milliseconds(5000));

  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(key_event, ui::LatencyInfo()));

  EXPECT_TRUE(interactive_detector->GetFirstInputDelay().has_value());
  base::TimeDelta first_input_delay =
      *interactive_detector->GetFirstInputDelay();
  EXPECT_EQ(5000, first_input_delay.InMillisecondsF());

  web_view_helper_.Reset();  // Remove dependency on locally scoped client.
}

TEST_F(WebViewTest, RootLayerAttachment) {
  WebView* web_view = web_view_helper_.InitializeAndLoad("about:blank");

  // Do a lifecycle update that includes compositing but not paint. Hit test
  // events are an example of a real case where this occurs
  // (see: WebViewTest::ClientTapHandling).
  web_view->MainFrameWidget()->UpdateLifecycle(WebLifecycleUpdate::kPrePaint,
                                               DocumentUpdateReason::kTest);

  // Layers (including the root layer) should not be attached until the paint
  // lifecycle phase.
  cc::LayerTreeHost* layer_tree_host = web_view_helper_.GetLayerTreeHost();
  EXPECT_FALSE(layer_tree_host->root_layer());

  // Do a full lifecycle update and ensure that the root layer has been added.
  web_view->MainFrameWidget()->UpdateLifecycle(WebLifecycleUpdate::kAll,
                                               DocumentUpdateReason::kTest);
  EXPECT_TRUE(layer_tree_host->root_layer());
}

TEST_F(WebViewTest, ForceDarkModeInvalidatesPaint) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 500));
  UpdateAllLifecyclePhases();

  Document* document = web_view->MainFrameImpl()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  web_view->GetSettings()->SetForceDarkModeEnabled(true);
  EXPECT_TRUE(document->GetLayoutView()->ShouldDoFullPaintInvalidation());
}

// Regression test for https://crbug.com/1012068
TEST_F(WebViewTest, LongPressImageAndThenLongTapImage) {
  RegisterMockedHttpURLLoad("long_press_image.html");

  WebViewImpl* web_view =
      web_view_helper_.InitializeAndLoad(base_url_ + "long_press_image.html");
  web_view->SettingsImpl()->SetAlwaysShowContextMenuOnTouch(false);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebGestureEvent event(WebInputEvent::Type::kGestureLongPress,
                        WebInputEvent::kNoModifiers,
                        WebInputEvent::GetStaticTimeStampForTests(),
                        WebGestureDevice::kTouchscreen);
  event.SetPositionInWidget(gfx::PointF(10, 10));

  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(event, ui::LatencyInfo())));
  EXPECT_TRUE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));

  WebGestureEvent tap_event(WebInputEvent::Type::kGestureLongTap,
                            WebInputEvent::kNoModifiers,
                            WebInputEvent::GetStaticTimeStampForTests(),
                            WebGestureDevice::kTouchscreen);
  tap_event.SetPositionInWidget(gfx::PointF(10, 10));

  EXPECT_EQ(WebInputEventResult::kNotHandled,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(tap_event, ui::LatencyInfo())));
  EXPECT_TRUE(
      web_view->GetPage()->GetContextMenuController().ContextMenuNodeForFrame(
          web_view->MainFrameImpl()->GetFrame()));
}

// Regression test for http://crbug.com/41562
TEST_F(WebViewTest, UpdateTargetURLWithInvalidURL) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  const KURL invalid_kurl("http://");
  web_view->UpdateTargetURL(blink::WebURL(invalid_kurl),
                            /* fallback_url=*/blink::WebURL());
  EXPECT_EQ(invalid_kurl, web_view->target_url_);
}

// Regression test for https://crbug.com/1112987
TEST_P(WebViewTestTouchDragEndContextMenuWithPointerType,
       LongPressThenLongTapLinkInIframeStartsContextMenu) {
  RegisterMockedHttpURLLoad("long_press_link_in_iframe.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_link_in_iframe.html");
  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  const bool set_touch_drag_end_context_menu = std::get<0>(GetParam());
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(
      set_touch_drag_end_context_menu);
  web_view->GetPage()->GetFocusController().SetActive(true);
  web_view->GetPage()->GetFocusController().SetFocused(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  Document* document = frame->GetFrame()->GetDocument();
  Element* child_frame = document->getElementById(AtomicString("childframe"));
  DCHECK(child_frame);
  Document* child_document =
      To<HTMLIFrameElement>(child_frame)->contentDocument();
  Element* anchor = child_document->getElementById(AtomicString("anchorTag"));
  const gfx::PointF center = GetElementCenterPointInFrame(
      anchor, To<WebLocalFrameImpl>(
                  web_view->MainFrame()->FirstChild()->ToWebLocalFrame()));
  const WebPointerProperties::PointerType primary_pointer_type(
      std::get<1>(GetParam()));

  WebGestureEvent longpress_event(WebInputEvent::Type::kGestureLongPress,
                                  WebInputEvent::kNoModifiers,
                                  WebInputEvent::GetStaticTimeStampForTests(),
                                  WebGestureDevice::kTouchscreen);
  longpress_event.SetPositionInWidget(center);
  longpress_event.primary_pointer_type = primary_pointer_type;
  EXPECT_EQ(WebInputEventResult::kHandledSystem,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(longpress_event, ui::LatencyInfo())));

  WebGestureEvent tap_event(WebInputEvent::Type::kGestureLongTap,
                            WebInputEvent::kNoModifiers,
                            WebInputEvent::GetStaticTimeStampForTests(),
                            WebGestureDevice::kTouchscreen);
  tap_event.SetPositionInWidget(center);
  tap_event.primary_pointer_type = primary_pointer_type;

  // If touch-drag-and-context-menu is enabled, we expect an ongoing drag
  // operation at the moment a tap is dispatched.  This changes the outcome of
  // the tap event-handler below to "suppressed".
  WebInputEventResult expected_tap_handling_result =
      RuntimeEnabledFeatures::TouchDragAndContextMenuEnabled() ||
              set_touch_drag_end_context_menu
          ? WebInputEventResult::kHandledSuppressed
          : WebInputEventResult::kNotHandled;
  EXPECT_EQ(expected_tap_handling_result,
            web_view->MainFrameWidget()->HandleInputEvent(
                WebCoalescedInputEvent(tap_event, ui::LatencyInfo())));
  if (set_touch_drag_end_context_menu) {
    web_view->MainFrameViewWidget()->DragSourceEndedAt(
        center, center, ui::mojom::blink::DragOperation::kNone,
        base::DoNothing());
  }
  EXPECT_EQ("anchor contextmenu",
            web_view->MainFrameImpl()->GetDocument().Title());
}

TEST_F(WebViewTest, SetHistoryLengthAndOffset) {
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();

  // No history to merge; one committed page.
  web_view_impl->SetHistoryListFromNavigation(0, 1);
  EXPECT_EQ(1, web_view_impl->HistoryBackListCount() +
                   web_view_impl->HistoryForwardListCount() + 1);
  EXPECT_EQ(0, web_view_impl->HistoryBackListCount());

  // History of length 1 to merge; one committed page.
  web_view_impl->SetHistoryListFromNavigation(1, 2);
  EXPECT_EQ(2, web_view_impl->HistoryBackListCount() +
                   web_view_impl->HistoryForwardListCount() + 1);
  EXPECT_EQ(1, web_view_impl->HistoryBackListCount());
}

// PopupWidgetImpl should inherit emulation params from the parent.
TEST_F(WebViewTest, EmulatingPopupRect) {
  // Some platforms don't support PagePopups so just return.
  if (!RuntimeEnabledFeatures::PagePopupEnabled()) {
    return;
  }
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(),
                                     "<html><div id=\"container\">"
                                     "   <select id=\"select\">"
                                     "     <option>1</option>"
                                     "     <option>2</option>"
                                     "   </select></div>"
                                     "</html>",
                                     base_url);

  LocalFrame* frame = web_view->MainFrameImpl()->GetFrame();
  auto* select = To<HTMLSelectElement>(
      frame->GetDocument()->getElementById(AtomicString("select")));
  ASSERT_TRUE(select);

  // Real screen rect set to 800x600.
  gfx::Rect screen_rect(800, 600);
  // Real widget and window screen rects.
  gfx::Rect window_screen_rect(1, 2, 137, 139);
  gfx::Rect widget_screen_rect(5, 7, 57, 59);

  blink::VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.new_size_device_px = gfx::Size(400, 300);
  visual_properties.visible_viewport_size_device_px = gfx::Size(400, 300);
  visual_properties.screen_infos.mutable_current().rect = gfx::Rect(800, 600);

  web_view->MainFrameWidget()->ApplyVisualProperties(visual_properties);

  // Verify screen rect will be set.
  EXPECT_EQ(gfx::Rect(web_view->MainFrameWidget()->GetScreenInfo().rect),
            screen_rect);

  auto* menu = MakeGarbageCollected<InternalPopupMenu>(
      MakeGarbageCollected<EmptyChromeClient>(), *select);
  {
    // Make a popup widget.
    WebPagePopupImpl* popup = web_view->OpenPagePopup(menu);

    // Fake that the browser showed it.
    popup->DidShowPopup();

    // Set its size.
    popup->SetScreenRects(widget_screen_rect, window_screen_rect);

    // The WindowScreenRect, WidgetScreenRect, and ScreenRect are all available
    // to the popup.
    EXPECT_EQ(window_screen_rect, gfx::Rect(popup->WindowRect()));
    EXPECT_EQ(widget_screen_rect, gfx::Rect(popup->ViewRect()));
    EXPECT_EQ(screen_rect, gfx::Rect(popup->GetScreenInfo().rect));

    popup->ClosePopup();
  }

  // Enable device emulation on the parent widget.
  DeviceEmulationParams emulation_params;
  gfx::Rect emulated_widget_rect(150, 160, 980, 1200);
  // In mobile emulation the WindowScreenRect and ScreenRect are both set to
  // match the WidgetScreenRect, which we set here.
  emulation_params.screen_type = mojom::EmulatedScreenType::kMobile;
  emulation_params.view_size = emulated_widget_rect.size();
  emulation_params.view_position = emulated_widget_rect.origin();
  web_view->EnableDeviceEmulation(emulation_params);

  {
    // Make a popup again. It should inherit device emulation params.
    WebPagePopupImpl* popup = web_view->OpenPagePopup(menu);

    // Fake that the browser showed it.
    popup->DidShowPopup();

    // Set its size again.
    popup->SetScreenRects(widget_screen_rect, window_screen_rect);

    // This time, the position of the WidgetScreenRect and WindowScreenRect
    // should be affected by emulation params.
    // TODO(danakj): This means the popup sees the top level widget at the
    // emulated position *plus* the real position. Whereas the top level
    // widget will see itself at the emulation position. Why this inconsistency?
    int window_x = emulated_widget_rect.x() + window_screen_rect.x();
    int window_y = emulated_widget_rect.y() + window_screen_rect.y();
    EXPECT_EQ(window_x, popup->WindowRect().x());
    EXPECT_EQ(window_y, popup->WindowRect().y());

    int widget_x = emulated_widget_rect.x() + widget_screen_rect.x();
    int widget_y = emulated_widget_rect.y() + widget_screen_rect.y();
    EXPECT_EQ(widget_x, popup->ViewRect().x());
    EXPECT_EQ(widget_y, popup->ViewRect().y());

    // TODO(danakj): Why don't the sizes get changed by emulation? The comments
    // that used to be in this test suggest that the sizes used to change, and
    // we were testing for that. But now we only test for positions changing?
    EXPECT_EQ(window_screen_rect.width(), popup->WindowRect().width());
    EXPECT_EQ(window_screen_rect.height(), popup->WindowRect().height());
    EXPECT_EQ(widget_screen_rect.width(), popup->ViewRect().width());
    EXPECT_EQ(widget_screen_rect.height(), popup->ViewRect().height());
    EXPECT_EQ(emulated_widget_rect,
              gfx::Rect(web_view->MainFrameWidget()->ViewRect()));
    EXPECT_EQ(emulated_widget_rect,
              gfx::Rect(web_view->MainFrameWidget()->WindowRect()));

    // TODO(danakj): Why isn't the ScreenRect visible to the popup an emulated
    // value? The ScreenRect has been changed by emulation as demonstrated
    // below.
    EXPECT_EQ(gfx::Rect(800, 600), gfx::Rect(popup->GetScreenInfo().rect));
    EXPECT_EQ(emulated_widget_rect,
              gfx::Rect(web_view->MainFrameWidget()->GetScreenInfo().rect));

    popup->ClosePopup();
  }
}

TEST_F(WebViewTest, PopupConstrainedByLineOfDeathAndWorkArea) {
  if (!RuntimeEnabledFeatures::PagePopupEnabled()) {
    return;
  }
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  StringBuilder html;
  html.Append("<!DOCTYPE html><select id='select'>");
  for (int i = 0; i < 30; ++i) {
    html.Append("<option>Option</option>");
  }
  html.Append("</select>");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(), html.Utf8(),
                                     base_url);

  // Set up an 800x600 screen with a 40px taskbar at the bottom (work area
  // height 560) and position the main frame widget near the bottom of the
  // screen at y = 400 (line of death = 400).
  const int kLineOfDeath = 400;
  const int kWorkAreaBottom = 560;
  blink::VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.new_size_device_px = gfx::Size(400, 160);
  visual_properties.visible_viewport_size_device_px = gfx::Size(400, 160);
  visual_properties.screen_infos.mutable_current().rect = gfx::Rect(800, 600);
  visual_properties.screen_infos.mutable_current().available_rect =
      gfx::Rect(0, 0, 800, kWorkAreaBottom);
  web_view->MainFrameWidget()->ApplyVisualProperties(visual_properties);
  static_cast<WebFrameWidgetImpl*>(web_view->MainFrameViewWidget())
      ->SetScreenRects(gfx::Rect(0, kLineOfDeath, 400, 160),
                       gfx::Rect(0, kLineOfDeath - 50, 400, 210));
  UpdateAllLifecyclePhases();

  LocalFrame* frame = web_view->MainFrameImpl()->GetFrame();
  auto* select = To<HTMLSelectElement>(
      frame->GetDocument()->getElementById(AtomicString("select")));
  ASSERT_TRUE(select);

  auto* menu = MakeGarbageCollected<InternalPopupMenu>(
      &frame->GetPage()->GetChromeClient(), *select);
  scoped_refptr<WebPagePopupImpl> popup = web_view->OpenPagePopup(menu);
  ASSERT_TRUE(popup);
  popup->DidShowPopup();

  // Because available space above the <select> is constrained by the line of
  // death (400), there is more space below the <select> than above it. The
  // popup should open below the <select> and fit above the taskbar (560).
  gfx::Rect popup_rect = popup->WindowRect();
  EXPECT_GE(popup_rect.y(), kLineOfDeath);
  EXPECT_LE(popup_rect.bottom(), kWorkAreaBottom);

  // Verify that GetScreenInfos does not crash if opener_web_view_ is cleared.
  web_view->CleanupPagePopup();
  Document* popup_doc = popup->GetDocument().Unwrap<Document>();
  EXPECT_FALSE(popup_doc->GetPage()
                   ->GetChromeClient()
                   .GetScreenInfos(*popup_doc->GetFrame())
                   .current()
                   .available_rect.IsEmpty());

  popup->ClosePopup();
}

TEST_F(WebViewTest, PopupBrowserConstrainedResize) {
  if (!RuntimeEnabledFeatures::PagePopupEnabled()) {
    return;
  }
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  StringBuilder html;
  html.Append("<!DOCTYPE html><select id='select'>");
  for (int i = 0; i < 10; ++i) {
    html.Append(i == 9 ? "<option selected>Long option text</option>"
                       : "<option>Long option text</option>");
  }
  html.Append("</select>");
  frame_test_helpers::LoadHTMLString(web_view->MainFrameImpl(), html.Utf8(),
                                     base_url);

  blink::VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.new_size_device_px = gfx::Size(400, 400);
  visual_properties.visible_viewport_size_device_px = gfx::Size(400, 400);
  visual_properties.screen_infos.mutable_current().rect = gfx::Rect(800, 600);
  visual_properties.screen_infos.mutable_current().available_rect =
      gfx::Rect(0, 0, 800, 600);
  web_view->MainFrameWidget()->ApplyVisualProperties(visual_properties);
  UpdateAllLifecyclePhases();

  LocalFrame* frame = web_view->MainFrameImpl()->GetFrame();
  auto* select = To<HTMLSelectElement>(
      frame->GetDocument()->getElementById(AtomicString("select")));
  ASSERT_TRUE(select);

  auto* menu = MakeGarbageCollected<InternalPopupMenu>(
      &frame->GetPage()->GetChromeClient(), *select);
  WebPagePopupImpl* popup = web_view->OpenPagePopup(menu);
  ASSERT_TRUE(popup);
  popup->DidShowPopup();

  gfx::Rect initial_rect = popup->WindowRect();
  ASSERT_GT(initial_rect.height(), 60);

  // Simulate the browser constraining the popup's y position and height (e.g.
  // for an OOPIF popup).
  const int kConstrainedY = initial_rect.y() + 50;
  const int kConstrainedHeight = 60;
  gfx::Rect constrained_rect(initial_rect.x(), kConstrainedY,
                             initial_rect.width(), kConstrainedHeight);
  popup->SetScreenRects(constrained_rect, constrained_rect);
  popup->Resize(constrained_rect.size());
  Document* popup_doc = popup->GetDocument().Unwrap<Document>();
  popup_doc->GetPage()->Animate(base::TimeTicks::Now());
  popup->UpdateLifecycle(WebLifecycleUpdate::kAll, DocumentUpdateReason::kTest);

  // The internal listbox should shrink and scroll the selected option into
  // view.
  EXPECT_EQ(popup->WindowRect().y(), kConstrainedY);
  EXPECT_EQ(popup->WindowRect().height(), kConstrainedHeight);
  auto* internal_select = popup_doc->QuerySelector(AtomicString("select"));
  ASSERT_TRUE(internal_select);
  EXPECT_EQ(internal_select->OffsetHeight(), kConstrainedHeight);
  EXPECT_GT(internal_select->scrollTop(), 0);

  popup->ClosePopup();
}

TEST_F(WebViewTest, HiddenButPaintingIsSentToObservers) {
  // kHiddenButPainting should be sent to observers from both the visible and
  // hidden states.
  WebViewImpl* web_view = web_view_helper_.Initialize();
  MockWebViewObserver observer(web_view);

  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);
  EXPECT_EQ(observer.page_visibility_and_clear(),
            mojom::blink::PageVisibilityState::kHidden);

  web_view->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHiddenButPainting,
      /*is_initial_state=*/false);
  EXPECT_EQ(observer.page_visibility_and_clear(),
            mojom::blink::PageVisibilityState::kHiddenButPainting);

  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);
  EXPECT_EQ(observer.page_visibility_and_clear(),
            mojom::blink::PageVisibilityState::kVisible);

  web_view->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHiddenButPainting,
      /*is_initial_state=*/false);
  EXPECT_EQ(observer.page_visibility_and_clear(),
            mojom::blink::PageVisibilityState::kHiddenButPainting);

  web_view->RemoveObserver(&observer);
}

TEST_F(WebViewTest, HiddenButPaintingPageIsntThrottled) {
  // The PageScheduler should consider `kHiddenButPainting` to be visible so
  // that the page is not throttled.
  WebViewImpl* web_view = web_view_helper_.Initialize();
  auto* const page = web_view->GetPage();
  auto* const scheduler = page->GetPageScheduler();

  // `kHidden` should mark the page as hidden for the scheduler.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);
  EXPECT_FALSE(scheduler->IsPageVisible());

  // `kVisible` should mark the page as visible for the scheduler.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);
  EXPECT_TRUE(scheduler->IsPageVisible());

  // `kHiddenButPainting` should also mark the page scheduler as visible.
  web_view->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHiddenButPainting,
      /*is_initial_state=*/false);
  EXPECT_TRUE(scheduler->IsPageVisible());
}

TEST_F(WebViewTest, HiddenVisibilityTransitionsDontDispatchEvents) {
  // When switching between `kHidden` and `kHiddenButPainting`, there should not
  // be events sent about it.  See https://crbug.com/1493618 .
  WebViewImpl* web_view = web_view_helper_.Initialize();

  // Switch in the 'kVisible' state, before we start checking.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);

  WebURL base_url = url_test_helpers::ToKURL("http://example.com/");
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(),
      "<input id=input></input>"
      "<div id=log></div>"
      "<script>"
      "  var count = 0;"
      "  document.onvisibilitychange = function() {"
      "    ++count;"
      "    document.getElementById('log').textContent ="
      "      document.visibilityState + ' ' + count;"
      "  }"
      "</script>",
      base_url);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  WebElement log_element = frame->GetDocument().GetElementById("log");

  // kVisible => kHidden should fire an event.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);
  EXPECT_EQ("hidden 1", log_element.TextContent());

  // kHidden => kHidden should not fire an event.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);
  EXPECT_EQ("hidden 1", log_element.TextContent());

  // kHidden => kHiddenButPainting should not fire an event.
  web_view->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHiddenButPainting,
      /*is_initial_state=*/false);
  EXPECT_EQ("hidden 1", log_element.TextContent());

  // kHiddenButPainting => kHiddenButPainting should not fire an event.
  web_view->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHiddenButPainting,
      /*is_initial_state=*/false);
  EXPECT_EQ("hidden 1", log_element.TextContent());

  // kHiddenButPainting => kHidden should not fire an event.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);
  EXPECT_EQ("hidden 1", log_element.TextContent());

  // kHidden => kVisible should fire an event.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);
  EXPECT_EQ("visible 2", log_element.TextContent());

  // kVisible => kHiddenButPainting should fire an event.
  web_view->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHiddenButPainting,
      /*is_initial_state=*/false);
  EXPECT_EQ("hidden 3", log_element.TextContent());

  // kHiddenButPainting => kVisible should fire an event.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);
  EXPECT_EQ("visible 4", log_element.TextContent());

  // kVisible => kVisible should not fire an event.
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);
  EXPECT_EQ("visible 4", log_element.TextContent());
}

// Verifies that the drag controller stores the drag's pointer id to be used
// by synthetic events.
TEST_F(WebViewTest, TouchDragSetsDragPointerId) {
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(true);
  web_view->GetPage()->GetFocusController().SetActive(true);
  web_view->GetPage()->GetFocusController().SetFocused(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_down.SetPositionInWidget(250, 8);
  pointer_down.SetPositionInScreen(250, 8);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();

  WebString target_id = WebString("target");

  // Simulate long press to start dragging.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  // Starting a drag should make the drag controller cache the pointer id, and
  // it should be reset after it ends.
  EXPECT_TRUE(
      web_view->GetPage()->GetDragController().drag_pointer_id().has_value());
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  EXPECT_FALSE(
      web_view->GetPage()->GetDragController().drag_pointer_id().has_value());
}

// Verifies that the histogram `Event.DragDrop.Tool` gets fired with the
// correct enum values when a drag is initiated using a finger (touch).
TEST_F(WebViewTest, DragAndDropTouchHistogramsTest) {
  base::HistogramTester histogram_tester;
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(true);
  web_view->SetIsActive(true);
  web_view->SetPageFocus(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kTouch), 5, 5);
  pointer_down.SetPositionInWidget(250, 8);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();
  WebString target_id = WebString("target");

  // Simulate long press to start dragging.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  // DragSourceEndedAt is called when a drag that initiated in the browser was
  // finished.
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kFinger*/ 2,
                                     /*expected_count=*/1);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 1);

  // Simulate a drag and drop that ends outside of the browser and verify that
  // the correct enum is fired.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  web_view->SetIsActive(false);
  web_view->SetPageFocus(false);
  // DragSourceEndedAt is called when a drag that initiated in the browser was
  // finished.
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kFinger*/ 2,
                                     /*expected_count=*/2);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 2);
}

// Verifies that the histogram `Event.DragDrop.Tool` gets fired with the
// correct enum values when the Drag and Drop is started via gesture using the
// stylus.
TEST_F(WebViewTest, DragAndDropPenGestureHistogramsTest) {
  base::HistogramTester histogram_tester;
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SettingsImpl()->SetTouchDragDropEnabled(true);
  web_view->SettingsImpl()->SetTouchDragEndContextMenu(true);
  web_view->SetIsActive(true);
  web_view->SetPageFocus(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebPointerEvent pointer_down(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kPen), 5, 5);
  pointer_down.SetPositionInWidget(250, 8);
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_down, ui::LatencyInfo()));
  web_view->MainFrameWidget()->DispatchBufferedTouchEvents();
  WebString target_id = WebString("target");

  // Simulate long press to start dragging.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id,
      WebPointerProperties::PointerType::kPen));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  // DragSourceEndedAt is called when a drag that initiated in the browser was
  // finished.
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kStylusViaGesture*/ 3,
                                     /*expected_count=*/1);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 1);

  // Simulate a drag and drop that ends outside of the browser and verify that
  // the correct enum is fired.
  EXPECT_TRUE(SimulateGestureAtElementById(
      WebInputEvent::Type::kGestureLongPress, target_id,
      WebPointerProperties::PointerType::kPen));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  web_view->SetIsActive(false);
  web_view->SetPageFocus(false);
  // DragSourceEndedAt is called when a drag that initiated in the browser was
  // finished.
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kStylusViaGesture*/ 3,
                                     /*expected_count=*/2);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 2);
}

// Verifies that the histogram `Event.DragDrop.Tool` gets fired with the
// correct enum values when a drag is initiated using the mouse.
TEST_F(WebViewTest, DragAndDropMouseHistogramsTest) {
  base::HistogramTester histogram_tester;
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SetIsActive(true);
  web_view->SetPageFocus(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebMouseEvent mouse_event(WebInputEvent::Type::kMouseDown,
                            WebInputEvent::kNoModifiers,
                            WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.SetPositionInWidget(250, 8);
  mouse_event.SetPositionInScreen(250, 8);
  mouse_event.button = WebMouseEvent::Button::kLeft;
  mouse_event.click_count = 1;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
  RunPendingTasks();
  WebMouseEvent mouse_drag_event(WebInputEvent::Type::kMouseMove,
                                 WebInputEvent::Modifiers::kNoModifiers,
                                 WebInputEvent::GetStaticTimeStampForTests());
  mouse_drag_event.SetPositionInWidget(300, 8);
  mouse_drag_event.SetPositionInScreen(300, 8);
  mouse_drag_event.button = WebMouseEvent::Button::kLeft;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_drag_event, ui::LatencyInfo()));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  WebMouseEvent mouse_up_event(WebInputEvent::Type::kMouseUp,
                               WebInputEvent::Modifiers::kNoModifiers,
                               WebInputEvent::GetStaticTimeStampForTests());
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_up_event, ui::LatencyInfo()));
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  // DragSourceEndedAt is called when a drag that initiated in the browser was
  // finished.
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kMouse*/ 1,
                                     /*expected_count=*/1);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 1);

  // Simulate a drag and drop that ends outside of the browser and verify that
  // the correct enum is fired.
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_drag_event, ui::LatencyInfo()));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(mouse_up_event, ui::LatencyInfo()));
  web_view->SetIsActive(false);
  web_view->SetPageFocus(false);
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  // DragSourceEndedAt is called when a drag that initiated in the browser was
  // finished.
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kMouse*/ 1,
                                     /*expected_count=*/2);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 2);
}

// Verifies that the histogram `Event.DragDrop.Tool` gets fired with the
// correct enum values when the drag is started outside of the window.
TEST_F(WebViewTest, DragAndDropUnknownHistogramsTest) {
  base::HistogramTester histogram_tester;
  RegisterMockedHttpURLLoad("foo.html");
  const std::string foo_url = base_url_ + "foo.html";
  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(foo_url);
  DragAndDropURL(web_view, foo_url);
  // `DragAndDropURL` uses `DragTargetDragEnter` and `DragTargetDrop` to
  // simulate a drag and drop, which are the functions called when a drag is
  // initiated outside of the browser and dropped on top of the browser. In this
  // scenario, the tool should be `kUnknown`.
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kUnknown*/ 0,
                                     /*expected_count=*/1);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 1);
}

#if !BUILDFLAG(IS_WIN)
// Verifies that the histogram `Event.DragDrop.Tool` gets fired with the
// correct enum values when the drag and drop is started by pressing the pen's
// button. This manner of drag and drop is not enabled in Windows.
TEST_F(WebViewTest, DragAndDropPenButtonHistogramsTest) {
  base::HistogramTester histogram_tester;
  RegisterMockedHttpURLLoad("long_press_draggable_div.html");

  WebViewImpl* web_view = web_view_helper_.InitializeAndLoad(
      base_url_ + "long_press_draggable_div.html");

  web_view->SetIsActive(true);
  web_view->SetPageFocus(true);
  web_view->MainFrameViewWidget()->Resize(gfx::Size(500, 300));
  UpdateAllLifecyclePhases();
  RunPendingTasks();

  WebMouseEvent pen_event(WebInputEvent::Type::kMouseDown,
                          WebInputEvent::kNoModifiers,
                          WebInputEvent::GetStaticTimeStampForTests());
  pen_event.SetPositionInWidget(250, 8);
  pen_event.SetPositionInScreen(250, 8);
  pen_event.button = WebPointerProperties::Button::kLeft;
  pen_event.pointer_type = blink::WebPointerProperties::PointerType::kPen;
  pen_event.click_count = 1;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pen_event, ui::LatencyInfo()));
  RunPendingTasks();
  WebMouseEvent pen_drag_event(WebInputEvent::Type::kMouseMove,
                               WebInputEvent::Modifiers::kNoModifiers,
                               WebInputEvent::GetStaticTimeStampForTests());
  pen_drag_event.SetPositionInWidget(300, 8);
  pen_drag_event.SetPositionInScreen(300, 8);
  pen_drag_event.button = WebPointerProperties::Button::kLeft;
  pen_drag_event.pointer_type = blink::WebPointerProperties::PointerType::kPen;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pen_drag_event, ui::LatencyInfo()));
  EXPECT_EQ("dragstart", web_view->MainFrameImpl()->GetDocument().Title());
  WebMouseEvent pen_up_event(WebInputEvent::Type::kMouseUp,
                             WebInputEvent::Modifiers::kNoModifiers,
                             WebInputEvent::GetStaticTimeStampForTests());
  pen_up_event.SetPositionInWidget(300, 8);
  pen_up_event.button = WebMouseEvent::Button::kLeft;
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pen_up_event, ui::LatencyInfo()));
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  // DragSourceEndedAt is called when a drag that initiated in the browser was
  // finished.
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kStylusViaButton*/ 4,
                                     /*expected_count=*/1);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 1);

  // Simulate a drag and drop that ends outside of the browser and verify that
  // the correct enum is fired.
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pen_event, ui::LatencyInfo()));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pen_drag_event, ui::LatencyInfo()));
  web_view->MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pen_up_event, ui::LatencyInfo()));
  web_view->SetIsActive(false);
  web_view->SetPageFocus(false);
  web_view->MainFrameViewWidget()->DragSourceEndedAt(
      gfx::PointF(), gfx::PointF(), ui::mojom::blink::DragOperation::kNone,
      base::DoNothing());
  // DragSourceEndedAt is called when a drag that initiated in the browser
  // was finished.
  histogram_tester.ExpectBucketCount("Event.DragDrop.Tool",
                                     /*sample=kStylusViaButton*/ 4,
                                     /*expected_count=*/2);
  histogram_tester.ExpectTotalCount("Event.DragDrop.Tool", 2);
}
#endif  // BUILDFLAG(IS_WIN)

INSTANTIATE_TEST_SUITE_P(
    All,
    WebViewTestTouchDragEndContextMenuWithPointerType,
    testing::Combine(testing::Bool(),
                     testing::Values(WebPointerProperties::PointerType::kTouch,
                                     WebPointerProperties::PointerType::kPen)));

INSTANTIATE_TEST_SUITE_P(
    All,
    WebViewTestWithPointerType,
    ::testing::Values(WebPointerProperties::PointerType::kTouch,
                      WebPointerProperties::PointerType::kPen));

TEST_F(WebViewTest, MouseFocusOnTabindexLinkDoesNotShowBubble) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame_test_helpers::LoadHTMLString(frame,
                                     "<a id='link' href='http://example.com/' "
                                     "tabindex='0'>link</a>",
                                     KURL("http://internal.test/"));

  Document* document = frame->GetFrame()->GetDocument();
  Element* link = document->getElementById(AtomicString("link"));

  // Focus via mouse
  link->Focus(FocusParams(SelectionBehaviorOnFocus::kReset,
                          mojom::blink::FocusType::kMouse, nullptr,
                          FocusOptions::Create(), FocusTrigger::kUserGesture));

  // Verify focus_url_ is NOT set in WebViewImpl (because it was mouse focus)
  EXPECT_TRUE(web_view->focus_url_.IsEmpty());

  // Mouse out (clear mouse over URL)
  web_view->SetMouseOverURL(KURL());

  // Verify target_url_ (Status bubble) is empty
  EXPECT_TRUE(web_view->target_url_.IsEmpty());
}

TEST_F(WebViewTest, KeyboardFocusOnTabindexLinkShowsBubble) {
  WebViewImpl* web_view = web_view_helper_.Initialize();
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame_test_helpers::LoadHTMLString(frame,
                                     "<a id='link' href='http://example.com/' "
                                     "tabindex='0'>link</a>",
                                     KURL("http://internal.test/"));

  Document* document = frame->GetFrame()->GetDocument();
  Element* link = document->getElementById(AtomicString("link"));

  // Focus via keyboard
  link->Focus(FocusParams(SelectionBehaviorOnFocus::kReset,
                          mojom::blink::FocusType::kForward, nullptr,
                          FocusOptions::Create(), FocusTrigger::kUserGesture));

  // Verify focus_url_ IS set in WebViewImpl
  EXPECT_EQ(KURL("http://example.com/"), web_view->focus_url_);

  // Verify target_url_ (Status bubble) is showing the link URL
  EXPECT_EQ(KURL("http://example.com/"), web_view->target_url_);
}

TEST_F(WebViewTest, MainFrameLayoutUpdatedDuringOnPageVisibilityChanged) {
  class LayoutUpdatingVisibilityObserver : public WebViewObserver {
   public:
    explicit LayoutUpdatingVisibilityObserver(WebView* web_view)
        : WebViewObserver(web_view) {}
    ~LayoutUpdatingVisibilityObserver() override = default;

    void OnPageVisibilityChanged(
        blink::mojom::PageVisibilityState visibility_state) override {
      Document* document = To<WebViewImpl>(GetWebView())
                               ->MainFrameImpl()
                               ->GetFrame()
                               ->GetDocument();
      Element* target = document->getElementById(AtomicString("target"));
      target->setAttribute(html_names::kStyleAttr,
                           AtomicString("width: 200px"));
      // Reading innerText forces a synchronous style and layout update, which
      // calls WebViewImpl::MainFrameLayoutUpdated() while SetVisibilityState()
      // is iterating `observers_`.
      target->innerText();
    }

    void DidUpdateMainFrameLayout() override { ++layout_updated_count_; }

    void OnDestruct() override {}

    int layout_updated_count() const { return layout_updated_count_; }

   private:
    int layout_updated_count_ = 0;
  };

  WebViewImpl* web_view = web_view_helper_.Initialize();
  frame_test_helpers::LoadHTMLString(
      web_view->MainFrameImpl(), "<div id='target'>Hello</div>",
      url_test_helpers::ToKURL("http://example.com/"));

  LayoutUpdatingVisibilityObserver observer(web_view);
  web_view->SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);
  EXPECT_GE(observer.layout_updated_count(), 1);
}

class WebViewLowLatencySimTest : public SimTest {
 protected:
  WebViewLowLatencySimTest()
      : SimTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void ActivatePrerenderedPageInTask() {
    auto activation_params = mojom::blink::PrerenderPageActivationParams::New();
    activation_params->was_user_activated =
        mojom::blink::WasActivatedOption::kNo;
    activation_params->activation_start = base::TimeTicks::Now();
    base::RunLoop run_loop;
    // `ActivatePrerenderedPage()` asserts it runs inside a non-delayed task.
    scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
        FROM_HERE,
        base::BindOnce(&WebViewImpl::ActivatePrerenderedPage,
                       base::Unretained(&WebView()),
                       std::move(activation_params), run_loop.QuitClosure()));
    run_loop.Run();
  }
};

TEST_F(WebViewLowLatencySimTest, MainFrameNavigationDoesNotArmWhenDisabled) {
  SimRequest main_resource("https://example.com/main.html", "text/html");

  LoadURL("https://example.com/main.html");
  main_resource.Complete("<p>hello</p>");

  EXPECT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
}

TEST_F(WebViewLowLatencySimTest, PrerenderActivationDoesNotArmWhenDisabled) {
  InitializePrerenderPageRoot();
  SimRequest prerender_resource("https://example.com/prerender.html",
                                "text/html");
  LoadURL("https://example.com/prerender.html");
  prerender_resource.Complete("<p>prerender</p>");

  ActivatePrerenderedPageInTask();

  EXPECT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
}

#if BUILDFLAG(IS_ANDROID)
class ScopedLowLatencyFeatureList {
 protected:
  explicit ScopedLowLatencyFeatureList(const char* enable_features) {
    scoped_feature_list_.InitFromCommandLine(enable_features, "");
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class AndroidEnabledWebViewLowLatencySimTest
    : private ScopedLowLatencyFeatureList,
      public WebViewLowLatencySimTest {
 protected:
  AndroidEnabledWebViewLowLatencySimTest()
      : ScopedLowLatencyFeatureList(
            "UseAndroidCustomFrameDeadlines:enable_navigation_low_latency/"
            "true/navigation_post_load_settle_delay/1s") {}
};

class AndroidZeroSettleDelayWebViewLowLatencySimTest
    : private ScopedLowLatencyFeatureList,
      public WebViewLowLatencySimTest {
 protected:
  AndroidZeroSettleDelayWebViewLowLatencySimTest()
      : ScopedLowLatencyFeatureList(
            "UseAndroidCustomFrameDeadlines:enable_navigation_low_latency/"
            "true/navigation_post_load_settle_delay/0s") {}
};

class AndroidCappedSettleDelayWebViewLowLatencySimTest
    : private ScopedLowLatencyFeatureList,
      public WebViewLowLatencySimTest {
 protected:
  AndroidCappedSettleDelayWebViewLowLatencySimTest()
      : ScopedLowLatencyFeatureList(
            "UseAndroidCustomFrameDeadlines:enable_navigation_low_latency/"
            "true/navigation_post_load_settle_delay/30s") {}
};

class AndroidDisabledWebViewLowLatencySimTest
    : private ScopedLowLatencyFeatureList,
      public WebViewLowLatencySimTest {
 protected:
  AndroidDisabledWebViewLowLatencySimTest()
      : ScopedLowLatencyFeatureList(
            "UseAndroidCustomFrameDeadlines:enable_navigation_low_latency/"
            "false") {}
};

class SynchronousCompositorTestWebFrameWidget
    : public frame_test_helpers::TestWebFrameWidget {
 public:
  using frame_test_helpers::TestWebFrameWidget::TestWebFrameWidget;

  void InitializeCompositing(
      const display::ScreenInfos& screen_infos,
      const cc::LayerTreeSettings* settings,
      CrossVariantMojoRemote<
          viz::mojom::blink::CompositorFrameSinkInterfaceBase>
          initial_frame_sink,
      CrossVariantMojoReceiver<
          viz::mojom::blink::CompositorFrameSinkClientInterfaceBase>
          initial_frame_sink_client,
      CrossVariantMojoReceiver<
          mojom::blink::RenderInputRouterClientInterfaceBase>
          initial_viz_rir_client) override {
    cc::LayerTreeSettings sync_settings =
        settings ? *settings : cc::LayerTreeSettings();
    sync_settings.using_synchronous_renderer_compositor = true;
    frame_test_helpers::TestWebFrameWidget::InitializeCompositing(
        screen_infos, &sync_settings, std::move(initial_frame_sink),
        std::move(initial_frame_sink_client),
        std::move(initial_viz_rir_client));
  }
};

class AndroidSyncCompositorWebViewLowLatencySimTest
    : public AndroidEnabledWebViewLowLatencySimTest {
 protected:
  frame_test_helpers::TestWebFrameWidget* CreateWebFrameWidget(
      base::PassKey<WebLocalFrame> pass_key,
      CrossVariantMojoAssociatedRemote<
          mojom::blink::FrameWidgetHostInterfaceBase> frame_widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::FrameWidgetInterfaceBase>
          frame_widget,
      CrossVariantMojoAssociatedRemote<mojom::blink::WidgetHostInterfaceBase>
          widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::WidgetInterfaceBase>
          widget,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      const viz::FrameSinkId& frame_sink_id,
      bool hidden,
      bool never_composited,
      bool is_for_child_local_root,
      bool is_for_nested_main_frame,
      bool is_for_scalable_page) override {
    return MakeGarbageCollected<SynchronousCompositorTestWebFrameWidget>(
        std::move(pass_key), std::move(frame_widget_host),
        std::move(frame_widget), std::move(widget_host), std::move(widget),
        std::move(task_runner), frame_sink_id, hidden, never_composited,
        is_for_child_local_root, is_for_nested_main_frame,
        is_for_scalable_page);
  }
};

class AndroidNestedMainFrameWebViewLowLatencySimTest
    : public AndroidEnabledWebViewLowLatencySimTest {
 protected:
  frame_test_helpers::TestWebFrameWidget* CreateWebFrameWidget(
      base::PassKey<WebLocalFrame> pass_key,
      CrossVariantMojoAssociatedRemote<
          mojom::blink::FrameWidgetHostInterfaceBase> frame_widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::FrameWidgetInterfaceBase>
          frame_widget,
      CrossVariantMojoAssociatedRemote<mojom::blink::WidgetHostInterfaceBase>
          widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::WidgetInterfaceBase>
          widget,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      const viz::FrameSinkId& frame_sink_id,
      bool hidden,
      bool never_composited,
      bool is_for_child_local_root,
      bool is_for_nested_main_frame,
      bool is_for_scalable_page) override {
    return AndroidEnabledWebViewLowLatencySimTest::CreateWebFrameWidget(
        std::move(pass_key), std::move(frame_widget_host),
        std::move(frame_widget), std::move(widget_host), std::move(widget),
        std::move(task_runner), frame_sink_id, hidden, never_composited,
        is_for_child_local_root, /*is_for_nested_main_frame=*/true,
        is_for_scalable_page);
  }
};

TEST_F(AndroidEnabledWebViewLowLatencySimTest,
       AndroidNavigationArmsOnCommitAndTightensOnStopLoading) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  SimRequest child_resource("https://example.com/child.html", "text/html");
  const base::TimeTicks now = base::TimeTicks::Now();

  LoadURL("https://example.com/main.html");
  main_resource.Write("<iframe src='https://example.com/child.html'></iframe>");
  const base::TimeTicks commit_deadline =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();
  child_resource.Complete("<p>child</p>");
  const base::TimeTicks after_subframe =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();
  main_resource.Finish();
  const base::TimeTicks settle_deadline =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();

  EXPECT_EQ(commit_deadline, now + base::Seconds(10));
  EXPECT_EQ(after_subframe, commit_deadline);
  EXPECT_EQ(settle_deadline, now + base::Seconds(1));
}

TEST_F(AndroidEnabledWebViewLowLatencySimTest,
       StopLoadingDoesNotReArmWhenDisarmed) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  LoadURL("https://example.com/main.html");
  main_resource.Write("<p>partial</p>");
  ASSERT_FALSE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
  Compositor().LayerTreeHost()->SetLowLatencyUntil(base::TimeTicks());

  main_resource.Finish();

  EXPECT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
}

TEST_F(AndroidDisabledWebViewLowLatencySimTest,
       AndroidNavigationDoesNotArmWhenDisabled) {
  SimRequest main_resource("https://example.com/main.html", "text/html");

  LoadURL("https://example.com/main.html");
  main_resource.Complete("<p>hello</p>");

  EXPECT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
}

TEST_F(AndroidSyncCompositorWebViewLowLatencySimTest,
       SynchronousCompositorDoesNotArmLowLatency) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  ASSERT_TRUE(Compositor()
                  .LayerTreeHost()
                  ->GetSettings()
                  .using_synchronous_renderer_compositor);

  LoadURL("https://example.com/main.html");
  main_resource.Complete("<p>webview</p>");

  EXPECT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
}

TEST_F(AndroidNestedMainFrameWebViewLowLatencySimTest,
       NestedMainFrameDoesNotArmLowLatency) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  ASSERT_FALSE(MainFrame().FrameWidgetImpl()->ForTopMostMainFrame());

  LoadURL("https://example.com/main.html");
  main_resource.Complete("<p>nested</p>");

  EXPECT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
}

TEST_F(AndroidEnabledWebViewLowLatencySimTest,
       AndroidFailedLoadTightensToSettleDelay) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  const base::TimeTicks now = base::TimeTicks::Now();
  LoadURL("https://example.com/main.html");
  main_resource.Write("<p>partial</p>");
  ASSERT_EQ(Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting(),
            now + base::Seconds(10));

  GetDocument().Loader()->StopLoading();
  main_resource.Finish(/*body_loader_finished=*/true);

  EXPECT_EQ(Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting(),
            now + base::Seconds(1));
}

TEST_F(AndroidZeroSettleDelayWebViewLowLatencySimTest,
       ZeroSettleDelayClearsOnStopLoading) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  const base::TimeTicks now = base::TimeTicks::Now();

  LoadURL("https://example.com/main.html");
  main_resource.Write("<p>partial</p>");
  const base::TimeTicks commit_deadline =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();
  main_resource.Finish();
  const base::TimeTicks settle_deadline =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();

  EXPECT_EQ(commit_deadline, now + base::Seconds(10));
  EXPECT_TRUE(settle_deadline.is_null());
}

TEST_F(AndroidZeroSettleDelayWebViewLowLatencySimTest,
       ZeroSettleDelayDoesNotArmOnRestore) {
  InitializePrerenderPageRoot();
  SimRequest prerender_resource("https://example.com/prerender.html",
                                "text/html");
  LoadURL("https://example.com/prerender.html");
  prerender_resource.Complete("<p>prerender</p>");

  ActivatePrerenderedPageInTask();

  EXPECT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
}

TEST_F(AndroidCappedSettleDelayWebViewLowLatencySimTest,
       SettleDelayExceedingMaxHoldIsCappedOnCommit) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  const base::TimeTicks now = base::TimeTicks::Now();

  LoadURL("https://example.com/main.html");
  main_resource.Write("<p>partial</p>");
  const base::TimeTicks commit_deadline =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();
  main_resource.Finish();
  const base::TimeTicks settle_deadline =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();

  EXPECT_EQ(commit_deadline, now + base::Seconds(10));
  EXPECT_EQ(settle_deadline, commit_deadline);
}

TEST_F(AndroidCappedSettleDelayWebViewLowLatencySimTest,
       SettleDelayExceedingMaxHoldIsCappedOnRestore) {
  InitializePrerenderPageRoot();
  SimRequest prerender_resource("https://example.com/prerender.html",
                                "text/html");
  LoadURL("https://example.com/prerender.html");
  prerender_resource.Complete("<p>prerender</p>");
  ASSERT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
  const base::TimeTicks now = base::TimeTicks::Now();

  ActivatePrerenderedPageInTask();

  EXPECT_EQ(Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting(),
            now + base::Seconds(10));
}

TEST_F(AndroidEnabledWebViewLowLatencySimTest, ErrorPageCommitArmsLowLatency) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  LoadURL("https://example.com/main.html");
  main_resource.Complete("<p>ok</p>");
  Compositor().LayerTreeHost()->SetLowLatencyUntil(base::TimeTicks());
  auto error_params = WebNavigationParams::CreateWithHTMLStringForTesting(
      base::span_from_cstring("<p>error</p>"),
      KURL("chrome-error://chromewebdata/"));
  error_params->unreachable_url = KURL("https://example.com/failed.html");
  const base::TimeTicks now = base::TimeTicks::Now();

  MainFrame().GetFrame()->Loader().CommitNavigation(std::move(error_params),
                                                    nullptr);

  EXPECT_EQ(Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting(),
            now + base::Seconds(1));
}

TEST_F(AndroidEnabledWebViewLowLatencySimTest,
       BfcacheRestoreArmsSettleLowLatency) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  LoadURL("https://example.com/main.html");
  main_resource.Complete("<p>cached</p>");
  auto store_state = mojom::blink::PageLifecycleState::New();
  store_state->is_frozen = true;
  store_state->visibility = mojom::blink::PageVisibilityState::kHidden;
  store_state->is_in_back_forward_cache = true;
  store_state->pagehide_dispatch =
      mojom::blink::PagehideDispatch::kDispatchedPersisted;
  WebView().SetPageLifecycleState(std::move(store_state),
                                  /*page_restore_params=*/nullptr,
                                  base::DoNothing());
  Compositor().LayerTreeHost()->SetLowLatencyUntil(base::TimeTicks());
  auto restore_state = mojom::blink::PageLifecycleState::New();
  restore_state->is_frozen = false;
  restore_state->visibility = mojom::blink::PageVisibilityState::kVisible;
  restore_state->is_in_back_forward_cache = false;
  restore_state->pagehide_dispatch =
      mojom::blink::PagehideDispatch::kNotDispatched;
  auto restore_params = mojom::blink::PageRestoreParams::New();
  restore_params->navigation_start = base::TimeTicks::Now();
  restore_params->current_history_list_length = 1;
  const base::TimeTicks now = base::TimeTicks::Now();

  WebView().SetPageLifecycleState(std::move(restore_state),
                                  std::move(restore_params), base::DoNothing());

  EXPECT_EQ(Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting(),
            now + base::Seconds(1));
}

TEST_F(AndroidEnabledWebViewLowLatencySimTest,
       PrerenderActivationArmsSettleLowLatencyWhenLoaded) {
  InitializePrerenderPageRoot();
  SimRequest prerender_resource("https://example.com/prerender.html",
                                "text/html");
  LoadURL("https://example.com/prerender.html");
  prerender_resource.Complete("<p>prerender</p>");
  ASSERT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
  const base::TimeTicks now = base::TimeTicks::Now();

  ActivatePrerenderedPageInTask();

  EXPECT_EQ(Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting(),
            now + base::Seconds(1));
}

TEST_F(AndroidEnabledWebViewLowLatencySimTest,
       PrerenderActivationArmsCommitLowLatencyWhileLoading) {
  InitializePrerenderPageRoot();
  SimRequest prerender_resource("https://example.com/prerender.html",
                                "text/html");
  LoadURL("https://example.com/prerender.html");
  prerender_resource.Write("<p>partial</p>");
  ASSERT_TRUE(
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting().is_null());
  const base::TimeTicks now = base::TimeTicks::Now();

  ActivatePrerenderedPageInTask();
  const base::TimeTicks activate_deadline =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();
  prerender_resource.Finish();
  const base::TimeTicks settle_deadline =
      Compositor().LayerTreeHost()->GetLowLatencyUntilForTesting();

  EXPECT_EQ(activate_deadline, now + base::Seconds(10));
  EXPECT_EQ(settle_deadline, now + base::Seconds(1));
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace blink
