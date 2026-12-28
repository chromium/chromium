// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/scene_layer/static_tab_scene_layer.h"

#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/test_future.h"
#include "cc/slim/layer.h"
#include "chrome/browser/android/compositor/layer/thumbnail_layer.h"
#include "chrome/browser/android/compositor/tab_content_manager.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/android/layouts/scene_layer.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/android/android_ui_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/quads/offset_tag.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/android/window_android_compositor.h"
#include "ui/gfx/geometry/point_f.h"
#include "url/gurl.h"

// Must come after the headers that define the JNI conversions for the types
// that the methods of StaticLayoutBrowserTestSupport take and return.
#include "chrome/test/test_support_jni_headers/StaticLayoutBrowserTestSupport_jni.h"

namespace android {
namespace {

// A request for kSolidColorPath followed by a CSS color gets a page that is
// filled with that color.
constexpr std::string_view kSolidColorPath = "/solid_color/";

// The distance, in pixels, from the top left corner of the content layer to
// the pixel that the tests read.
constexpr int kSampleInset = 50;

// A request handler for the embedded test server. It serves the pages under
// kSolidColorPath. For any other request it returns nullptr, so that the
// server tries its other handlers.
std::unique_ptr<net::test_server::HttpResponse> HandleSolidColorRequest(
    const net::test_server::HttpRequest& request) {
  if (!base::StartsWith(request.relative_url, kSolidColorPath)) {
    return nullptr;
  }
  const std::string_view css_color =
      std::string_view(request.relative_url).substr(kSolidColorPath.size());
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  // The page is taller than the viewport, so that it can scroll.
  response->set_content(base::StrCat(
      {"<!doctype html><body style='margin:0;height:200vh;background:",
       css_color, ";'></body>"}));
  return response;
}

// Expects the pixel of `bitmap` at (`x`, `y`) to have the color `expected`.
// Each color channel can differ a little, because the frame is composited.
void ExpectPixelNearColor(const SkBitmap& bitmap,
                          int x,
                          int y,
                          SkColor expected) {
  ASSERT_GE(x, 0);
  ASSERT_GE(y, 0);
  ASSERT_LT(x, bitmap.width());
  ASSERT_LT(y, bitmap.height());

  const SkColor actual = bitmap.getColor(x, y);
  static constexpr int kTolerance = 8;
  EXPECT_NEAR(SkColorGetR(actual), SkColorGetR(expected), kTolerance)
      << "red at (" << x << ", " << y << ")";
  EXPECT_NEAR(SkColorGetG(actual), SkColorGetG(expected), kTolerance)
      << "green at (" << x << ", " << y << ")";
  EXPECT_NEAR(SkColorGetB(actual), SkColorGetB(expected), kTolerance)
      << "blue at (" << x << ", " << y << ")";
}

// Returns whether any ancestor of the given `layer` has an OffsetTag.
bool HasAncestorWithOffsetTag(const cc::slim::Layer* layer) {
  for (const cc::slim::Layer* ancestor = layer->parent(); ancestor;
       ancestor = ancestor->parent()) {
    if (!ancestor->offset_tag().IsEmpty()) {
      return true;
    }
  }
  return false;
}

// Tests StaticTabSceneLayer in a running browser: StaticLayout updates it, it
// takes its layers from the TabContentManager of the window, and the
// compositor of the window draws it.
class StaticTabSceneLayerBrowserTest : public AndroidBrowserTest {
 public:
  void SetUpOnMainThread() override {
    AndroidBrowserTest::SetUpOnMainThread();
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleSolidColorRequest));
    ASSERT_TRUE(embedded_test_server()->Start());
    android_ui_test_utils::WaitForBrowsingLayout(GetBrowserWindowInterface());
  }

 protected:
  // Returns the URL of a page that is filled with `css_color`.
  GURL SolidColorUrl(std::string_view css_color) {
    return embedded_test_server()->GetURL(
        base::StrCat({kSolidColorPath, css_color}));
  }

