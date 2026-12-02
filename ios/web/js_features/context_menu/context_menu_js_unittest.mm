// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>

#import <vector>

#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/values.h"
#import "ios/web/common/web_view_creation_util.h"
#import "ios/web/js_features/context_menu/context_menu_constants.h"
#import "ios/web/public/js_messaging/web_view_js_utils.h"
#import "ios/web/public/test/fakes/crw_fake_script_message_handler.h"
#import "ios/web/public/test/javascript_test.h"
#import "ios/web/public/test/js_test_util.h"
#import "net/base/apple/url_conversions.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "url/gurl.h"

// Unit tests for ios/web/web_state/js/resources/context_menu.js.

using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace {

// Request id used for `findElementAtPoint` call.
const char kRequestId[] = "UNIQUE_IDENTIFIER";

// The base url for loaded web pages.
const char kTestUrl[] = "https://chromium.test/";

// The path pointing to a sample image.
const char kImagePath[] = "/chromium_logo.png";

// A point in the web view's coordinate space on the image returned by
// `GetHtmlForImage()`.
const CGPoint kPointOnImage = {50.0, 10.0};
// A point in the web view's coordinate space within the document bounds but not
// on the image returned by `GetHtmlForImage()`.
const CGPoint kPointOutsideImage = {50.0, 100.0};

// A point in the web view's coordinate space on the svg link returned by
// `GetHtmlForSvgLink()` and `GetHtmlForSvgXlink()`.
const CGPoint kPointOnSvgLink = {50.0, 75.0};
// A point in the web view's coordinate space within the svg element but not
// on the svg link returned by `GetHtmlForSvgLink()` and `GetHtmlForSvgXlink()`.
const CGPoint kPointOutsideSvgLink = {50.0, 10.0};

// A point in the web view's coordinate space on the shadow DOM link returned by
// `GetHtmlForShadowDomLink()`.
const CGPoint kPointOnShadowDomLink = {5.0, 2.0};
// A point in the web view's coordinate space within the shadow DOM returned by
// `GetHtmlForShadowDomLink()` but not on the link.
const CGPoint kPointOutsideShadowDomLink = {50.0, 75.0};

// A point in the web view's coordinate space outside of the document bounds.
const CGPoint kPointOutsideDocument = {150.0, 150.0};

// A base64 encoded gif image of a single white pixel.
const char kFallbackImageSource[] = "data:image/gif;base64,R0lGODlhAQABAIAAAP7/"
                                    "/wAAACH5BAAAAAAALAAAAAABAAEAAAICRAEAOw==";

// A base64 encoded svg image of a 600x600 blue square.
const char kImageSource[] =
    "data:image/"
    "svg+xml;base64,PD94bWwgdmVyc2lvbj0iMS4wIiBlbmNvZGluZz0iVVRGLTgiI"
    "HN0YW5kYWxvbmU9InllcyI/"
    "Pgo8c3ZnIHdpZHRoPSI2MDAiIGhlaWdodD0iNjAwIiB4bWxucz0i"
    "aHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHZlcnNpb249IjEuMSI+"
    "CjxyZWN0IHdpZHRoPSI"
    "2MDAiIGhlaWdodD0iNjAwIiBmaWxsPSIjMDA2NmZmIi8+Cjwvc3ZnPg==";

// Alt text on image element for accessibility.
const char kImageAlt[] = "Some alt text for an image";

// Style used to size the image returned by `GetHtmlForImage()`.
const char kImageSizeStyle[] = "width:100%;height:25%;";

// Style used to size a div with the background image set.
const char kBackgroundDivStyle[] = "width:100%;height:25px;";

// Style used to create an overlay div.
const char kOverlayDivStyle[] = "position:fixed;left:0;top:0;width:100%;height:"
                                "100%;background-color:black;";

// Returns HTML for a test webpage with the given `head` and `body`.
NSString* GetHtmlForPage(NSString* head, NSString* body) {
  return [NSString
      stringWithFormat:
          @"<html><head>"
           "<style>body { font-size:14em; }</style>"
           "<meta name=\"viewport\" content=\"user-scalable=no, width=100\">"
           "%@"
           "</head><body><p>%@</p></body></html>",
          head ? head : @"", body];
}

// Returns HTML for a link to `href`, with `text`, `id` and inline `style`.
NSString* GetHtmlForLink(const char* id,
                         const char* href,
                         const char* text,
                         const char* style) {
  std::string style_attribute =
      style ? base::StringPrintf("style=\"%s\" ", style) : "";
  return [NSString stringWithFormat:@"<a id=\"%s\" %shref=\"%s\">%s</a>", id,
                                    style_attribute.c_str(), href, text];
}

// Returns HTML for a link to `href`, display `text`, and inline `style`.
NSString* GetHtmlForLink(const char* href,
                         const char* text,
                         const char* style) {
  return GetHtmlForLink("link", href, text, style);
}

// Returns HTML for an SVG shape which links to `href`.
NSString* GetHtmlForSvgLink(const char* href) {
  NSString* svg_shape = @"<rect y=\"50\" width=\"100\" height=\"50\"/>";
  return [NSString
      stringWithFormat:
          @"<svg width=\"100\" height=\"100\"><a href=\"%s\">%@</a></svg>",
          href, svg_shape];
}

// Returns HTML for an SVG shape which links to `href` with an xlink:href.
NSString* GetHtmlForSvgXlink(const char* href) {
  NSString* svg_shape = @"<rect y=\"50\" width=\"100\" height=\"50\"/>";
  return [NSString stringWithFormat:@"<svg width=\"100\" height=\"100\"><a "
                                    @"xlink:href=\"%s\">%@</a></svg>",
                                    href, svg_shape];
}

// Returns HTML for a link to `href` and display text `text`.
NSString* GetHtmlForLink(const char* href, NSString* text) {
  return GetHtmlForLink(href, base::SysNSStringToUTF8(text).c_str(),
                        /*style=*/nullptr);
}

// Returns HTML for a shadow DOM link to `href` and display text `text`.
NSString* GetHtmlForShadowDomLink(const char* href, NSString* text) {
  NSString* shadow_html = [NSString
      stringWithFormat:@"<div style=\"height:100px;font-size:20px\">%@</div>",
                       GetHtmlForLink(href, text)];
  return [NSString
      stringWithFormat:
          @"<div id='largeDiv' style='height:100px'></div>"
          @"<script>var shadow = "
          @"document.getElementById('largeDiv').attachShadow({mode: 'open'});"
          @"shadow.innerHTML = '%@';"
          @"</script>",
          shadow_html];
}

// Returns html for an image styled to fill the width and top 25% of its
// container. `source` must be provided, but specifying an image `title` and
// inline `style` are optional.
NSString* GetHtmlForImage(const char* source,
                          const char* alt_text,
                          const char* title,
                          const char* style) {
  const char* additional_css = style ? style : "";
  NSString* image_title =
      title ? [NSString stringWithFormat:@"title='%s' ", title] : @"";
  return [NSString
      stringWithFormat:@"<img id='image' %@style='%s%s' src='%s' alt='%s'/>",
                       image_title, kImageSizeStyle, additional_css, source,
                       alt_text];
}

// Returns html for an image styled to fill the width and top 25% of its
// container.
NSString* GetHtmlForImage() {
  return GetHtmlForImage(kImageSource, kImageAlt, /*title=*/nullptr,
                         /*style=*/nullptr);
}

// Returns html for an image styled to fill the width and top 25% of its
// container.
NSString* ImageHtmlWithSource(std::string source) {
  return GetHtmlForImage(source.c_str(), kImageAlt, /*title=*/nullptr,
                         /*style=*/nullptr);
}

}  // namespace

