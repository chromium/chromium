// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/substring_util.h"

#import <Cocoa/Cocoa.h>
#include <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/apple/bridging.h"
#include "base/apple/scoped_cftyperef.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_plugin.h"
#include "third_party/blink/public/web/web_plugin_params.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/public/web/web_settings.h"
#include "third_party/blink/public/web/web_view.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/testing/fake_web_plugin.h"
#include "third_party/blink/renderer/core/testing/scoped_fake_plugin_registry.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace blink {

class SubStringUtilTest : public testing::Test {
 public:
  SubStringUtilTest() : base_url_("http://www.test.com/") {}

  void TearDown() override {
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
  }

 protected:
  std::string RegisterMockedHttpUrlLoad(const std::string& file_name) {
    // TODO(crbug.com/751425): We should use the mock functionality
    // via |web_view_helper_|.
    return url_test_helpers::RegisterMockedURLLoadFromBase(
               WebString::FromUtf8(base_url_), test::CoreTestDataPath(),
               WebString::FromUtf8(file_name))
        .GetString()
        .Utf8();
  }

  // Loads `body` into a page with a 40px font and 100px high lines, and
  // returns the main frame.
  WebLocalFrameImpl* LoadBody(const std::string& body) {
    WebViewImpl* web_view = web_view_helper_.Initialize();
    web_view->MainFrameWidget()->Resize(gfx::Size(800, 600));
    frame_test_helpers::LoadHTMLString(
        web_view->MainFrameImpl(),
        "<!doctype html><style>body { margin: 0; font: 40px/100px Helvetica; }"
        "</style>" +
            body,
        url_test_helpers::ToKURL(base_url_));
    web_view->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
    return web_view->MainFrameImpl();
  }

  static std::string ToString(CFAttributedStringRef string) {
    return String(base::apple::CFToNSPtrCast(string).string).Utf8();
  }

  // Returns what AttributedWordAtPoint() finds at the points of the first
  // line of `frame` from left to right, without consecutive duplicates and
  // without the points that have no word.
  static std::vector<std::string> WordsAlongFirstLine(
      WebLocalFrameImpl* frame) {
    std::vector<std::string> words;
    for (int x = 0; x < 800; ++x) {
      gfx::Point baseline_point;
      base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
          SubstringUtil::AttributedWordAtPoint(
              frame->FrameWidgetImpl(), gfx::Point(x, 50), baseline_point);
      if (!result) {
        continue;
      }
      std::string word = ToString(result.get());
      if (words.empty() || words.back() != word) {
        words.push_back(std::move(word));
      }
    }
    return words;
  }

  test::TaskEnvironment task_environment_;

  std::string base_url_;
  frame_test_helpers::WebViewHelper web_view_helper_;
};

TEST_F(SubStringUtilTest, SubstringUtil) {
  RegisterMockedHttpUrlLoad("content_editable_populated.html");
  WebView* web_view = static_cast<WebView*>(web_view_helper_.InitializeAndLoad(
      base_url_ + "content_editable_populated.html"));

  web_view->GetSettings()->SetDefaultFontSize(12);
  web_view->MainFrameWidget()->Resize(gfx::Size(400, 400));
  WebLocalFrameImpl* frame =
      static_cast<WebLocalFrameImpl*>(web_view->MainFrame());

  gfx::Point baseline_point;
  base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
      SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 10, 3,
                                                baseline_point);
  ASSERT_TRUE(result);

  gfx::Point point(baseline_point);
  result.reset(SubstringUtil::AttributedWordAtPoint(frame->FrameWidgetImpl(),
                                                    point, baseline_point));
  ASSERT_TRUE(result);

  web_view->MainFrameWidget()->SetZoomLevel(3);

  result.reset(SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 5,
                                                         5, baseline_point));
  ASSERT_TRUE(result);

  point = baseline_point;
  result.reset(SubstringUtil::AttributedWordAtPoint(frame->FrameWidgetImpl(),
                                                    point, baseline_point));
  ASSERT_TRUE(result);
}