  // Returns the first tab of the window.
  tabs::TabInterface& GetFirstTab() {
    tabs::TabInterface* tab = GetTabListInterface()->GetTab(/*index=*/0);
    CHECK(tab);
    return *tab;
  }

  // Navigates `tab` to a page that is filled with `css_color`, and waits until
  // the page can be drawn.
  void ShowSolidColorPage(tabs::TabInterface& tab, std::string_view css_color) {
    ASSERT_TRUE(
        content::NavigateToURL(tab.GetContents(), SolidColorUrl(css_color)));
    content::WaitForCopyableViewInWebContents(tab.GetContents());
  }

  // Navigates `tab` to a native page.
  void ShowNativePage(tabs::TabInterface& tab) {
    static constexpr char kNativePageUrl[] = "chrome-native://recent-tabs/";
    ASSERT_TRUE(
        content::NavigateToURL(tab.GetContents(), GURL(kNativePageUrl)));
  }

  ui::WindowAndroid* GetWindow() {
    return GetFirstTab().GetContents()->GetTopLevelNativeWindow();
  }

  // Shows the Hub layout. This hides StaticLayout.
  void ShowHubLayout() {
    StaticLayoutBrowserTestSupportJni::showHubLayout(
        jni_zero::AttachCurrentThread(), GetWindow());
  }

  // Shows the browsing layout, and waits until StaticLayout is shown.
  void ShowBrowsingLayout() {
    StaticLayoutBrowserTestSupportJni::showBrowsingLayout(
        jni_zero::AttachCurrentThread(), GetWindow());
    android_ui_test_utils::WaitForBrowsingLayout(GetBrowserWindowInterface());
  }

  // Returns the scene layer of the StaticLayout of the window.
  StaticTabSceneLayer* GetStaticTabSceneLayer() {
    SceneLayer* scene_layer =
        StaticLayoutBrowserTestSupportJni::getStaticTabSceneLayer(
            jni_zero::AttachCurrentThread(), GetWindow());
    return static_cast<StaticTabSceneLayer*>(scene_layer);
  }

  // Returns the layer that `scene_layer` draws the tab with, or nullptr if
  // `scene_layer` does not have exactly one child layer. The returned reference
  // keeps the layer alive. A test can then check that the same layer is still
  // used after an update: a freed layer could share its address with a new one.
  scoped_refptr<cc::slim::Layer> GetContentLayer(
      StaticTabSceneLayer* scene_layer) {
    const auto& children = scene_layer->layer()->children();
    if (children.size() != 1u) {
      return nullptr;
    }
    return children[0];
  }

  TabContentManager* GetTabContentManager() {
    return StaticLayoutBrowserTestSupportJni::getTabContentManager(
        jni_zero::AttachCurrentThread(), GetWindow());
  }

  // Returns the position that StaticLayout gives to the tab content while its
  // horizontal content offset is `content_offset_x`. The tab content starts
  // below the browser controls.
  gfx::PointF GetExpectedContentPosition(int content_offset_x = 0) {
    const int content_offset_y =
        StaticLayoutBrowserTestSupportJni::getBrowserControlsContentOffset(
            jni_zero::AttachCurrentThread(), GetWindow());
    return gfx::PointF(content_offset_x, content_offset_y);
  }

  // Returns the background color that StaticLayout uses for `tab`.
  SkColor GetTabBackgroundColor(TabAndroid* tab) {
    return static_cast<SkColor>(
        StaticLayoutBrowserTestSupportJni::getTabBackgroundColor(
            jni_zero::AttachCurrentThread(), tab));
  }

  // Updates `scene_layer` for `tab` with `offset_tag`. `tab` shows a native
  // page.
  void UpdateTabLayerForNativePage(StaticTabSceneLayer* scene_layer,
                                   TabAndroid* tab,
                                   const viz::OffsetTag& offset_tag) {
    CHECK(tab->IsNativePage());
    const gfx::PointF position = GetExpectedContentPosition();
    scene_layer->UpdateTabLayer(
        tab->GetAndroidId(), /*can_use_live_layer=*/false,
        static_cast<int32_t>(GetTabBackgroundColor(tab)), position.x(),
        position.y(), offset_tag);
  }