namespace web {

// Test fixture to test `findElementAtPoint` function defined in
// main_frame_context_menu.ts.
class ContextMenuJsFindElementAtPointTest : public web::JavascriptTest {
 public:
  ContextMenuJsFindElementAtPointTest()
      : script_message_handler_([[CRWFakeScriptMessageHandler alloc] init]) {
    web_view().frame = CGRectMake(0.0, 0.0, 100.0, 100.0);
    [web_view().configuration.userContentController
        addScriptMessageHandler:script_message_handler_
                           name:@"FindElementResultHandler"];
  }

  void SetUp() override {
    web::JavascriptTest::SetUp();

    test_server_.ServeFilesFromSourceDirectory(
        base::FilePath("ios/testing/data/http_server_files/"));
    ASSERT_TRUE(test_server_.Start());

    AddGCrWebScript();
    AddUserScript(@"all_frames_context_menu");
    AddUserScript(@"main_frame_context_menu");
  }

 protected:
  // Returns details of the DOM element at the given `point` in the web view
  // viewport's coordinate space.
  base::DictValue FindElementAtPoint(CGPoint point) {
    bool gCrWeb_injected = web::test::WaitForInjectedScripts(web_view());
    if (!gCrWeb_injected) {
      // This EXPECT_TRUE call will always fail. However, add the conditional to
      // also return null and prevent further execution of this method.
      EXPECT_TRUE(gCrWeb_injected);
      return base::DictValue();
    }

    // Force layout
    web::test::ExecuteJavaScriptInWebView(
        web_view(), @"document.getElementsByTagName('p')");

    // Clear previous script message response.
    script_message_handler_.lastReceivedScriptMessage = nil;

    ExecuteFindElementFromPointJavaScript(point);

    // Wait for response.
    EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return !!script_message_handler_.lastReceivedScriptMessage;
    }));

    if (!script_message_handler_.lastReceivedScriptMessage) {
      return base::DictValue();
    }
    return std::move(
               *web::ValueResultFromWKResult(
                   script_message_handler_.lastReceivedScriptMessage.body))
        .TakeDict();
  }

  // Finds the element at the given `point` and compares it against
  // `expected_result`. Retries if there is a mismatch.  Without
  // the retry logic, these tests fail flakily, possibly because they attempt to
  // find the element before the webview has completed layout and/or
  // rendering. This occurs on all iOS versions, but seems to be worse on iOS
  // 15. Adding a fixed delay seems to give the webview enough time to make
  // itself ready for the test, but retrying allows for the delay to be as short
  // as possible.
  // TODO(crbug.com/40772520): Find a better "ready" signal for the webview and
  // remove this retry logic.
  void CheckElementResult(CGPoint point,
                          const base::DictValue& expected_result,
                          const std::vector<const char*>& ignored_keys = {}) {
    constexpr int kNumTries = 13;
    for (int i = 0; i < kNumTries; ++i) {
      base::DictValue result = FindElementAtPoint(point);
      for (const char* key : ignored_keys) {
        result.Remove(key);
      }
      if (result == expected_result) {
        return;
      } else if (i == kNumTries - 1) {
        ASSERT_EQ(result, expected_result);
      }
    }
  }

  void CheckElementResult(NSString* elementId,
                          const base::DictValue& expected_result,
                          const std::vector<const char*>& ignored_keys = {}) {
    EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      base::DictValue result =
          FindElementAtPoint(FindPointFromElement(elementId));
      for (const char* key : ignored_keys) {
        result.Remove(key);
      }
      return result == expected_result;
    }));
  }

  // Returns web view's content size from the current web state.
  CGSize GetWebViewContentSize() { return web_view().scrollView.contentSize; }

  bool LoadHtml(NSString* html) {
    return web::test::LoadHtml(web_view(), html, GetTestURL());
  }

  // Returns the test page URL.
  NSURL* GetTestURL() { return net::NSURLWithGURL(GURL(kTestUrl)); }

  // Returns the expected frame ID of the main frame.
  NSString* GetMainFrameId() {
    return web::test::ExecuteJavaScript(web_view(), @"__gCrWeb.getFrameId()");
  }

  // Returns the expected frame ID of the iframe.
  NSString* GetIframeFrameId() {
    return web::test::ExecuteJavaScript(web_view(),
                                        @"document.getElementById('iframe')."
                                        @"contentWindow.__gCrWeb.getFrameId()");
  }

  // Executes `findElementAtPoint` script with the given `point` in the
  // web view viewport's coordinate space.
  id ExecuteFindElementFromPointJavaScript(CGPoint point) {
    CGFloat scale = web_view().scrollView.zoomScale;
    NSString* script = [NSString
        stringWithFormat:@"__gCrWeb.getRegisteredApi('contextMenu')."
                         @"getFunction('findElementAtPoint')('%"
                         @"s', %g, %g)",
                         kRequestId, point.x / scale, point.y / scale];

    return web::test::ExecuteJavaScript(web_view(), script);
  }

  // Returns point for the given `elementId`.
  CGPoint FindPointFromElement(NSString* elementId) {
    NSString* script = [NSString
        stringWithFormat:
            @"(function (){\n"
            @"var bounds = "
            @"document.getElementById('%@').getBoundingClientRect();\n"
            @"return {x: bounds.x, y: bounds.y};\n"
            @"})();",
            elementId];

    NSDictionary* body = web::test::ExecuteJavaScript(web_view(), script);
    return CGPointMake(
        [body[@"x"] floatValue] * web_view().scrollView.zoomScale,
        [body[@"y"] floatValue] * web_view().scrollView.zoomScale);
  }

  net::EmbeddedTestServer test_server_;

  // Handles script message responses sent from `web_view()`.
  CRWFakeScriptMessageHandler* script_message_handler_;
};

