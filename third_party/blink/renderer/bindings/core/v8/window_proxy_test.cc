// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/window_proxy.h"

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "build/build_config.h"
#include "third_party/blink/public/web/web_navigation_params.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/frame/web_remote_frame_impl.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/runtime_feature_state/runtime_feature_state_override_context.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-external.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-object.h"

namespace blink {

namespace {

class DidClearWindowObjectCounter
    : public frame_test_helpers::TestWebFrameClient {
 public:
  explicit DidClearWindowObjectCounter(int& counter) : counter_(counter) {}

  void DidClearWindowObject() override { ++*counter_; }

 private:
  raw_ref<int> counter_;
};

class WindowProxyTest : public SimTest {
 public:
  std::unique_ptr<frame_test_helpers::TestWebFrameClient>
  CreateWebFrameClientForMainFrame() override {
    return std::make_unique<DidClearWindowObjectCounter>(
        did_clear_window_object_count_);
  }

  int DidClearWindowObjectCount() const {
    return did_clear_window_object_count_;
  }

 protected:
  void LoadPageWithIframe() {
    SimRequest main_resource("https://example.com/index.html", "text/html");
    LoadURL("https://example.com/index.html");
    main_resource.Complete(
        "<!DOCTYPE html><html><body><iframe></iframe></body></html>");
    ASSERT_TRUE(MainFrame().FirstChild());
  }

  v8::Local<v8::Context> ChildContext(DOMWrapperWorld& world) {
    auto* child = To<WebLocalFrameImpl>(MainFrame().FirstChild());
    CHECK(child);
    return ToV8Context(child->GetFrame(), world);
  }