TEST_F(SubStringUtilTest, SubstringUtilBaselinePoint) {
  RegisterMockedHttpUrlLoad("content_editable_multiline.html");
  WebView* web_view = static_cast<WebView*>(web_view_helper_.InitializeAndLoad(
      base_url_ + "content_editable_multiline.html"));
  web_view->GetSettings()->SetDefaultFontSize(12);
  web_view->MainFrameWidget()->Resize(gfx::Size(400, 400));
  WebLocalFrameImpl* frame =
      static_cast<WebLocalFrameImpl*>(web_view->MainFrame());

  gfx::Point old_point;
  SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 3, 1, old_point);

  gfx::Point new_point;
  SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 3, 20,
                                            new_point);

  EXPECT_EQ(old_point.x(), new_point.x());
  EXPECT_EQ(old_point.y(), new_point.y());
}

TEST_F(SubStringUtilTest, SubstringUtilPinchZoom) {
  RegisterMockedHttpUrlLoad("content_editable_populated.html");
  WebView* web_view = static_cast<WebView*>(web_view_helper_.InitializeAndLoad(
      base_url_ + "content_editable_populated.html"));
  web_view->GetSettings()->SetDefaultFontSize(12);
  web_view->MainFrameWidget()->Resize(gfx::Size(400, 400));
  WebLocalFrameImpl* frame =
      static_cast<WebLocalFrameImpl*>(web_view->MainFrame());

  gfx::Point baseline_point;
  base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
      SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 10, 3,
                                                baseline_point);
  ASSERT_TRUE(result);

  web_view->SetPageScaleFactor(3);

  gfx::Point point_after_zoom;
  result.reset(SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 10,
                                                         3, point_after_zoom));
  ASSERT_TRUE(result);

  // We won't have moved by a full factor of 3 because of the translations, but
  // we should move by a factor of >2.
  EXPECT_LT(2 * baseline_point.x(), point_after_zoom.x());
  EXPECT_LT(2 * baseline_point.y(), point_after_zoom.y());
}

// Style can be dirty when the range is asked for, without layout being dirty:
// a hover or a selection that changes colors is enough.
TEST_F(SubStringUtilTest, SubstringUtilWithDirtyStyle) {
  RegisterMockedHttpUrlLoad("content_editable_populated.html");
  WebView* web_view = static_cast<WebView*>(web_view_helper_.InitializeAndLoad(
      base_url_ + "content_editable_populated.html"));
  web_view->MainFrameWidget()->Resize(gfx::Size(400, 400));
  WebLocalFrameImpl* frame =
      static_cast<WebLocalFrameImpl*>(web_view->MainFrame());
  web_view->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  Document* document = frame->GetFrame()->GetDocument();
  document->body()->SetInlineStyleProperty(CSSPropertyID::kColor, "red");
  ASSERT_TRUE(document->NeedsLayoutTreeUpdate());
  ASSERT_FALSE(frame->GetFrame()->View()->NeedsLayout());

  gfx::Point baseline_point;
  base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
      SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 10, 3,
                                                baseline_point);
  ASSERT_TRUE(result);
  EXPECT_EQ(3, CFAttributedStringGetLength(result.get()));
}

// Every point of a word gives that word and nothing else: not the space, the
// punctuation or the paragraph break after the word's last character.
TEST_F(SubStringUtilTest, AttributedWordAtPointIsWholeWord) {
  EXPECT_THAT(WordsAlongFirstLine(LoadBody("<div>jam kite</div>")),
              testing::ElementsAre("jam", " ", "kite"));
  EXPECT_THAT(
      WordsAlongFirstLine(LoadBody("<div>jam, kite.</div><div>next</div>")),
      testing::ElementsAre("jam", ",", " ", "kite", "."));
  EXPECT_THAT(WordsAlongFirstLine(LoadBody("<div>jam</div><div>kite</div>")),
              testing::ElementsAre("jam"));
}

// A word can be in more than one node.
TEST_F(SubStringUtilTest, AttributedWordAtPointAcrossNodes) {
  EXPECT_THAT(
      WordsAlongFirstLine(LoadBody("<div><b>ja</b>m k<i>it</i>e</div>")),
      testing::ElementsAre("jam", " ", "kite"));
  EXPECT_THAT(
      WordsAlongFirstLine(LoadBody("<div>j<b>am</b></div><div>kite</div>")),
      testing::ElementsAre("jam"));
}

