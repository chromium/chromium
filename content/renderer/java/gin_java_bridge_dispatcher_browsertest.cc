// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/java/gin_java_bridge_dispatcher.h"

#include <memory>
#include <string>
#include <vector>

#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/common/gin_java_bridge.mojom.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_frame_observer.h"
#include "content/public/test/render_view_test.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-microtask-queue.h"

namespace content {
namespace {

class FakeGinJavaBridgeHost : public mojom::GinJavaBridgeHost {
 public:
  FakeGinJavaBridgeHost() = default;
  ~FakeGinJavaBridgeHost() override = default;

  mojo::PendingRemote<mojom::GinJavaBridgeHost> BindNewPipeAndPassRemote() {
    auto remote = receiver_.BindNewPipeAndPassRemote();
    receiver_.set_disconnect_handler(
        base::BindLambdaForTesting([this]() { disconnected_ = true; }));
    return remote;
  }

  bool disconnected() const { return disconnected_; }

  void Flush() {
    if (receiver_.is_bound()) {
      receiver_.FlushForTesting();
    }
  }

  const std::vector<int32_t>& get_object_ids() const { return get_object_ids_; }

  // mojom::GinJavaBridgeHost:
  void GetObject(int32_t object_id,
                 mojo::PendingReceiver<mojom::GinJavaBridgeRemoteObject>
                     receiver) override {
    get_object_ids_.push_back(object_id);
  }

  void ObjectWrapperDeleted(int32_t object_id) override {}

 private:
  mojo::Receiver<mojom::GinJavaBridgeHost> receiver_{this};
  bool disconnected_ = false;
  std::vector<int32_t> get_object_ids_;
};

origin_matcher::OriginMatcher CreateAllowAllMatcher() {
  origin_matcher::OriginMatcher matcher;
  CHECK(matcher.AddRuleFromString("*"));
  return matcher;
}

class GinJavaBridgeDispatcherTest : public RenderViewTest {
 public:
  void SetUp() override {
    RenderViewTest::SetUp();
    dispatcher_ =
        std::make_unique<GinJavaBridgeDispatcher>(GetMainRenderFrame());
  }

  void TearDown() override {
    dispatcher_.reset();
    RenderViewTest::TearDown();
  }

 protected:
  blink::DocumentToken CurrentDocumentToken() {
    return GetMainFrame()->GetDocument().Token();
  }

  void DispatchDidClearWindowObject() {
    v8::HandleScope handle_scope(Isolate());
    v8::MicrotasksScope microtasks(GetMainFrame()->MainWorldScriptContext(),
                                   v8::MicrotasksScope::kDoNotRunMicrotasks);
    dispatcher()->DidClearWindowObject();
  }

  void FlushCurrentSequence() {
    base::RunLoop run_loop;
    GetMainRenderFrame()
        ->GetTaskRunner(blink::TaskType::kInternalDefault)
        ->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  GinJavaBridgeDispatcher* dispatcher() { return dispatcher_.get(); }

  std::unique_ptr<GinJavaBridgeDispatcher> dispatcher_;
};

TEST_F(GinJavaBridgeDispatcherTest,
       DidCreateNewDocumentPrunesEarlierEntriesOnMatchingToken) {
  LoadHTMLWithUrlOverride("<html><body>page1</body></html>",
                          "https://example.com/page1");
  const blink::DocumentToken current_token = CurrentDocumentToken();

  FakeGinJavaBridgeHost stale_host;
  FakeGinJavaBridgeHost current_host;
  FakeGinJavaBridgeHost future_host;

  dispatcher()->SetHost(blink::DocumentToken(),
                        stale_host.BindNewPipeAndPassRemote());
  dispatcher()->SetHost(current_token, current_host.BindNewPipeAndPassRemote());
  dispatcher()->SetHost(blink::DocumentToken(),
                        future_host.BindNewPipeAndPassRemote());

  dispatcher()->DidCreateNewDocument();
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return stale_host.disconnected(); }));
  EXPECT_FALSE(current_host.disconnected());
  EXPECT_FALSE(future_host.disconnected());

  // Activating the matched entry binds `current_host` while keeping later
  // queued hosts intact.
  EXPECT_NE(nullptr, dispatcher()->GetRemoteObjectHost());
  current_host.Flush();
  FlushCurrentSequence();
  EXPECT_FALSE(current_host.disconnected());
  EXPECT_FALSE(future_host.disconnected());
}

TEST_F(GinJavaBridgeDispatcherTest,
       DidCreateNewDocumentClearsUnmatchedPendingHostsOnTokenChange) {
  const blink::DocumentToken initial_token = CurrentDocumentToken();

  FakeGinJavaBridgeHost stale_host;
  dispatcher()->SetHost(blink::DocumentToken(),
                        stale_host.BindNewPipeAndPassRemote());

  LoadHTMLWithUrlOverride("<html><body>page1</body></html>",
                          "https://example.com/page1");
  ASSERT_NE(initial_token, CurrentDocumentToken());

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return stale_host.disconnected(); }));
  EXPECT_EQ(nullptr, dispatcher()->GetRemoteObjectHost());
}