  void InstallCallback(v8::Local<v8::Context> context,
                       const char* name,
                       v8::FunctionCallback callback) {
    v8::Isolate* isolate = Window().GetIsolate();
    v8::Context::Scope context_scope(context);
    v8::MicrotasksScope microtasks_scope(
        isolate, context->GetMicrotaskQueue(),
        v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::Local<v8::Function> fn =
        v8::Function::New(context, callback,
                          v8::External::New(isolate, this,
                                            v8::kExternalPointerTypeTagDefault))
            .ToLocalChecked();
    ASSERT_TRUE(context->Global()
                    ->Set(context, V8AtomicString(isolate, name), fn)
                    .FromMaybe(false));
  }

  void ExpectCreationContext(v8::Local<v8::Context> expected,
                             v8::Local<v8::Value> value) {
    ASSERT_FALSE(value.IsEmpty());
    ASSERT_TRUE(value->IsObject());
    EXPECT_EQ(expected, value.As<v8::Object>()->GetCreationContextChecked(
                            Window().GetIsolate()));
  }

  static void NavigateChildCrossOriginCallback(
      const v8::FunctionCallbackInfo<v8::Value>& info) {
    auto* self =
        static_cast<WindowProxyTest*>(info.Data().As<v8::External>()->Value(
            v8::kExternalPointerTypeTagDefault));
    auto* child = To<WebLocalFrameImpl>(self->MainFrame().FirstChild());
    ASSERT_TRUE(child);
    auto params = WebNavigationParams::CreateWithHTMLStringForTesting(
        base::span_from_cstring("<!DOCTYPE html><p>other origin</p>"),
        KURL("https://other.example.com/page.html"));
    {
      v8::HandleScope scope(info.GetIsolate());
      child->CommitNavigation(std::move(params), nullptr);
    }
    info.GetIsolate()->LowMemoryNotification();
  }

  static void SwapChildToRemoteCallback(
      const v8::FunctionCallbackInfo<v8::Value>& info) {
    auto* self =
        static_cast<WindowProxyTest*>(info.Data().As<v8::External>()->Value(
            v8::kExternalPointerTypeTagDefault));
    WebFrame* child = self->MainFrame().FirstChild();
    ASSERT_TRUE(child);
    frame_test_helpers::SwapRemoteFrame(child,
                                        frame_test_helpers::CreateRemote());
    info.GetIsolate()->LowMemoryNotification();
  }

 private:
  int did_clear_window_object_count_ = 0;
};

// A document without any script should not trigger WindowProxy initialization.
TEST_F(WindowProxyTest, NotInitializedIfNoScript) {
  SimRequest main_resource("https://example.com/index.html", "text/html");
  LoadURL("https://example.com/index.html");
  main_resource.Complete(
      R"HTML(<!DOCTYPE html><html><body></body></html>)HTML");

  EXPECT_EQ(1, DidClearWindowObjectCount());

  LocalFrame* const frame = GetDocument().GetFrame();
  v8::Isolate* const isolate = ToIsolate(frame);
  // Technically not needed for this test, but if something is broken, it fails
  // more gracefully with a HandleScope.
  v8::HandleScope scope(Window().GetIsolate());
  v8::Local<v8::Context> context =
      ToV8ContextMaybeEmpty(frame, DOMWrapperWorld::MainWorld(isolate));
  EXPECT_TRUE(context.IsEmpty());
}

// A named item does not trigger WindowProxy initialization, since that can run
// script in the middle of a DOM mutation. The named item is exposed once the
// WindowProxy is initialized.
TEST_F(WindowProxyTest, NamedItem) {
  SimRequest main_resource("https://example.com/index.html", "text/html");
  LoadURL("https://example.com/index.html");
  main_resource.Complete(
      R"HTML(<!DOCTYPE html><html><body><iframe name="x"></iframe></body></html>)HTML");

  EXPECT_EQ(1, DidClearWindowObjectCount());

  LocalFrame* const frame = GetDocument().GetFrame();
  v8::Isolate* const isolate = ToIsolate(frame);
  v8::HandleScope scope(Window().GetIsolate());
  v8::Local<v8::Context> context =
      ToV8ContextMaybeEmpty(frame, DOMWrapperWorld::MainWorld(isolate));
  EXPECT_TRUE(context.IsEmpty());

  v8::Local<v8::Value> result = MainFrame().ExecuteScriptAndReturnValue(
      WebScriptSource("document.x === window[0]"));
  ASSERT_FALSE(result.IsEmpty());
  EXPECT_TRUE(result->IsTrue());
}

// Tests that a WindowProxy is reinitialized after a navigation, even if the new
// Document does not use any scripting.
TEST_F(WindowProxyTest, ReinitializedAfterNavigation) {
  // TODO(dcheng): It's nicer to use TestingPlatformSupportWithMockScheduler,
  // but that leads to random DCHECKs in loading code.

  SimRequest main_resource("https://example.com/index.html", "text/html");
  LoadURL("https://example.com/index.html");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <html><head><script>
    var childWindow;
    function runTest() {
      childWindow = window[0];
      document.querySelector('iframe').onload = runTest2;
      childWindow.location = 'data:text/plain,Initial.';
    }
    function runTest2() {
      try {
        childWindow.location = 'data:text/plain,Final.';
        console.log('PASSED');
      } catch (e) {
        console.log('FAILED');
      }
      document.querySelector('iframe').onload = null;
    }
    </script></head><body onload='runTest()'>
    <iframe></iframe></body></html>
  )HTML");

  // Wait for the first data: URL to load
  test::RunPendingTasks();

  // Wait for the second data: URL to load.
  test::RunPendingTasks();

  ASSERT_GT(ConsoleMessages().size(), 0U);
  EXPECT_EQ("PASSED", ConsoleMessages()[0]);
}

TEST_F(WindowProxyTest, IsolatedWorldReinitializedAfterNavigation) {
  SimRequest main_resource("https://example.com/index.html", "text/html");
  LoadURL("https://example.com/index.html");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <html><body><iframe></iframe></body></html>
  )HTML");

  ASSERT_TRUE(MainFrame().FirstChild());

  v8::HandleScope scope(Window().GetIsolate());

  const int32_t kIsolatedWorldId = 42;