#pragma mark - Long press with Surrounding text

TEST_F(ContextMenuJsFindElementAtPointTest, FetchSurroundingText) {
  NSString* html =
      @"<html><head>"
       "<meta name=\"viewport\" content=\"user-scalable=no, width=100\">"
       "</head><body><div>This is the address's first line</div>"
       "<p id=\"ips\">Lorem ipsum<span>dolor sit amet. 49 WEST</span>27TH "
       "STREET "
       "reprehenderit sed cumque magni ut omnis sint est deserunt eveniet non "
       "omnis esse et debitis labore et Quis consequatur.</p>"
       "</body></html>";

  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementTagName, "P")
                            .Set(kContextMenuElementSurroundingText,
                                 "This is the address's first line Lorem ipsum "
                                 "dolor sit amet. 49 WEST "
                                 "27TH STREET reprehenderit sed cumque magni "
                                 "ut omnis sint est des")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  std::vector<const char*> ignored_keys;
  ignored_keys.push_back(kContextMenuElementInnerText);
  ignored_keys.push_back(kContextMenuElementTextOffset);
  ignored_keys.push_back(kContextMenuElementSurroundingTextOffset);
  CheckElementResult(@"ips", expected_value, ignored_keys);
}

#pragma mark - Surrounding text edge cases

