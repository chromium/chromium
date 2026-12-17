// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-blink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

class FullscreenTest : public SimTest {};

// Regression test for crbug.com/591946354: moving the fullscreen target into
// an iframe during a popover's synchronous `beforetoggle` event must not leave
// it in the old document's top layer or marked as top-layer in the iframe.
TEST_F(FullscreenTest, MoveTargetToIframeInPopoverBeforetoggle) {
  ResizeView(gfx::Size(800, 600));
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest iframe_resource("https://example.com/iframe.html", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <div id="popover" popover>popover</div>
    <div id="target">target</div>
    <iframe id="iframe" src="https://example.com/iframe.html"></iframe>
    <script>
      const popover = document.getElementById('popover');
      const target = document.getElementById('target');
      const iframe = document.getElementById('iframe');
      popover.addEventListener('beforetoggle', (e) => {
        if (e.newState === 'closed') {
          iframe.contentDocument.getElementById('host').appendChild(target);
        }
      });
    </script>
  )HTML");
  iframe_resource.Complete(R"HTML(
    <!doctype html>
    <div id="host"></div>
  )HTML");
  Compositor().BeginFrame();

  Document& main_doc = GetDocument();
  auto* popover = DynamicTo<HTMLElement>(GetElementById("popover"));
  Element* target = GetElementById("target");
  auto* iframe = DynamicTo<HTMLIFrameElement>(GetElementById("iframe"));
  ASSERT_NE(popover, nullptr);
  ASSERT_NE(target, nullptr);
  ASSERT_NE(iframe, nullptr);
  Document* iframe_doc = iframe->contentDocument();
  ASSERT_NE(iframe_doc, nullptr);

  popover->showPopover(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(popover->popoverOpen());

  LocalFrame::NotifyUserActivation(
      main_doc.GetFrame(), mojom::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*target);
  WebView().DidEnterFullscreen();
  Compositor().BeginFrame();

  EXPECT_FALSE(popover->popoverOpen());
  EXPECT_EQ(&target->GetDocument(), iframe_doc);
  EXPECT_EQ(Fullscreen::FullscreenElementFrom(main_doc), nullptr);
  EXPECT_EQ(Fullscreen::FullscreenElementFrom(*iframe_doc), nullptr);
  EXPECT_FALSE(Fullscreen::IsFullscreenFlagSetFor(*target));
  EXPECT_FALSE(target->IsInTopLayer());
  EXPECT_TRUE(main_doc.TopLayerElements().empty());
  EXPECT_TRUE(iframe_doc->TopLayerElements().empty());

  // |target| should be laid out normally under #host, not promoted to the
  // iframe's LayoutView as a top-layer box.
  Element* host = iframe_doc->getElementById(AtomicString("host"));
  ASSERT_NE(host, nullptr);
  ASSERT_NE(target->GetLayoutObject(), nullptr);
  EXPECT_EQ(target->GetLayoutObject()->Parent(), host->GetLayoutObject());
}

// Regression test for crbug.com/546631275: fullscreen must be disallowed in
// always-on-top popups and their subframes.
TEST_F(FullscreenTest, DisallowedInAlwaysOnTopPopupAndSubframe) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest iframe_resource("https://example.com/iframe.html", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <iframe id="iframe" allow="fullscreen"
            src="https://example.com/iframe.html"></iframe>
  )HTML");
  iframe_resource.Complete("<!doctype html><div>child</div>");
  Compositor().BeginFrame();

  Document& main_doc = GetDocument();
  auto* iframe = DynamicTo<HTMLIFrameElement>(GetElementById("iframe"));
  ASSERT_NE(iframe, nullptr);
  Document* iframe_doc = iframe->contentDocument();
  ASSERT_NE(iframe_doc, nullptr);

  EXPECT_TRUE(Fullscreen::FullscreenEnabled(main_doc));
  EXPECT_TRUE(Fullscreen::FullscreenEnabled(*iframe_doc));

  main_doc.GetPage()->SetAlwaysOnTopPopup(true);
  EXPECT_FALSE(Fullscreen::FullscreenEnabled(main_doc));
  EXPECT_FALSE(Fullscreen::FullscreenEnabled(*iframe_doc));

  main_doc.GetPage()->SetAlwaysOnTopPopup(false);
  EXPECT_TRUE(Fullscreen::FullscreenEnabled(main_doc));
  EXPECT_TRUE(Fullscreen::FullscreenEnabled(*iframe_doc));
}

}  // namespace blink