  // Save a reference to the top `window` in the isolated world.
  v8::Local<v8::Value> window_top =
      MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
          kIsolatedWorldId, WebScriptSource("window"),
          BackForwardCacheAware::kAllow);
  ASSERT_TRUE(window_top->IsObject());

  // Save a reference to the child frame's window proxy in the isolated world.
  v8::Local<v8::Value> saved_child_window =
      MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
          kIsolatedWorldId, WebScriptSource("saved = window[0]"),
          BackForwardCacheAware::kAllow);
  ASSERT_TRUE(saved_child_window->IsObject());

  frame_test_helpers::LoadFrame(MainFrame().FirstChild()->ToWebLocalFrame(),
                                "data:text/html,<body><p>Hello</p></body>");
  ASSERT_TRUE(MainFrame().FirstChild());

  // Test if the window proxy of the navigated frame was reinitialized. The
  // `top` attribute of the saved child frame's window proxy reference should
  // refer to the same object as the top-level window proxy reference that was
  // cached earlier.
  v8::Local<v8::Value> top_via_saved =
      MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
          kIsolatedWorldId, WebScriptSource("saved.top"),
          BackForwardCacheAware::kAllow);
  EXPECT_TRUE(top_via_saved->IsObject());
  EXPECT_TRUE(window_top->StrictEquals(top_via_saved));
}

TEST_F(WindowProxyTest,
       CrossOriginNavigationDuringArgumentConversionPreservesRealm) {
  LoadPageWithIframe();
  v8::Isolate* const isolate = Window().GetIsolate();
  v8::HandleScope scope(isolate);
  v8::Local<v8::Context> initial_context =
      ChildContext(DOMWrapperWorld::MainWorld(isolate));
  InstallCallback(MainFrame().MainWorldScriptContext(), "navigateCrossOrigin",
                  NavigateChildCrossOriginCallback);

  v8::Local<v8::Value> style =
      MainFrame().ExecuteScriptAndReturnValue(WebScriptSource(R"JS(
        getComputedStyle.call(window[0], document.body, {
          toString() { navigateCrossOrigin(); return ''; }
        })
      )JS"));
  EXPECT_NE(initial_context, ChildContext(DOMWrapperWorld::MainWorld(isolate)));
  ExpectCreationContext(initial_context, style);
}

TEST_F(WindowProxyTest,
       UnrootedReceiverContextSurvivesGCDuringArgumentConversion) {
  LoadPageWithIframe();
  v8::Isolate* const isolate = Window().GetIsolate();
  v8::HandleScope scope(isolate);
  constexpr int32_t kIsolatedWorldId = 42;
  Persistent<DOMWrapperWorld> isolated_world =
      DOMWrapperWorld::EnsureIsolatedWorld(isolate, kIsolatedWorldId);
  v8::Local<v8::Context> main_iso_context =
      ToV8Context(MainFrame().GetFrame(), *isolated_world);
  InstallCallback(main_iso_context, "navigateCrossOrigin",
                  NavigateChildCrossOriginCallback);

  // Run in an isolated world without holding any handle to the child's
  // pre-navigation context (including via window[0].scrollTo). In the main
  // world, LocalDOMWindow's eagerly created Document wrapper transitively
  // retains the pre-navigation context via blink_receiver on the stack; in an
  // isolated world, ScriptState only references it weakly after navigation, so
  // it survives GC only if the scrollTo binding roots it.
  v8::Local<v8::Value> promise =
      MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
          kIsolatedWorldId, WebScriptSource(R"JS(
            scrollTo.call(window[0], {
              get top() { navigateCrossOrigin(); return 0; }
            })
          )JS"),
          BackForwardCacheAware::kAllow);
  ASSERT_FALSE(promise.IsEmpty());
  ASSERT_TRUE(promise->IsPromise());
  EXPECT_EQ(KURL("https://other.example.com/page.html"),
            To<WebLocalFrameImpl>(MainFrame().FirstChild())
                ->GetFrame()
                ->GetDocument()
                ->Url());
  v8::Local<v8::Context> promise_context =
      promise.As<v8::Object>()->GetCreationContextChecked(isolate);
  EXPECT_NE(promise_context, main_iso_context);
  EXPECT_NE(promise_context, ChildContext(*isolated_world));
}