  // Asks the layout manager of the window to update, and returns the pixels of
  // the next frame of the window. StaticLayout updates its scene layer before
  // that frame is drawn.
  SkBitmap DrawFrameAndCapture() {
    ui::WindowAndroid* window = GetWindow();
    StaticLayoutBrowserTestSupportJni::requestUpdate(
        jni_zero::AttachCurrentThread(), window);

    base::test::TestFuture<SkBitmap> future;
    auto request = std::make_unique<viz::CopyOutputRequest>(
        viz::CopyOutputRequest::ResultFormat::RGBA,
        viz::CopyOutputRequest::ResultDestination::kSystemMemory,
        base::BindOnce(
            [](base::OnceCallback<void(SkBitmap)> callback,
               std::unique_ptr<viz::CopyOutputResult> result) {
              SkBitmap bitmap =
                  result && !result->IsEmpty()
                      ? result->ScopedAccessSkBitmap().GetOutScopedBitmap()
                      : SkBitmap();
              std::move(callback).Run(std::move(bitmap));
            },
            future.GetCallback()));
    window->GetCompositor()->RequestCopyOfOutputOnRootLayer(std::move(request));
    return future.Take();
  }
};

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest, WebTabDrawsLiveLayer) {
  // Arrange: the tab shows a red page.
  tabs::TabInterface& tab = GetFirstTab();
  ShowSolidColorPage(tab, "red");

  // Act: draw a frame.
  SkBitmap frame = DrawFrameAndCapture();

  // Assert: the scene layer has one content layer. It is drawn at the position
  // of the tab content, and its only child is the live layer of the tab.
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);
  EXPECT_TRUE(content_layer->draws_content());
  EXPECT_EQ(content_layer->position(), GetExpectedContentPosition());
  TabAndroid* tab_android = TabAndroid::FromTabInterface(&tab);
  ASSERT_TRUE(tab_android);
  ASSERT_EQ(content_layer->children().size(), 1u);
  EXPECT_EQ(content_layer->children()[0].get(),
            tab_android->GetContentLayer().get());

  // The scene layer has the background color of the tab.
  EXPECT_TRUE(scene_layer->ShouldShowBackground());
  EXPECT_EQ(scene_layer->GetBackgroundColor(),
            GetTabBackgroundColor(tab_android));

  // The frame shows the page inside the content layer.
  ASSERT_FALSE(frame.empty());
  ExpectPixelNearColor(
      frame, static_cast<int>(content_layer->position().x()) + kSampleInset,
      static_cast<int>(content_layer->position().y()) + kSampleInset,
      SK_ColorRED);
}

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest,
                       TabSwitchDrawsNewTabInSameContentLayer) {
  // Arrange: the first tab shows a red page, and a frame is drawn.
  ShowSolidColorPage(GetFirstTab(), "red");
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);

  // Act: open a second tab with a blue page. It becomes the active tab. Draw a
  // frame.
  tabs::TabInterface* second_tab =
      GetTabListInterface()->OpenTab(SolidColorUrl("blue"), /*index=*/1);
  ASSERT_TRUE(second_tab);
  // On a phone, a layout for the new tab animation is shown first. Wait until
  // StaticLayout is shown again.
  android_ui_test_utils::WaitForBrowsingLayout(GetBrowserWindowInterface());
  ASSERT_TRUE(content::WaitForLoadStop(second_tab->GetContents()));
  content::WaitForCopyableViewInWebContents(second_tab->GetContents());
  SkBitmap frame = DrawFrameAndCapture();

  // Assert: the scene layer still has the same content layer. Its only child
  // is now the live layer of the second tab.
  ASSERT_EQ(GetContentLayer(scene_layer), content_layer);
  TabAndroid* second_tab_android = TabAndroid::FromTabInterface(second_tab);
  ASSERT_TRUE(second_tab_android);
  ASSERT_EQ(content_layer->children().size(), 1u);
  EXPECT_EQ(content_layer->children()[0].get(),
            second_tab_android->GetContentLayer().get());

  // The scene layer has the background color of the second tab.
  EXPECT_EQ(scene_layer->GetBackgroundColor(),
            GetTabBackgroundColor(second_tab_android));

  // The frame shows the page of the second tab.
  ASSERT_FALSE(frame.empty());
  ExpectPixelNearColor(
      frame, static_cast<int>(content_layer->position().x()) + kSampleInset,
      static_cast<int>(content_layer->position().y()) + kSampleInset,
      SK_ColorBLUE);
}

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest,
                       ContentOffsetXMovesContentLayer) {
  // Arrange: the tab shows a green page, and a frame is drawn.
  tabs::TabInterface& tab = GetFirstTab();
  ShowSolidColorPage(tab, "lime");
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);

  // Act: StaticLayout gets a horizontal content offset. Draw a frame.
  static constexpr int kContentOffsetX = 120;
  StaticLayoutBrowserTestSupportJni::setContentOffsetX(
      jni_zero::AttachCurrentThread(), GetWindow(), kContentOffsetX);
  SkBitmap frame = DrawFrameAndCapture();

  // Assert: the same content layer is moved by the offset, and the view of the
  // WebContents has the offset.
  ASSERT_EQ(GetContentLayer(scene_layer), content_layer);
  EXPECT_EQ(content_layer->position(),
            GetExpectedContentPosition(kContentOffsetX));
  EXPECT_EQ(tab.GetContents()->GetNativeView()->GetTotalContentOffsetX(),
            kContentOffsetX);

  // The frame shows the page at the new position of the content layer.
  ASSERT_FALSE(frame.empty());
  ExpectPixelNearColor(
      frame, kContentOffsetX + kSampleInset,
      static_cast<int>(content_layer->position().y()) + kSampleInset,
      SK_ColorGREEN);
}

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest,
                       NativePageDrawsStaticLayer) {
  // Arrange: the tab shows a web page, and a frame is drawn.
  tabs::TabInterface& tab = GetFirstTab();
  ShowSolidColorPage(tab, "red");
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);

  // Act: navigate the tab to a native page. Draw a frame.
  ShowNativePage(tab);
  DrawFrameAndCapture();

  // Assert: the only child of the same content layer is the static layer that
  // TabContentManager has for the tab, not the live layer of the tab.
  TabAndroid* tab_android = TabAndroid::FromTabInterface(&tab);
  ASSERT_TRUE(tab_android);
  ASSERT_TRUE(tab_android->IsNativePage());
  ASSERT_EQ(GetContentLayer(scene_layer), content_layer);
  TabContentManager* tab_content_manager = GetTabContentManager();
  ASSERT_TRUE(tab_content_manager);
  ThumbnailLayer* static_layer =
      tab_content_manager->GetStaticLayer(tab_android->GetAndroidId());
  ASSERT_TRUE(static_layer);
  ASSERT_EQ(content_layer->children().size(), 1u);
  EXPECT_EQ(content_layer->children()[0].get(), static_layer->layer().get());
}

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest,
                       HidingStaticLayoutClearsContentAndBackground) {
  // Arrange: the tab shows a web page, and a frame is drawn. The scene layer
  // shows a background.
  ShowSolidColorPage(GetFirstTab(), "red");
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);
  ASSERT_FALSE(content_layer->children().empty());
  ASSERT_TRUE(scene_layer->ShouldShowBackground());
  ASSERT_NE(scene_layer->GetBackgroundColor(), SK_ColorTRANSPARENT);

  // Act: show the Hub layout. StaticLayout is hidden, and it sets an invalid
  // tab id on its scene layer. Draw a frame.
  ShowHubLayout();
  DrawFrameAndCapture();

  // Assert: the scene layer shows no background. It keeps its content layer,
  // and the content layer has no children.
  EXPECT_FALSE(scene_layer->ShouldShowBackground());
  EXPECT_EQ(scene_layer->GetBackgroundColor(), SK_ColorTRANSPARENT);
  ASSERT_EQ(GetContentLayer(scene_layer), content_layer);
  EXPECT_TRUE(content_layer->children().empty());
}

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest,
                       ShowingStaticLayoutAgainDrawsLiveLayer) {
  // Arrange: the tab shows a red page, and a frame is drawn. Then the Hub
  // layout is shown, which hides StaticLayout, and a frame is drawn.
  tabs::TabInterface& tab = GetFirstTab();
  ShowSolidColorPage(tab, "red");
  DrawFrameAndCapture();
  ShowHubLayout();
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  ASSERT_FALSE(scene_layer->ShouldShowBackground());

  // Act: show the browsing layout again. The Hub layout hid the tab, so wait
  // until the page can be drawn again. Draw a frame.
  ShowBrowsingLayout();
  content::WaitForCopyableViewInWebContents(tab.GetContents());
  SkBitmap frame = DrawFrameAndCapture();

  // Assert: the scene layer draws the tab as it did before it was hidden. The
  // only child of its content layer is the live layer of the tab, and it has
  // the background color of the tab.
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);
  TabAndroid* tab_android = TabAndroid::FromTabInterface(&tab);
  ASSERT_TRUE(tab_android);
  ASSERT_EQ(content_layer->children().size(), 1u);
  EXPECT_EQ(content_layer->children()[0].get(),
            tab_android->GetContentLayer().get());
  EXPECT_TRUE(scene_layer->ShouldShowBackground());
  EXPECT_EQ(scene_layer->GetBackgroundColor(),
            GetTabBackgroundColor(tab_android));

  // The frame shows the page inside the content layer.
  ASSERT_FALSE(frame.empty());
  ExpectPixelNearColor(
      frame, static_cast<int>(content_layer->position().x()) + kSampleInset,
      static_cast<int>(content_layer->position().y()) + kSampleInset,
      SK_ColorRED);
}

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest,
                       ShowingStaticLayoutAgainDrawsStaticLayer) {
  // Arrange: the tab shows a native page, and a frame is drawn. Then the Hub
  // layout is shown, which hides StaticLayout, and a frame is drawn.
  tabs::TabInterface& tab = GetFirstTab();
  ShowNativePage(tab);
  DrawFrameAndCapture();
  ShowHubLayout();
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  ASSERT_FALSE(scene_layer->ShouldShowBackground());

  // Act: show the browsing layout again. Draw a frame.
  ShowBrowsingLayout();
  DrawFrameAndCapture();

  // Assert: the scene layer draws the tab as it did before it was hidden. The
  // only child of its content layer is the static layer that TabContentManager
  // has for the tab.
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);
  TabAndroid* tab_android = TabAndroid::FromTabInterface(&tab);
  ASSERT_TRUE(tab_android);
  ASSERT_TRUE(tab_android->IsNativePage());
  TabContentManager* tab_content_manager = GetTabContentManager();
  ASSERT_TRUE(tab_content_manager);
  ThumbnailLayer* static_layer =
      tab_content_manager->GetStaticLayer(tab_android->GetAndroidId());
  ASSERT_TRUE(static_layer);
  ASSERT_EQ(content_layer->children().size(), 1u);
  EXPECT_EQ(content_layer->children()[0].get(), static_layer->layer().get());
  EXPECT_TRUE(scene_layer->ShouldShowBackground());
}

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest,
                       UpdateTabLayer_OffsetTagIsSetOnContentLayer) {
  // Arrange: the tab shows a native page, and a frame is drawn. The browser
  // controls do not move over a native page, so no layer above the content
  // layer has an OffsetTag. A layer must not get an OffsetTag while a layer
  // above it has one.
  tabs::TabInterface& tab = GetFirstTab();
  ShowNativePage(tab);
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);
  ASSERT_TRUE(content_layer->offset_tag().IsEmpty());
  ASSERT_FALSE(HasAncestorWithOffsetTag(content_layer.get()));
  TabAndroid* tab_android = TabAndroid::FromTabInterface(&tab);
  ASSERT_TRUE(tab_android);
  const viz::OffsetTag offset_tag = viz::OffsetTag::CreateRandom();

  // Act: update the scene layer for the tab with the OffsetTag.
  UpdateTabLayerForNativePage(scene_layer, tab_android, offset_tag);

  // Assert: the same content layer has the tag. The layer of the scene layer
  // itself has none.
  ASSERT_EQ(GetContentLayer(scene_layer), content_layer);
  EXPECT_EQ(content_layer->offset_tag(), offset_tag);
  EXPECT_TRUE(scene_layer->layer()->offset_tag().IsEmpty());

  // Remove the tag before the next frame is drawn. The compositor cannot draw
  // a layer with an OffsetTag that is not registered with it.
  UpdateTabLayerForNativePage(scene_layer, tab_android, viz::OffsetTag());
}