TEST_F(ContextMenuJsFindElementAtPointTest, ExtractSurroundingText) {
  NSString* elementId = @"parc";
  NSString* html = [NSString
      stringWithFormat:
          @"<html><body>X<p id=\"%@\">10 Rue du Parc</p>Y</body></html>",
          elementId];
  ASSERT_TRUE(LoadHtml(html));

  NSString* script =
      [NSString stringWithFormat:
                    @"(function (){\n"
                    @"var range = document.createRange();\n"
                    @"var node = document.getElementById('%@').childNodes[0];\n"
                    @"range.setStart(node, 0);\n"
                    @"range.setEnd(node, 0);\n"
                    @"return "
                    @"__gCrWeb.getRegisteredApi('contextMenuAllFrames')."
                    @"getFunction('getSurroundingText')(range);\n"
                    @"})();",
                    elementId];

  NSDictionary* body = web::test::ExecuteJavaScript(web_view(), script);
  ASSERT_TRUE(body);
  ASSERT_TRUE([body isKindOfClass:[NSDictionary class]]);
  EXPECT_NSEQ(@"X 10 Rue du Parc Y", body[@"text"]);
  EXPECT_EQ(2, [body[@"position"] floatValue]);
}

#pragma mark - Image without link

// Tests that the correct src and referrer are found for an image.
TEST_F(ContextMenuJsFindElementAtPointTest, FindImageElementAtPoint) {
  NSString* html = GetHtmlForPage(/*head=*/nil, GetHtmlForImage());
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that an explicit `<meta name="referrer" content="default">` tag
// reports "default" rather than an empty referrer policy.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageElementAtPointWithExplicitDefaultReferrerPolicy) {
  NSString* const head = @"<meta name=\"referrer\" content=\"default\">";
  NSString* html = GetHtmlForPage(head, GetHtmlForImage());
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "default")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that the correct src is found for picture elements.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageElementAtPointInPictureElement) {
  NSString* backing_image_html = GetHtmlForImage(
      kFallbackImageSource, kImageAlt, /*title=*/nullptr, /*style=*/nullptr);
  NSString* html_for_picture = [NSString
      stringWithFormat:@"<picture style='%s'><source media='(min-width:0px)' "
                       @"srcset='%s'>%@</picture>",
                       kImageSizeStyle, kImageSource, backing_image_html];
  NSString* html = GetHtmlForPage(/*head=*/nil, html_for_picture);
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that the correct src is found for elements with background-image.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageElementAtPointBackgroundImageCSS) {
  NSString* html_for_div =
      [NSString stringWithFormat:@"<div style='background-image:url(%s);%s' />",
                                 kImageSource, kBackgroundDivStyle];
  NSString* html = GetHtmlForPage(/*head=*/nil, html_for_div);
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that the correct src is found for images behind transparent layers.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageElementAtPointBehindTransparentLayer) {
  NSString* html_for_img = GetHtmlForImage(
      kImageSource, kImageAlt, /*title=*/nullptr, /*style=*/nullptr);
  NSString* html_for_div =
      [NSString stringWithFormat:@"%@<div style='%sopacity:0;' />",
                                 html_for_img, kOverlayDivStyle];
  NSString* html = GetHtmlForPage(/*head=*/nil, html_for_div);
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that opaque objects block image selection underneath.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageElementAtPointBehindOpaqueLayer) {
  NSString* html_for_img = GetHtmlForImage(
      kImageSource, kImageAlt, /*title=*/nullptr, /*style=*/nullptr);
  NSString* html_for_div =
      [NSString stringWithFormat:@"%@<div style='%sopacity:1;' />",
                                 html_for_img, kOverlayDivStyle];
  NSString* html = GetHtmlForPage(/*head=*/nil, html_for_div);
  ASSERT_TRUE(LoadHtml(html));

  // Check that nothing was caught instead (no TagName).
  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  std::vector<const char*> ignored_keys;
  ignored_keys.push_back(kContextMenuElementTextOffset);

  CheckElementResult(kPointOnImage, expected_value, ignored_keys);
}