TEST_F(GinJavaBridgeDispatcherTest,
       DidCreateNewDocumentPreservesQueuedFutureHostOnSameTokenReplacement) {
  LoadHTMLWithUrlOverride("<html><body>page1</body></html>",
                          "https://example.com/page1");
  const blink::DocumentToken page1_token = CurrentDocumentToken();

  FakeGinJavaBridgeHost future_host;
  dispatcher()->SetHost(blink::DocumentToken(),
                        future_host.BindNewPipeAndPassRemote());

  // A renderer-local same-token document replacement does not change the
  // DocumentToken, so already-queued future commit hosts must be preserved.
  dispatcher()->DidCreateNewDocument();
  FlushCurrentSequence();
  EXPECT_FALSE(future_host.disconnected());

  // Once a genuinely new DocumentToken commits without matching `future_host`,
  // the unmatched entry is dropped.
  LoadHTMLWithUrlOverride("<html><body>page2</body></html>",
                          "https://example.com/page2");
  ASSERT_NE(page1_token, CurrentDocumentToken());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return future_host.disconnected(); }));
}

TEST_F(GinJavaBridgeDispatcherTest,
       WillReleaseScriptContextPreservesHostAcrossSameTokenReplacement) {
  LoadHTMLWithUrlOverride("<html><body>page1</body></html>",
                          "https://example.com/page1");
  const blink::DocumentToken page1_token = CurrentDocumentToken();
  // Ensure the initial main-world script context is already created before
  // calling SetHost(), so creating it inside DispatchDidClearWindowObject()
  // does not trigger an extra DidClearWindowObject() notification.
  {
    v8::HandleScope handle_scope(Isolate());
    ASSERT_FALSE(GetMainFrame()->MainWorldScriptContext().IsEmpty());
  }

  FakeGinJavaBridgeHost host;
  dispatcher()->AddNamedObject("testObj", /*object_id=*/1,
                               CreateAllowAllMatcher());
  dispatcher()->SetHost(page1_token, host.BindNewPipeAndPassRemote());
  DispatchDidClearWindowObject();

  int result = 0;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"typeof window.testObj === 'object' ? 1 : 0", &result));
  EXPECT_EQ(1, result);
  host.Flush();
  EXPECT_THAT(host.get_object_ids(), testing::ElementsAre(1));

  // Simulate a same-DocumentToken replacement (e.g. javascript: URL returning a
  // string or XSLT) releasing the main-world script context and recreating the
  // document and window without a new SetHost().
  {
    v8::HandleScope handle_scope(Isolate());
    dispatcher()->WillReleaseScriptContext(
        GetMainFrame()->MainWorldScriptContext(), ISOLATED_WORLD_ID_GLOBAL);
  }
  FlushCurrentSequence();
  EXPECT_FALSE(host.disconnected());

  dispatcher()->DidCreateNewDocument();
  DispatchDidClearWindowObject();

  EXPECT_NE(nullptr, dispatcher()->GetRemoteObjectHost());
  host.Flush();
  EXPECT_FALSE(host.disconnected());
  EXPECT_THAT(host.get_object_ids(), testing::ElementsAre(1, 1));

  // Navigating to a genuinely new document without a new host drops the stashed
  // host and does not inject unbound wrappers.
  LoadHTMLWithUrlOverride("<html><body>page2</body></html>",
                          "https://example.com/page2");
  ASSERT_NE(page1_token, CurrentDocumentToken());
  EXPECT_TRUE(base::test::RunUntil([&]() { return host.disconnected(); }));
  EXPECT_EQ(nullptr, dispatcher()->GetRemoteObjectHost());
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"typeof window.testObj === 'undefined' ? 1 : 0", &result));
  EXPECT_EQ(1, result);
}

TEST_F(GinJavaBridgeDispatcherTest,
       DidClearWindowObjectAndGetObjectRequireBoundHost) {
  LoadHTMLWithUrlOverride("<html><body>page1</body></html>",
                          "https://example.com/page1");
  const blink::DocumentToken page1_token = CurrentDocumentToken();

  dispatcher()->AddNamedObject("testObj", /*object_id=*/1,
                               CreateAllowAllMatcher());
  DispatchDidClearWindowObject();

  EXPECT_EQ(nullptr, dispatcher()->GetRemoteObjectHost());
  int result = 0;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"typeof window.testObj === 'undefined' ? 1 : 0", &result));
  EXPECT_EQ(1, result);
  EXPECT_EQ(nullptr, dispatcher()->GetObject(/*object_id=*/42));

  // Once a host for the current document arrives, named and anonymous wrappers
  // are injected normally.
  FakeGinJavaBridgeHost host;
  dispatcher()->SetHost(page1_token, host.BindNewPipeAndPassRemote());
  DispatchDidClearWindowObject();

  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"typeof window.testObj === 'object' ? 1 : 0", &result));
  EXPECT_EQ(1, result);
  EXPECT_NE(nullptr, dispatcher()->GetObject(/*object_id=*/42));
}

TEST_F(GinJavaBridgeDispatcherTest, OnDestructDropsActiveAndPendingHosts) {
  LoadHTMLWithUrlOverride("<html><body>page1</body></html>",
                          "https://example.com/page1");

  FakeGinJavaBridgeHost active_host;
  FakeGinJavaBridgeHost pending_host;
  dispatcher()->SetHost(CurrentDocumentToken(),
                        active_host.BindNewPipeAndPassRemote());
  ASSERT_NE(nullptr, dispatcher()->GetRemoteObjectHost());
  dispatcher()->SetHost(blink::DocumentToken(),
                        pending_host.BindNewPipeAndPassRemote());

  EXPECT_FALSE(active_host.disconnected());
  EXPECT_FALSE(pending_host.disconnected());

  static_cast<RenderFrameObserver*>(dispatcher())->OnDestruct();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return active_host.disconnected() && pending_host.disconnected();
  }));
  EXPECT_EQ(nullptr, dispatcher()->GetRemoteObjectHost());
}

}  // namespace
}  // namespace content