TEST_F(WindowProxyTest, RemoteSwapDuringArgumentConversionPreservesRealm) {
  LoadPageWithIframe();
  v8::Isolate* const isolate = Window().GetIsolate();
  v8::HandleScope scope(isolate);
  v8::Local<v8::Context> initial_context =
      ChildContext(DOMWrapperWorld::MainWorld(isolate));
  InstallCallback(MainFrame().MainWorldScriptContext(), "swapToRemote",
                  SwapChildToRemoteCallback);

  v8::Local<v8::Value> style =
      MainFrame().ExecuteScriptAndReturnValue(WebScriptSource(R"JS(
        getComputedStyle.call(window[0], document.body, {
          toString() { swapToRemote(); return ''; }
        })
      )JS"));
  EXPECT_TRUE(MainFrame().FirstChild()->IsWebRemoteFrame());
  ExpectCreationContext(initial_context, style);
}

TEST_F(WindowProxyTest,
       IsolatedWorldNavigationDuringArgumentConversionPreservesRealm) {
  LoadPageWithIframe();
  v8::Isolate* const isolate = Window().GetIsolate();
  v8::HandleScope scope(isolate);
  constexpr int32_t kIsolatedWorldId = 42;
  Persistent<DOMWrapperWorld> isolated_world =
      DOMWrapperWorld::EnsureIsolatedWorld(isolate, kIsolatedWorldId);

  v8::Local<v8::Context> initial_iso_context = ChildContext(*isolated_world);
  EXPECT_NE(initial_iso_context,
            ChildContext(DOMWrapperWorld::MainWorld(isolate)));
  InstallCallback(ToV8Context(MainFrame().GetFrame(), *isolated_world),
                  "navigateCrossOrigin", NavigateChildCrossOriginCallback);

  v8::Local<v8::Value> style =
      MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
          kIsolatedWorldId, WebScriptSource(R"JS(
            getComputedStyle.call(window[0], document.body, {
              toString() { navigateCrossOrigin(); return ''; }
            })
          )JS"),
          BackForwardCacheAware::kAllow);
  EXPECT_NE(initial_iso_context, ChildContext(*isolated_world));
  ExpectCreationContext(initial_iso_context, style);
}

