// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_object_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/testing/fake_local_frame_host.h"
#include "third_party/blink/renderer/core/testing/sim/sim_compositor.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class HTMLFrameOwnerTest : public SimTest,
                           public testing::WithParamInterface<const char*> {
 protected:
  ShadowRoot& LoadHostWithUserAgentShadowRoot(
      const char* html = "<!doctype html><div id='host'></div>") {
    SimRequest main("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main.Complete(html);
    return GetElementById("host")->EnsureUserAgentShadowRoot();
  }

  Element* CreateFrameOwner() {
    std::string_view tag_name(GetParam());
    if (tag_name == "iframe") {
      return GetDocument().CreateRawElement(html_names::kIFrameTag);
    }
    if (tag_name == "embed") {
      return GetDocument().CreateRawElement(html_names::kEmbedTag);
    }
    return GetDocument().CreateRawElement(html_names::kObjectTag);
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         HTMLFrameOwnerTest,
                         testing::Values("iframe", "object", "embed"));

// Verify that re-inserting a frame-owner element that still has a live
// ContentFrame() (e.g. from an aborted state-preserving atomic move)
// triggers a SECURITY_CHECK. This prevents "zombie" frames that are
// disconnected from their owner element but still present in the frame tree.
TEST_P(HTMLFrameOwnerTest, InsertWithContentFrameCrashes) {
  SimRequest main("https://example.com/", "text/html");
  SimRequest child("https://example.com/child.html", "text/html");
  LoadURL("https://example.com/");

  if (std::string_view(GetParam()) == "iframe") {
    main.Complete(R"HTML(
      <!doctype html>
      <div id="container">
        <iframe id="el" src="child.html"></iframe>
      </div>
    )HTML");
  } else if (std::string_view(GetParam()) == "embed") {
    main.Complete(R"HTML(
      <!doctype html>
      <div id="container">
        <embed id="el" type="text/html" src="child.html">
      </div>
    )HTML");
  } else {
    main.Complete(R"HTML(
      <!doctype html>
      <div id="container">
        <object id="el" type="text/html" data="child.html"></object>
      </div>
    )HTML");
  }
  child.Complete("<!doctype html>child");
  test::RunPendingTasks();

  auto* container = GetElementById("container");
  auto* el = To<HTMLFrameOwnerElement>(GetElementById("el"));

  ASSERT_TRUE(el && el->ContentFrame());

  // Set up the invalid state:
  GetDocument().SetStatePreservingAtomicMove(
      *el, Document::AtomicMoveType::kSameTree);
  container->removeChild(el);
  GetDocument().ClearStatePreservingAtomicMove();

  // Verify explosions:
  ASSERT_FALSE(el->isConnected());
  ASSERT_TRUE(el->ContentFrame());
  EXPECT_DEATH_IF_SUPPORTED(container->appendChild(el), "");

  // Cleanup el to avoid shutdown checks.
  if (el->ContentFrame()) {
    if (el->parentNode()) {
      el->remove();
    }
    el->IncrementConnectedSubframeCount();
    el->ContentFrame()->Detach(FrameDetachType::kRemove);
  }
}

TEST_P(HTMLFrameOwnerTest, InsertIntoAuthorShadowRootAllowed) {
  SimRequest main("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main.Complete("<!doctype html><div id='host'></div>");

  ShadowRoot& author_shadow =
      GetElementById("host")->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  Element* frame_owner = CreateFrameOwner();

  author_shadow.AppendChild(frame_owner);
  EXPECT_EQ(frame_owner->ContainingShadowRoot(), &author_shadow);
}

TEST_P(HTMLFrameOwnerTest, InsertIntoUserAgentShadowRootAllowedWithScope) {
  ShadowRoot& ua_shadow = LoadHostWithUserAgentShadowRoot(
      "<!doctype html><div id='host'></div><div id='dest'></div>");
  Element* host = GetElementById("host");
  Element* frame_owner = CreateFrameOwner();

  {
    HTMLFrameOwnerElement::AllowInUserAgentShadowTreeScope allow(GetDocument());
    ua_shadow.AppendChild(frame_owner);
  }
  EXPECT_EQ(frame_owner->ContainingShadowRoot(), &ua_shadow);

  // Moving the host within light DOM does not re-trigger the CHECK.
  Element* dest = GetElementById("dest");
  dest->AppendChild(host);
  EXPECT_EQ(host->parentNode(), dest);
  EXPECT_EQ(frame_owner->ContainingShadowRoot(), &ua_shadow);
}

TEST_P(HTMLFrameOwnerTest, InsertIntoUserAgentShadowRootAllowedWhenDisabled) {
  ScopedForbidFrameOwnerInUserAgentShadowTreeForTest disabled(false);

  ShadowRoot& ua_shadow = LoadHostWithUserAgentShadowRoot();
  Element* frame_owner = CreateFrameOwner();

  ua_shadow.AppendChild(frame_owner);
  EXPECT_EQ(frame_owner->ContainingShadowRoot(), &ua_shadow);
}

TEST_P(HTMLFrameOwnerTest, InsertIntoUserAgentShadowRootCrashes) {
  ShadowRoot& ua_shadow = LoadHostWithUserAgentShadowRoot();
  Element* frame_owner = CreateFrameOwner();

  EXPECT_DEATH_IF_SUPPORTED(ua_shadow.AppendChild(frame_owner), "");
}

TEST_P(HTMLFrameOwnerTest,
       InsertIntoUserAgentShadowRootCrashesWhenScopeIsForOtherDocument) {
  ShadowRoot& ua_shadow = LoadHostWithUserAgentShadowRoot();
  Element* frame_owner = CreateFrameOwner();
  Document* other_document =
      Document::CreateForTest(*GetDocument().GetExecutionContext());

  HTMLFrameOwnerElement::AllowInUserAgentShadowTreeScope allow(*other_document);
  EXPECT_DEATH_IF_SUPPORTED(ua_shadow.AppendChild(frame_owner), "");
}

TEST_P(HTMLFrameOwnerTest, InsertOrphanSubtreeIntoUserAgentShadowRootCrashes) {
  ShadowRoot& ua_shadow = LoadHostWithUserAgentShadowRoot();
  Element* wrapper = GetDocument().CreateRawElement(html_names::kDivTag);
  wrapper->AppendChild(CreateFrameOwner());

  EXPECT_DEATH_IF_SUPPORTED(ua_shadow.AppendChild(wrapper), "");
}

TEST_P(HTMLFrameOwnerTest,
       InsertNestedAuthorShadowSubtreeIntoUserAgentShadowRootCrashes) {
  ShadowRoot& ua_shadow = LoadHostWithUserAgentShadowRoot();

  // Case 1: Orphan host with an author shadow root containing a frame owner
  // inserted into a UA shadow tree.
  Element* inner_host = GetDocument().CreateRawElement(html_names::kDivTag);
  ShadowRoot& author_shadow =
      inner_host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  author_shadow.AppendChild(CreateFrameOwner());
  EXPECT_DEATH_IF_SUPPORTED(ua_shadow.AppendChild(inner_host), "");

  // Case 2: Author shadow root already inside a UA shadow tree receives a
  // frame owner afterwards.
  Element* inner_host2 = GetDocument().CreateRawElement(html_names::kDivTag);
  ShadowRoot& author_shadow2 =
      inner_host2->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  ua_shadow.AppendChild(inner_host2);
  EXPECT_DEATH_IF_SUPPORTED(author_shadow2.AppendChild(CreateFrameOwner()), "");
}

TEST_P(HTMLFrameOwnerTest, AllowScopeStillCrashesOnNestedShadowInsertions) {
  ShadowRoot& ua_shadow = LoadHostWithUserAgentShadowRoot();

  // Case 1: Nested author shadow root inside a UA shadow tree.
  Element* author_host = GetDocument().CreateRawElement(html_names::kDivTag);
  ShadowRoot& nested_author_shadow =
      author_host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  ua_shadow.AppendChild(author_host);
  {
    HTMLFrameOwnerElement::AllowInUserAgentShadowTreeScope allow(GetDocument());
    EXPECT_DEATH_IF_SUPPORTED(
        nested_author_shadow.AppendChild(CreateFrameOwner()), "");
  }

  // Case 2: Orphan host with an author shadow root containing a frame owner
  // inserted into a UA shadow tree while the scope is active.
  Element* orphan_author_host =
      GetDocument().CreateRawElement(html_names::kDivTag);
  ShadowRoot& orphan_author_shadow =
      orphan_author_host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  orphan_author_shadow.AppendChild(CreateFrameOwner());
  {
    HTMLFrameOwnerElement::AllowInUserAgentShadowTreeScope allow(GetDocument());
    EXPECT_DEATH_IF_SUPPORTED(ua_shadow.AppendChild(orphan_author_host), "");
  }

  // Case 3: UA shadow root nested inside another UA shadow tree.
  Element* inner_ua_host = GetDocument().CreateRawElement(html_names::kDivTag);
  ShadowRoot& nested_ua_shadow = inner_ua_host->EnsureUserAgentShadowRoot();
  ua_shadow.AppendChild(inner_ua_host);
  {
    HTMLFrameOwnerElement::AllowInUserAgentShadowTreeScope allow(GetDocument());
    EXPECT_DEATH_IF_SUPPORTED(nested_ua_shadow.AppendChild(CreateFrameOwner()),
                              "");
  }
}

TEST_P(HTMLFrameOwnerTest, MoveBeforeIntoUserAgentShadowRootCrashes) {
  SimRequest main("https://example.com/", "text/html");
  SimRequest child("https://example.com/child.html", "text/html");
  LoadURL("https://example.com/");
  if (std::string_view(GetParam()) == "iframe") {
    main.Complete(R"HTML(
      <!doctype html>
      <div id="host"></div>
      <iframe id="el" src="child.html"></iframe>
    )HTML");
  } else if (std::string_view(GetParam()) == "embed") {
    main.Complete(R"HTML(
      <!doctype html>
      <div id="host"></div>
      <embed id="el" type="text/html" src="child.html">
    )HTML");
  } else {
    main.Complete(R"HTML(
      <!doctype html>
      <div id="host"></div>
      <object id="el" type="text/html" data="child.html"></object>
    )HTML");
  }
  child.Complete("<!doctype html>child");
  test::RunPendingTasks();

  ShadowRoot& ua_shadow = GetElementById("host")->EnsureUserAgentShadowRoot();
  Element* el = GetElementById("el");
  ASSERT_TRUE(el);

  DummyExceptionStateForTesting exception_state;
  EXPECT_DEATH_IF_SUPPORTED(ua_shadow.moveBefore(el, nullptr, exception_state),
                            "");
}

namespace {

class FrameOwnerPropertiesLocalFrameHost : public FakeLocalFrameHost {
 public:
  void DidChangeFrameOwnerProperties(
      const blink::FrameToken& child_frame_token,
      mojom::blink::FrameOwnerPropertiesPtr properties) override {
    display_none_updates_.push_back(properties->is_display_none);
  }

  const Vector<bool>& DisplayNoneUpdates() const {
    return display_none_updates_;
  }
  void ClearUpdates() { display_none_updates_.clear(); }

 private:
  Vector<bool> display_none_updates_;
};

class FrameOwnerPropertiesWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  explicit FrameOwnerPropertiesWebFrameClient(
      FrameOwnerPropertiesLocalFrameHost* host)
      : host_(host) {}

  void BindToFrame(WebNavigationControl* frame) override {
    TestWebFrameClient::BindToFrame(frame);
    host_->Init(GetRemoteNavigationAssociatedInterfaces());
  }

 private:
  raw_ptr<FrameOwnerPropertiesLocalFrameHost> host_;
};

class HTMLFrameOwnerMoveBeforeTest : public SimTest {
 protected:
  std::unique_ptr<frame_test_helpers::TestWebFrameClient>
  CreateWebFrameClientForMainFrame() override {
    return std::make_unique<FrameOwnerPropertiesWebFrameClient>(&frame_host_);
  }

  void LoadMainDocument(const String& main_html) {
    SimRequest main("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main.Complete(main_html);
    Compositor().BeginFrame();
    test::RunPendingTasks();
    if (Compositor().NeedsBeginFrame()) {
      Compositor().BeginFrame();
    }
  }

  void FlushAndResetHost() {
    MainFrame().GetFrame()->FlushLocalFrameHostForTesting();
    frame_host_.ClearUpdates();
  }

  const Vector<bool>& FlushAndGetDisplayNoneUpdates() {
    MainFrame().GetFrame()->FlushLocalFrameHostForTesting();
    return frame_host_.DisplayNoneUpdates();
  }

 private:
  FrameOwnerPropertiesLocalFrameHost frame_host_;
};

}  // namespace

TEST_F(HTMLFrameOwnerMoveBeforeTest,
       MoveBeforeVisibleDoesNotSendTransientDisplayNone) {
  LoadMainDocument(R"HTML(
    <!doctype html>
    <div id="src"><iframe id="f" src="about:blank"></iframe></div>
    <div id="dst"></div>
    <div id="hidden" style="display: none"></div>
    <div id="locked" style="content-visibility: hidden"></div>
  )HTML");

  auto* dst = GetElementById("dst");
  auto* hidden = GetElementById("hidden");
  auto* locked = GetElementById("locked");
  auto* iframe = To<HTMLIFrameElement>(GetElementById("f"));
  ASSERT_TRUE(iframe && iframe->ContentFrame());
  ASSERT_FALSE(iframe->IsDisplayNone());

  // 1. Moving to a visible destination must not send a transient
  // is_display_none=true IPC before the next frame rebuilds the layout tree.
  FlushAndResetHost();
  dst->moveBefore(iframe, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(FlushAndGetDisplayNoneUpdates().Contains(true));

  Compositor().BeginFrame();
  EXPECT_FALSE(FlushAndGetDisplayNoneUpdates().Contains(true));
  EXPECT_FALSE(iframe->IsDisplayNone());

  // 2. Moving into a display:none container must send is_display_none=true.
  FlushAndResetHost();
  hidden->moveBefore(iframe, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(FlushAndGetDisplayNoneUpdates().Contains(true));
  EXPECT_TRUE(iframe->IsDisplayNone());

  // Move back to visible and verify is_display_none=false is sent.
  FlushAndResetHost();
  dst->moveBefore(iframe, nullptr, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  EXPECT_TRUE(FlushAndGetDisplayNoneUpdates().Contains(false));
  EXPECT_FALSE(iframe->IsDisplayNone());

  // 3. Moving to a visible container and setting display:none in the same turn
  // must send is_display_none=true once style/layout updates.
  FlushAndResetHost();
  dst->moveBefore(iframe, nullptr, ASSERT_NO_EXCEPTION);
  iframe->setAttribute(html_names::kStyleAttr, AtomicString("display: none"));
  Compositor().BeginFrame();
  EXPECT_TRUE(FlushAndGetDisplayNoneUpdates().Contains(true));
  EXPECT_TRUE(iframe->IsDisplayNone());

  // Restore visible.
  iframe->removeAttribute(html_names::kStyleAttr);
  Compositor().BeginFrame();
  ASSERT_FALSE(iframe->IsDisplayNone());

  // 4. Moving into a content-visibility:hidden container must send
  // is_display_none=true once style/layout skips the locked subtree.
  FlushAndResetHost();
  locked->moveBefore(iframe, nullptr, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  EXPECT_TRUE(FlushAndGetDisplayNoneUpdates().Contains(true));
  EXPECT_TRUE(iframe->IsDisplayNone());
}

TEST_F(HTMLFrameOwnerMoveBeforeTest,
       MoveBeforeWithEagerDetachKillSwitchDisabled) {
  ScopedMoveBeforeEagerDetachLayoutTreeForTest disable_eager_detach(false);

  LoadMainDocument(R"HTML(
    <!doctype html>
    <div id="src"><iframe id="f" src="about:blank"></iframe></div>
    <div id="dst"></div>
  )HTML");

  auto* dst = GetElementById("dst");
  auto* iframe = To<HTMLIFrameElement>(GetElementById("f"));
  ASSERT_TRUE(iframe && iframe->ContentFrame());
  ASSERT_TRUE(iframe->GetLayoutObject());

  // With the kill switch disabled, `moveBefore()` defers detaching the
  // `LayoutObject` until the next lifecycle update.
  FlushAndResetHost();
  dst->moveBefore(iframe, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(iframe->GetLayoutObject());
  EXPECT_FALSE(FlushAndGetDisplayNoneUpdates().Contains(true));

  Compositor().BeginFrame();
  EXPECT_TRUE(iframe->GetLayoutObject());
  EXPECT_FALSE(iframe->IsDisplayNone());
}

TEST_F(HTMLFrameOwnerMoveBeforeTest,
       MoveBeforeObjectDisposeViewFlushesDeferredDisplayNone) {
  LoadMainDocument(R"HTML(
    <!doctype html>
    <div id="src">
      <object id="obj" type="text/html" data="data:text/html,child"></object>
    </div>
    <div id="dst"></div>
  )HTML");

  auto* dst = GetElementById("dst");
  auto* obj = To<HTMLObjectElement>(GetElementById("obj"));
  ASSERT_TRUE(obj && obj->ContentFrame());
  ASSERT_FALSE(obj->IsDisplayNone());

  // Move `<object>` and change its `type` attribute to an image type in the
  // same turn so `dispose_view_` is set before `AttachLayoutTree()` runs and
  // the frame reuse branch is skipped. The deferred `is_display_none=true`
  // notification must still flush cleanly at the end of `AttachLayoutTree()`.
  FlushAndResetHost();
  dst->moveBefore(obj, nullptr, ASSERT_NO_EXCEPTION);
  obj->setAttribute(html_names::kTypeAttr, AtomicString("image/gif"));
  obj->setAttribute(
      html_names::kDataAttr,
      AtomicString("data:image/gif;base64,"
                   "R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7"));
  Compositor().BeginFrame();
  EXPECT_TRUE(FlushAndGetDisplayNoneUpdates().Contains(true));
  EXPECT_TRUE(obj->IsDisplayNone());
}

}  // namespace blink