// Tests that the correct title is found for an image.
TEST_F(ContextMenuJsFindElementAtPointTest, FindImageElementWithTitleAtPoint) {
  const char image_title[] = "Hello world!";
  NSString* html = GetHtmlForPage(
      /*head=*/nil,
      GetHtmlForImage(kImageSource, kImageAlt, image_title, /*style=*/nullptr));

  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTitle, image_title)
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that the correct natural size is found for an image.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageElementWithNaturalSizeAtPoint) {
  NSString* html = GetHtmlForPage(/*head=*/nil, GetHtmlForImage());
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that image details are not returned for a point outside of the document
// margins.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageElementAtPointOutsideDocument) {
  NSString* html = GetHtmlForPage(/*head=*/nil, GetHtmlForImage());
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOutsideDocument, expected_value);
}

// Tests that image details are not returned for a point outside of the element.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageElementAtPointOutsideElement) {
  NSString* html = GetHtmlForPage(/*head=*/nil, GetHtmlForImage());
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOutsideImage, expected_value);
}

#pragma mark - Image with link

// Tests that an image link returns details for both the image and the link
// destination when the image source is a file:// url.
TEST_F(ContextMenuJsFindElementAtPointTest, FindLinkImageAtPointForFileUrl) {
  const char image_link[] = "file:///linky";
  NSString* html = GetHtmlForPage(
      /*head=*/nil, GetHtmlForLink(image_link, GetHtmlForImage()));
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, image_link)
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that an image link does not return image and link details for a point
// outside the document.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindLinkImageAtPointOutsideDocument) {
  const char image_link[] = "file:///linky";
  NSString* html = GetHtmlForPage(
      /*head=*/nil, GetHtmlForLink(image_link, GetHtmlForImage()));
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOutsideDocument, expected_value);
}

// Tests that an image link does not return image and link details for a point
// outside the element.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindLinkImageAtPointOutsideElement) {
  const char image_link[] = "file:///linky";
  NSString* html = GetHtmlForPage(
      /*head=*/nil, GetHtmlForLink(image_link, GetHtmlForImage()));
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOutsideImage, expected_value);
}

// Tests that an image link returns details for both the image and the link
// destination when the image source is a relative url.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindLinkImageAtPointForRelativeUrl) {
  const char image_link[] = "http://destination/";
  std::string image_source = test_server_.GetURL(kImagePath).spec();
  NSString* html = GetHtmlForPage(
      /*head=*/nil,
      GetHtmlForLink(image_link, ImageHtmlWithSource(image_source)));
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, image_source)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, image_link)
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that an image link returns details for both the image and the link when
// the link points to JavaScript that is not a NOP.
TEST_F(ContextMenuJsFindElementAtPointTest, FindImageLinkedToJavaScript) {
  const char image_link[] = "javascript:console.log('whatever')";
  std::string image_source = test_server_.GetURL(kImagePath).spec();
  NSString* html = GetHtmlForPage(
      /*head=*/nil,
      GetHtmlForLink(image_link, ImageHtmlWithSource(image_source)));

  // A page with a link with some JavaScript that does not result in a NOP.
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, image_source)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, image_link)
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that an image link returns details for only the image and not the link
// when the link points to NOP JavaScript.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageLinkedToNOPJavaScriptSemicolon) {
  const char image_link[] = "javascript:;";
  std::string image_source = test_server_.GetURL(kImagePath).spec();

  NSString* html = GetHtmlForPage(
      /*head=*/nil,
      GetHtmlForLink(image_link, ImageHtmlWithSource(image_source)));

  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, image_source)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  // Make sure the returned JSON does not have an 'href' key.
  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that an image link returns details for only the image and not the link