// Main-world receiver brand-check coverage lives in
// external/wpt/direct-sockets/window-open-brand-check.https.html; keep this
// unit test for isolated worlds, which are not accessible from WPT.
TEST_F(WindowProxyTest,
       IsolatedWorldInheritedRuntimeFeaturesPreserveReceiverSignature) {
  SimRequest main_resource("https://example.com/index.html", "text/html");
  LoadURL("https://example.com/index.html");
  main_resource.Complete("<!DOCTYPE html><html><body></body></html>");

  RuntimeFeatureStateOverrideContext* override_context =
      Window().GetRuntimeFeatureStateOverrideContext();
  ASSERT_NE(nullptr, override_context);
  override_context->SetDirectSocketsForceEnabled();

  v8::Isolate* isolate = Window().GetIsolate();
  v8::HandleScope scope(isolate);

  const int32_t kIsolatedWorldId = 42;
  v8::Local<v8::Value> isolated_world_result =
      MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
          kIsolatedWorldId,
          WebScriptSource(
              R"JS(
        (() => {
          const child = window.open('');
          if (!child) {
            return 'failed to open child window in isolated world';
          }
          try {
              )JS"
#if !BUILDFLAG(IS_ANDROID)
              // DirectSockets WebIDL interfaces are excluded on Android builds.
              R"JS(
            if (typeof child.TCPSocket !== 'function') {
              return 'missing inherited TCPSocket in isolated world';
            }
              )JS"
#endif
              R"JS(
            const cookieStoreGetter =
                Object.getOwnPropertyDescriptor(child, 'cookieStore')?.get;
            const onDeviceMotionDesc =
                Object.getOwnPropertyDescriptor(child, 'ondevicemotion');
            const fetchLaterFn = child.fetchLater;
            if (typeof cookieStoreGetter !== 'function' ||
                !onDeviceMotionDesc?.get || !onDeviceMotionDesc?.set ||
                typeof fetchLaterFn !== 'function') {
              return 'missing isolated world Window members';
            }
            if (cookieStoreGetter.call(child) !== null) {
              return 'valid isolated world cookieStore getter failed';
            }
            const handler = () => {};
            onDeviceMotionDesc.set.call(child, handler);
            if (onDeviceMotionDesc.get.call(child) !== handler) {
              return 'valid isolated world ondevicemotion accessor failed';
            }
            onDeviceMotionDesc.set.call(child, null);

            const invalidReceivers = [
              ['empty_object', {}],
              ['plain_object', {a: 1}],
              ['proto_chain_object', Object.create(child)],
              ['document', child.document],
            ];
            for (const [receiverName, receiver] of invalidReceivers) {
              const checks = [
                ['cookieStore.get', () => cookieStoreGetter.call(receiver)],
                ['ondevicemotion.get',
                 () => onDeviceMotionDesc.get.call(receiver)],
                ['ondevicemotion.set',
                 () => onDeviceMotionDesc.set.call(receiver, null)],
                ['fetchLater',
                 () => fetchLaterFn.call(receiver, 'https://example.com/')],
              ];
              for (const [memberName, fn] of checks) {
                let threwTypeError = false;
                try {
                  fn();
                } catch (e) {
                  threwTypeError = e instanceof child.TypeError;
                }
                if (!threwTypeError) {
                  return 'missing TypeError for ' + memberName + ' on ' +
                         receiverName;
                }
              }
            }
            return 'OK';
          } catch (unexpected) {
            return 'UNEXPECTED: ' + unexpected;
          } finally {
            child.close();
          }
        })()
      )JS"),
          BackForwardCacheAware::kAllow);
  ASSERT_FALSE(isolated_world_result.IsEmpty());
  ASSERT_TRUE(isolated_world_result->IsString());
  EXPECT_EQ("OK",
            ToCoreString(isolate, isolated_world_result.As<v8::String>()));
}

// An inspector sandbox world has no WindowProxy. The lookups return nothing
// and do not create a Window context for the world.
TEST_F(WindowProxyTest, InspectorSandboxWorldHasNoWindowProxy) {
  SimRequest main_resource("https://example.com/index.html", "text/html");
  LoadURL("https://example.com/index.html");
  main_resource.Complete(
      R"HTML(<!DOCTYPE html><html><body></body></html>)HTML");

  LocalFrame* const frame = GetDocument().GetFrame();
  v8::Isolate* const isolate = ToIsolate(frame);
  v8::HandleScope scope(isolate);
  DOMWrapperWorld* sandbox_world = DOMWrapperWorld::Create(
      isolate, DOMWrapperWorld::WorldType::kInspectorSandbox);
  ASSERT_TRUE(sandbox_world);

  EXPECT_FALSE(frame->WindowProxyMaybeUninitialized(*sandbox_world));
  EXPECT_TRUE(ToV8ContextMaybeEmpty(frame, *sandbox_world).IsEmpty());
  EXPECT_TRUE(ToV8ContextEvenIfDetached(frame, *sandbox_world).IsEmpty());
  EXPECT_TRUE(ToV8Context(frame, *sandbox_world).IsEmpty());
  EXPECT_FALSE(ToScriptState(frame, *sandbox_world));
  // The lookups above did not create a WindowProxy.
  EXPECT_FALSE(frame->WindowProxyMaybeUninitialized(*sandbox_world));

  // A regular isolated world still gets a WindowProxy.
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      isolate, DOMWrapperWorld::kMainWorldId + 1);
  EXPECT_TRUE(frame->WindowProxyMaybeUninitialized(*isolated_world));

  sandbox_world->Dispose();
}

}  // namespace

}  // namespace blink