// A range can start and end in different nodes.
TEST_F(SubStringUtilTest, AttributedSubstringInRangeAcrossNodes) {
  WebLocalFrameImpl* frame =
      LoadBody("<div><i>jam</i> and <b>tin</b></div><div>kite</div>");

  gfx::Point baseline_point;
  base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
      SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 0, 11,
                                                baseline_point);
  ASSERT_TRUE(result);
  EXPECT_EQ("jam and tin", ToString(result.get()));

  result = SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 4, 7,
                                                     baseline_point);
  ASSERT_TRUE(result);
  EXPECT_EQ("and tin", ToString(result.get()));

  result = SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 8, 8,
                                                     baseline_point);
  ASSERT_TRUE(result);
  EXPECT_EQ("tin\nkite", ToString(result.get()));
}

// A triple click on a line that ends with a <br> selects the line and the line
// break. That range ends at the start of the text node after the <br>, so it
// starts and ends in different nodes.
TEST_F(SubStringUtilTest, AttributedSubstringInRangeWithLineBreak) {
  WebLocalFrameImpl* frame = LoadBody("<h1>jam tin<br>kite</h1>");

  gfx::Point baseline_point;
  base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
      SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 0, 8,
                                                baseline_point);
  ASSERT_TRUE(result);
  EXPECT_EQ("jam tin\n", ToString(result.get()));
}

TEST_F(SubStringUtilTest, SubstringUtilIframe) {
  RegisterMockedHttpUrlLoad("single_iframe.html");
  RegisterMockedHttpUrlLoad("visible_iframe.html");
  WebView* web_view = static_cast<WebView*>(
      web_view_helper_.InitializeAndLoad(base_url_ + "single_iframe.html"));
  web_view->GetSettings()->SetDefaultFontSize(12);
  web_view->GetSettings()->SetJavaScriptEnabled(true);
  web_view->MainFrameWidget()->Resize(gfx::Size(400, 400));
  WebLocalFrameImpl* main_frame =
      static_cast<WebLocalFrameImpl*>(web_view->MainFrame());
  WebLocalFrameImpl* child_frame = WebLocalFrameImpl::FromFrame(
      To<LocalFrame>(main_frame->GetFrame()->Tree().FirstChild()));

  gfx::Point baseline_point;
  base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
      SubstringUtil::AttributedSubstringInRange(child_frame->GetFrame(), 11, 7,
                                                baseline_point);
  ASSERT_TRUE(result);

  gfx::Point point(baseline_point);
  result.reset(SubstringUtil::AttributedWordAtPoint(
      main_frame->FrameWidgetImpl(), point, baseline_point));
  ASSERT_TRUE(result);

  int y_before_change = baseline_point.y();

  // Now move the <iframe> down by 100px.
  main_frame->ExecuteScript(WebScriptSource(
      "document.querySelector('iframe').style.marginTop = '100px';"));

  point = gfx::Point(point.x(), point.y() + 100);
  result.reset(SubstringUtil::AttributedWordAtPoint(
      main_frame->FrameWidgetImpl(), point, baseline_point));
  ASSERT_TRUE(result);

  EXPECT_EQ(y_before_change, baseline_point.y() - 100);
}

namespace {

// A plugin that has the word "plugin" everywhere but in its left quarter.
class WordPlugin : public FakeWebPlugin {
 public:
  explicit WordPlugin(const WebPluginParams& params) : FakeWebPlugin(params) {}

  std::optional<TextForLookup> GetWordAtPosition(
      const gfx::PointF& position) override {
    if (position.x() < 10) {
      return std::nullopt;
    }
    TextForLookup word;
    word.text = WebString::FromUtf8("plugin");
    word.font_name = WebString::FromUtf8("Helvetica");
    word.font_size = 20;
    word.baseline_origin = position + gfx::Vector2dF(-5, 3);
    return word;
  }

  std::optional<TextForLookup> GetSelectedTextForLookup() override {
    TextForLookup selection;
    selection.text = WebString::FromUtf8("selected text");
    selection.font_name = WebString::FromUtf8("Helvetica");
    selection.font_size = 20;
    selection.baseline_origin = gfx::PointF(5, 30);
    return selection;
  }
};

class WordPluginWebFrameClient : public frame_test_helpers::TestWebFrameClient {
 public:
  WebPlugin* CreatePlugin(const WebPluginParams& params) override {
    return new WordPlugin(params);
  }
};

}  // namespace