// when the link points to NOP JavaScript.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageLinkedToNOPJavaScriptVoid) {
  const char image_link[] = "javascript:void(0);";
  std::string image_source = test_server_.GetURL(kImagePath).spec();
  NSString* html = GetHtmlForPage(
      /*head=*/nil,
      GetHtmlForLink(image_link, ImageHtmlWithSource(image_source)));
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, image_source)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  // Make sure the returned JSON does not have an 'href' key.
  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that an image link returns details for only the image and not the link
// when the link points to NOP JavaScript.
TEST_F(ContextMenuJsFindElementAtPointTest,
       FindImageLinkedToNOPJavaScriptMultipleVoid) {
  const char image_link[] = "javascript:void(0);  void(0); void(0)";
  NSString* html = GetHtmlForPage(
      /*head=*/nil, GetHtmlForLink(image_link, GetHtmlForImage()));
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementSource, kImageSource)
                            .Set(kContextMenuElementAlt, kImageAlt)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementTagName, "img")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  // Make sure the returned JSON does not have an 'href' key.
  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that only the parent link details are returned for an image with
// "-webkit-touch-callout:none" style and a parent link.
TEST_F(ContextMenuJsFindElementAtPointTest, LinkOfImageWithCalloutNone) {
  const char image_link[] = "http://destination/";
  NSString* image_html =
      GetHtmlForImage(kImageSource, kImageAlt, /*title=*/nullptr,
                      "-webkit-touch-callout:none;");
  NSString* html =
      GetHtmlForPage(/*head=*/nil, GetHtmlForLink(image_link, image_html));

  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementInnerText, "")
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, image_link)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

#pragma mark - SVG shape links

// Tests that an SVG shape link returns details for the link.
TEST_F(ContextMenuJsFindElementAtPointTest, FindSvgLinkAtPoint) {
  const char link[] = "file:///linky";
  NSString* html = GetHtmlForPage(/*head=*/nil, GetHtmlForSvgLink(link));
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, link)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnSvgLink, expected_value);
}

// Tests that an SVG shape xlink returns details for the link.
TEST_F(ContextMenuJsFindElementAtPointTest, FindSvgXlinkAtPoint) {
  const char link[] = "file:///linky";
  NSString* html = GetHtmlForPage(/*head=*/nil, GetHtmlForSvgXlink(link));
  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, link)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnSvgLink, expected_value);
}

// Tests that a point within an SVG element but outside a linked shape does not
// return details for the link.
TEST_F(ContextMenuJsFindElementAtPointTest, FindSvgLinkAtPointOutsideElement) {
  const char link[] = "file:///linky";
  NSString* html = GetHtmlForPage(/*head=*/nil, GetHtmlForSvgXlink(link));
  ASSERT_TRUE(LoadHtml(html));

  // Check that nothing was caught instead (no TagName).
  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  std::vector<const char*> ignored_keys;
  ignored_keys.push_back(kContextMenuElementTextOffset);

  CheckElementResult(kPointOutsideSvgLink, expected_value, ignored_keys);
}

#pragma mark -

// Tests that a text input field prevents returning details for an image behind
// the field.
TEST_F(ContextMenuJsFindElementAtPointTest, TextAreaStopsProximity) {
  NSString* body = GetHtmlForImage();
  // Cover the image with a text input.
  NSString* text_area = [NSString
      stringWithFormat:@"<input type='text' name='name' "
                       @"style='position:absolute;left:0px;width:0px;%s'/>",
                       kImageSizeStyle];
  body = [body stringByAppendingString:text_area];

  ASSERT_TRUE(web::test::LoadHtml(
      web_view(), GetHtmlForPage(/*head=*/nil, body), GetTestURL()));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnImage, expected_value);
}

// Tests that `findElementAtPoint` reports "never" as the referrer
// policy for pages that have an unsupported policy in a meta tag.
// TODO(crbug.com/351951385): Fix the flakiness in this test and re-enable.
TEST_F(ContextMenuJsFindElementAtPointTest,
       DISABLED_UnsupportedReferrerPolicy) {
  // A page with an unsupported referrer meta tag and an image.
  NSString* const head =
      @"<meta name=\"referrer\" content=\"unsupported-value\">";
  NSString* html = GetHtmlForPage(head, GetHtmlForImage());

  ASSERT_TRUE(LoadHtml(html));

  base::DictValue result = FindElementAtPoint(FindPointFromElement(@"image"));
  auto* policy = result.FindString(kContextMenuElementReferrerPolicy);
  ASSERT_TRUE(policy);
  EXPECT_STREQ("never", policy->c_str());
}