IN_PROC_BROWSER_TEST_F(
    StaticTabSceneLayerBrowserTest,
    UpdateTabLayer_InvalidTabIdAndEmptyOffsetTag_ClearsOffsetTagOfContentLayer) {
  // Arrange: the tab shows a native page, and a frame is drawn. Then the scene
  // layer is updated for the tab with an OffsetTag.
  tabs::TabInterface& tab = GetFirstTab();
  ShowNativePage(tab);
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  scoped_refptr<cc::slim::Layer> content_layer = GetContentLayer(scene_layer);
  ASSERT_TRUE(content_layer);
  ASSERT_FALSE(HasAncestorWithOffsetTag(content_layer.get()));
  TabAndroid* tab_android = TabAndroid::FromTabInterface(&tab);
  ASSERT_TRUE(tab_android);
  UpdateTabLayerForNativePage(scene_layer, tab_android,
                              viz::OffsetTag::CreateRandom());
  ASSERT_EQ(GetContentLayer(scene_layer), content_layer);
  ASSERT_FALSE(content_layer->offset_tag().IsEmpty());

  // Act: update the scene layer without a tab and with an empty OffsetTag.
  // StaticLayout does this when its OffsetTag is removed while it is not the
  // active layout.
  const gfx::PointF position = GetExpectedContentPosition();
  scene_layer->UpdateTabLayer(
      TabAndroid::kInvalidTabId, /*can_use_live_layer=*/false,
      static_cast<int32_t>(GetTabBackgroundColor(tab_android)), position.x(),
      position.y(), viz::OffsetTag());

  // Assert: the same content layer has no tag any more.
  ASSERT_EQ(GetContentLayer(scene_layer), content_layer);
  EXPECT_TRUE(content_layer->offset_tag().IsEmpty());
}