TEST_F(SubStringUtilTest, AttributedWordAtPointInPlugin) {
  ScopedFakePluginRegistry fake_plugins;
  RegisterMockedHttpUrlLoad("plugin_container.html");
  // Must outlive `web_view_helper`.
  WordPluginWebFrameClient frame_client;
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view = web_view_helper.InitializeAndLoad(
      base_url_ + "plugin_container.html", &frame_client);
  web_view->GetSettings()->SetPluginsEnabled(true);
  web_view->MainFrameWidget()->Resize(gfx::Size(300, 300));
  web_view->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);
  test::RunPendingTasks();
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();

  // #translated-plugin covers (10, 10) to (50, 50).
  gfx::Point baseline_point;
  base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
      SubstringUtil::AttributedWordAtPoint(frame->FrameWidgetImpl(),
                                           gfx::Point(45, 30), baseline_point);
  ASSERT_TRUE(result);
  NSAttributedString* string = base::apple::CFToNSPtrCast(result.get());
  EXPECT_EQ("plugin", String(string.string));
  NSFont* font = [string attribute:NSFontAttributeName
                           atIndex:0
                    effectiveRange:nullptr];
  ASSERT_TRUE(font);
  EXPECT_EQ("Helvetica", String(font.fontName));
  EXPECT_EQ(20, font.pointSize);
  EXPECT_EQ(gfx::Point(40, 33), baseline_point);

  // The plugin has no word here.
  result = SubstringUtil::AttributedWordAtPoint(
      frame->FrameWidgetImpl(), gfx::Point(15, 30), baseline_point);
  EXPECT_FALSE(result);
}

TEST_F(SubStringUtilTest, AttributedSubstringInRangeInPlugin) {
  ScopedFakePluginRegistry fake_plugins;
  RegisterMockedHttpUrlLoad("plugin_container.html");
  // Must outlive `web_view_helper`.
  WordPluginWebFrameClient frame_client;
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view = web_view_helper.InitializeAndLoad(
      base_url_ + "plugin_container.html", &frame_client);
  web_view->GetSettings()->SetPluginsEnabled(true);
  web_view->MainFrameWidget()->Resize(gfx::Size(300, 300));
  web_view->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);
  test::RunPendingTasks();
  WebLocalFrameImpl* frame = web_view->MainFrameImpl();

  // Without focus on the plugin, the range is one in the document's text, and
  // the document has none.
  gfx::Point baseline_point;
  base::apple::ScopedCFTypeRef<CFAttributedStringRef> result =
      SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 0, 13,
                                                baseline_point);
  NSAttributedString* string = base::apple::CFToNSPtrCast(result.get());
  EXPECT_EQ(0u, string.length);

  // With focus on the plugin, the range is one in the plugin's selected text.
  // #translated-plugin starts at (10, 10).
  frame->GetFrame()
      ->GetDocument()
      ->getElementById(AtomicString("translated-plugin"))
      ->Focus();
  result = SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 0, 13,
                                                     baseline_point);
  ASSERT_TRUE(result);
  string = base::apple::CFToNSPtrCast(result.get());
  EXPECT_EQ("selected text", String(string.string));
  NSFont* font = [string attribute:NSFontAttributeName
                           atIndex:0
                    effectiveRange:nullptr];
  ASSERT_TRUE(font);
  EXPECT_EQ("Helvetica", String(font.fontName));
  EXPECT_EQ(20, font.pointSize);
  EXPECT_EQ(gfx::Point(15, 40), baseline_point);

  // A range that starts at the selected text's start can be shorter.
  result = SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 0, 8,
                                                     baseline_point);
  ASSERT_TRUE(result);
  string = base::apple::CFToNSPtrCast(result.get());
  EXPECT_EQ("selected", String(string.string));

  // The plugin doesn't know where other ranges are.
  result = SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 9, 4,
                                                     baseline_point);
  EXPECT_FALSE(result);
  result = SubstringUtil::AttributedSubstringInRange(frame->GetFrame(), 0, 14,
                                                     baseline_point);
  EXPECT_FALSE(result);
}

}  // namespace blink