// Tests that `findElementAtPoint` finds an element at the bottom of a
// very long page.
// TODO(crbug.com/40772520): Fix on iOS 15 and reenable. This test appears to
// fail flakily if the webview is not in the view hierarchy.
TEST_F(ContextMenuJsFindElementAtPointTest, DISABLED_LinkOfTextFromTallPage) {
  const char link[] = "http://destination/";
  NSString* body = @"<div style='height:4000px'></div>";
  body = [body stringByAppendingString:GetHtmlForLink(link, @"link")];

  ASSERT_TRUE(web::test::LoadHtml(
      web_view(), GetHtmlForPage(/*head=*/nil, body), GetTestURL()));

  // Force layout to ensure `content_height` below is correct.
  EXPECT_TRUE(web::test::WaitForInjectedScripts(web_view()));
  web::test::ExecuteJavaScriptInWebView(web_view(),
                                        @"document.getElementsByTagName('p')");

  // Scroll the webView to the bottom to make the link accessible.
  CGFloat content_height = GetWebViewContentSize().height;
  // Fail the test with a clear error if the content height can not be fetched.
  ASSERT_GT(content_height, 0.0);

  CGFloat scroll_view_height = CGRectGetHeight(web_view().scrollView.frame);
  CGFloat offset = content_height - scroll_view_height;
  web_view().scrollView.contentOffset = CGPointMake(0.0, offset);

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementInnerText, "link")
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, link)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  // Link is at bottom of the page content.
  CheckElementResult(CGPointMake(50.0, content_height - 100), expected_value);
}

// Tests that `findElementAtPoint` finds a link inside shadow DOM
// content.
TEST_F(ContextMenuJsFindElementAtPointTest, ShadowDomLink) {
  const char link[] = "http://destination/";
  ASSERT_TRUE(web::test::LoadHtml(
      web_view(),
      GetHtmlForPage(/*head=*/nil, GetHtmlForShadowDomLink(link, @"link")),
      GetTestURL()));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementInnerText, "link")
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, link)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(kPointOnShadowDomLink, expected_value);
}

// Tests that a point within shadow DOM content but not on a link does not
// return details for the link.
TEST_F(ContextMenuJsFindElementAtPointTest, PointOutsideShadowDomLink) {
  const char link[] = "http://destination/";
  ASSERT_TRUE(web::test::LoadHtml(
      web_view(),
      GetHtmlForPage(/*head=*/nil, GetHtmlForShadowDomLink(link, @"link")),
      GetTestURL()));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  std::vector<const char*> ignored_keys;
  ignored_keys.push_back(kContextMenuElementTextOffset);

  CheckElementResult(kPointOutsideShadowDomLink, expected_value, ignored_keys);
}

// Tests that a callout information about a link is displayed when
// -webkit-touch-callout property is not specified. Please see:
// https://developer.mozilla.org/en-US/docs/Web/CSS/-webkit-touch-callout
TEST_F(ContextMenuJsFindElementAtPointTest, LinkOfTextWithoutCalloutProperty) {
  const char link[] = "http://destination/";
  NSString* html = GetHtmlForPage(/*head=*/nil, GetHtmlForLink(link, @"link"));

  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementInnerText, "link")
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, link)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(@"link", expected_value);
}

// Tests that a callout information about a link is displayed when
// -webkit-touch-callout property is set to default. Please see:
// https://developer.mozilla.org/en-US/docs/Web/CSS/-webkit-touch-callout
TEST_F(ContextMenuJsFindElementAtPointTest, LinkOfTextWithCalloutDefault) {
  const char link[] = "http://destination/";
  const char link_style[] = "-webkit-touch-callout:default;";
  NSString* html =
      GetHtmlForPage(/*head=*/nil, GetHtmlForLink(link, "link", link_style));

  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementInnerText, "link")
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, link)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(@"link", expected_value);
}

// Tests that no callout information about a link is displayed when
// -webkit-touch-callout property is set to none. Please see:
// https://developer.mozilla.org/en-US/docs/Web/CSS/-webkit-touch-callout
TEST_F(ContextMenuJsFindElementAtPointTest, LinkOfTextWithCalloutNone) {
  const char link[] = "http://destination/";
  const char link_style[] = "-webkit-touch-callout:none;";
  NSString* html =
      GetHtmlForPage(/*head=*/nil, GetHtmlForLink(link, "link", link_style));

  ASSERT_TRUE(LoadHtml(html));

  // Check that nothing was caught instead (no TagName).
  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  std::vector<const char*> ignored_keys;
  ignored_keys.push_back(kContextMenuElementTextOffset);
  ignored_keys.push_back(kContextMenuElementSurroundingTextOffset);

  CheckElementResult(@"link", expected_value, ignored_keys);
}