IN_PROC_BROWSER_TEST_F(StaticTabSceneLayerBrowserTest,
                       UpdateTabLayer_InvalidTabId_ShowsNoBackground) {
  // Arrange: the tab shows a web page, and a frame is drawn. The scene layer
  // shows the background color of the tab.
  ShowSolidColorPage(GetFirstTab(), "red");
  DrawFrameAndCapture();
  StaticTabSceneLayer* scene_layer = GetStaticTabSceneLayer();
  ASSERT_TRUE(scene_layer);
  ASSERT_TRUE(scene_layer->ShouldShowBackground());
  ASSERT_NE(scene_layer->GetBackgroundColor(), SK_ColorTRANSPARENT);

  // Act: update the scene layer without a tab, but with a background color
  // and with the live layer allowed.
  const gfx::PointF position = GetExpectedContentPosition();
  scene_layer->UpdateTabLayer(TabAndroid::kInvalidTabId,
                              /*can_use_live_layer=*/true,
                              static_cast<int32_t>(SK_ColorRED), position.x(),
                              position.y(), viz::OffsetTag());

  // Assert: the background color that was passed in is not used, and the
  // scene layer shows no background.
  EXPECT_EQ(scene_layer->GetBackgroundColor(), SK_ColorTRANSPARENT);
  EXPECT_FALSE(scene_layer->ShouldShowBackground());
}

}  // namespace
}  // namespace android