// Tests that `-webkit-touch-callout` property can be inherited from ancestor
// if it's not specified. Please see:
// https://developer.mozilla.org/en-US/docs/Web/CSS/-webkit-touch-callout
TEST_F(ContextMenuJsFindElementAtPointTest, LinkOfTextWithCalloutFromAncestor) {
  NSString* const head = @"<style>body { -webkit-touch-callout:none; }</style>";
  const char link[] = "http://destination/";
  NSString* html = GetHtmlForPage(head, GetHtmlForLink(link, @"link"));

  ASSERT_TRUE(LoadHtml(html));

  // Check that nothing was caught instead (no TagName).
  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  std::vector<const char*> ignored_keys;
  ignored_keys.push_back(kContextMenuElementTextOffset);
  ignored_keys.push_back(kContextMenuElementSurroundingTextOffset);

  CheckElementResult(@"link", expected_value, ignored_keys);
}

// Tests that setting `-webkit-touch-callout` property can override the value
// inherited from ancestor. Please see:
// https://developer.mozilla.org/en-US/docs/Web/CSS/-webkit-touch-callout
TEST_F(ContextMenuJsFindElementAtPointTest, LinkOfTextWithCalloutOverride) {
  NSString* head = @"<style>body { -webkit-touch-callout:none; }</style>";
  const char link[] = "http://destination/";
  const char link_style[] = "-webkit-touch-callout:default;";
  NSString* html =
      GetHtmlForPage(head, GetHtmlForLink(link, "link", link_style));

  ASSERT_TRUE(LoadHtml(html));

  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementInnerText, "link")
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, link)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetMainFrameId()));

  CheckElementResult(@"link", expected_value);
}

// Tests that `findElementAtPoint` finds a link inside an iframe.
TEST_F(ContextMenuJsFindElementAtPointTest, LinkInsideIframe) {
  // Use a server file in the iframe.
  GURL iframe_url = test_server_.GetURL("/link.html");
  NSString* iframe_src = base::SysUTF8ToNSString(iframe_url.spec());

  NSString* body = [NSString
      stringWithFormat:@"<div style='position:relative;left:40px;top:40px;'>"
                       @"<iframe id='iframe' src='%@' "
                       @"style='position:absolute;left:40px;top:40px;width:"
                       @"100px;height:100px;border:none;'></iframe>"
                       @"</div>",
                       iframe_src];
  NSString* html = GetHtmlForPage(nil, body);

  // Use web::test::LoadHtml to set the same origin for the page and the iframe
  // so iframe elements can be accessed.
  ASSERT_TRUE(web::test::LoadHtml(
      web_view(), html, net::NSURLWithGURL(test_server_.GetURL("/"))));

  // Wait for the iframe and the link inside the iframe to load.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    id iframe_exists = web::test::ExecuteJavaScript(
        web_view(), @"document.getElementById('iframe') !== null");
    if (![iframe_exists boolValue]) {
      return NO;
    }
    // zoomScale starts at 1.0 before being set to its final value.
    // As the correct zoomScale is required to find the element, wait until it
    // has its final value.
    if (web_view().scrollView.zoomScale == 1.0) {
      return NO;
    }
    id link_exists = web::test::ExecuteJavaScript(
        web_view(), @"var iframe = document.getElementById('iframe');"
                    @"iframe && iframe.contentDocument && "
                    @"iframe.contentDocument.getElementById('link') !== null");
    return [link_exists boolValue];
  }));

  std::string expected_href = test_server_.GetURL("/pony.html").spec();
  auto expected_value = base::DictValue()
                            .Set(kContextMenuElementRequestId, kRequestId)
                            .Set(kContextMenuElementInnerText, "Link")
                            .Set(kContextMenuElementReferrerPolicy, "")
                            .Set(kContextMenuElementHyperlink, expected_href)
                            .Set(kContextMenuElementTagName, "a")
                            .Set(kContextMenuElementFrameIdName,
                                 base::SysNSStringToUTF8(GetIframeFrameId()));

  // Retrieve and scale tap coordinate relative to the iframe's position.
  // Position of the tap:
  // 40 for the div position
  // 40 for the iframe position
  // 40 for the link position
  // 5 to tap the center of the link
  CGFloat scale = web_view().scrollView.zoomScale;
  CGPoint tap_point = CGPointMake(125 * scale, 125 * scale);
  CheckElementResult(tap_point, expected_value);
}

}  // namespace web
