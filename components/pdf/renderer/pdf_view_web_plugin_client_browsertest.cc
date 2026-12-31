// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_view_web_plugin_client.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/self_deleting.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "content/public/renderer/content_renderer_client.h"
#include "content/public/test/render_view_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_frame_widget.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_plugin.h"
#include "third_party/blink/public/web/web_plugin_params.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/public/web/web_view.h"
#include "ui/gfx/range/range.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-value.h"

namespace pdf {

namespace {

class TestWebPlugin : public blink::WebPlugin, public base::SelfDeleting {
 public:
  TestWebPlugin(base::WeakPtr<chrome_pdf::PdfViewWebPlugin::Client> client,
                base::OnceClosure on_destroy,
                base::SelfDeletingPassKey key)
      : base::SelfDeleting(key),
        client_(std::move(client)),
        on_destroy_(std::move(on_destroy)) {}
  TestWebPlugin(const TestWebPlugin&) = delete;
  TestWebPlugin& operator=(const TestWebPlugin&) = delete;

  // blink::WebPlugin:
  bool Initialize(blink::WebPluginContainer* container) override {
    container_ = container;
    if (client_) {
      client_->SetPluginContainer(container);
    }
    return true;
  }
  void Destroy() override {
    container_ = nullptr;
    if (client_) {
      client_->SetPluginContainer(nullptr);
    }
    if (on_destroy_) {
      std::move(on_destroy_).Run();
    }
    delete this;
  }
  blink::WebPluginContainer* Container() const override { return container_; }
  void UpdateAllLifecyclePhases(blink::DocumentUpdateReason) override {}
  void Paint(cc::PaintCanvas*, const gfx::Rect&) override {}
  void UpdateGeometry(const gfx::Rect&,
                      const gfx::Rect&,
                      const gfx::Rect&,
                      bool) override {}
  void UpdateFocus(bool, blink::mojom::FocusType) override {}
  void UpdateVisibility(bool) override {}
  blink::WebInputEventResult HandleInputEvent(
      const blink::WebCoalescedInputEvent&,
      ui::Cursor*) override {
    return blink::WebInputEventResult::kNotHandled;
  }
  void DidReceiveResponse(const blink::WebURLResponse&) override {}
  void DidReceiveData(base::span<const char>) override {}
  void DidFinishLoading() override {}
  void DidFailLoading(const blink::WebURLError&) override {}

 private:
  ~TestWebPlugin() override = default;

  // Owns this plugin and calls `Destroy()` before being destroyed.
  raw_ptr<blink::WebPluginContainer> container_ = nullptr;
  base::WeakPtr<chrome_pdf::PdfViewWebPlugin::Client> client_;
  base::OnceClosure on_destroy_;
};

class TestPdfContentRendererClient : public content::ContentRendererClient {
 public:
  TestPdfContentRendererClient() = default;
  TestPdfContentRendererClient(const TestPdfContentRendererClient&) = delete;
  TestPdfContentRendererClient& operator=(const TestPdfContentRendererClient&) =
      delete;
  ~TestPdfContentRendererClient() override = default;

  void SetNextPlugin(base::WeakPtr<chrome_pdf::PdfViewWebPlugin::Client> client,
                     base::OnceClosure on_destroy) {
    client_ = std::move(client);
    on_destroy_ = std::move(on_destroy);
  }

  // content::ContentRendererClient:
  bool OverrideCreatePlugin(content::RenderFrame* render_frame,
                            const blink::WebPluginParams& params,
                            blink::WebPlugin** plugin) override {
    if (params.mime_type != "application/pdf") {
      return false;
    }
    *plugin = base::MakeSelfDeleting<TestWebPlugin>(std::move(client_),
                                                    std::move(on_destroy_));
    return true;
  }

 private:
  base::WeakPtr<chrome_pdf::PdfViewWebPlugin::Client> client_;
  base::OnceClosure on_destroy_;
};

}  // namespace

// Renderer-level test for PdfViewWebPluginClient. Verifies that PostMessage()
// returns safely when the plugin container is null (no frame available).
// Regression test for crbug.com/524398415.
class PdfViewWebPluginClientTest : public content::RenderViewTest {
 public:
  PdfViewWebPluginClientTest() = default;
  ~PdfViewWebPluginClientTest() override = default;

  void SetUp() override {
    content::RenderViewTest::SetUp();
    client_ = std::make_unique<PdfViewWebPluginClient>(GetMainRenderFrame());
  }

  void TearDown() override {
    client_.reset();
    renderer_client_ = nullptr;
    content::RenderViewTest::TearDown();
  }

 protected:
  content::ContentRendererClient* CreateContentRendererClient() override {
    // Ownership is transferred to `content::RenderViewTest`.
    auto* client = new TestPdfContentRendererClient();
    renderer_client_ = client;
    return client;
  }

  void LoadPlugin(std::string_view html,
                  base::OnceClosure on_destroy = base::DoNothing()) {
    renderer_client_->SetNextPlugin(client_->GetWeakPtr(),
                                    std::move(on_destroy));
    LoadHTML(html);
    ASSERT_TRUE(client_->PluginContainer());
  }

  // Loads a page with a PDF plugin, focuses the frame with an active DOM
  // selection so Blink selection/IME queries force layout, and hides the plugin
  // element so the next layout update disposes `TestWebPlugin` and runs
  // `on_destroy`.
  void LoadPluginWithPendingDisposal(base::OnceClosure on_destroy) {
    LoadPlugin(
        "<div>hello</div>"
        "<embed type=\"application/pdf\" width=\"100\" height=\"100\">",
        std::move(on_destroy));
    GetWebFrameWidget()->SetFocus(true);
    GetMainFrame()->View()->SetFocusedFrame(GetMainFrame());
    ASSERT_TRUE(GetMainFrame()->ExecuteCommand("SelectAll"));
    client_->PluginContainer()->GetElement().SetAttribute("style",
                                                          "display: none");
  }

  std::unique_ptr<PdfViewWebPluginClient> client_;

 private:
  // Owned by `content::RenderViewTest`, which destroys it after this subclass.
  raw_ptr<TestPdfContentRendererClient> renderer_client_ = nullptr;
};

// Verifies that PostMessage() does not crash when `plugin_container_` is null
// (e.g., after the plugin has been destroyed but a callback still fires).
// Without the fix, GetFrame() dereferences null `plugin_container_` and
// crashes.
TEST_F(PdfViewWebPluginClientTest, PostMessageWithNoContainerDoesNotCrash) {
  base::DictValue message;
  message.Set("type", "printPreviewLoaded");
  client_->PostMessage(std::move(message));
  base::RunLoop().RunUntilIdle();
}

// Verifies that PostMessage() does not crash after SetPluginContainer() has
// been called with nullptr (simulating the Destroy() path).
TEST_F(PdfViewWebPluginClientTest,
       PostMessageAfterContainerClearedDoesNotCrash) {
  client_->SetPluginContainer(nullptr);

  base::DictValue message;
  message.Set("type", "printPreviewLoaded");
  client_->PostMessage(std::move(message));
  base::RunLoop().RunUntilIdle();
}

TEST_F(PdfViewWebPluginClientTest, TextSelectionChangedDefersLayout) {
  base::test::TestFuture<void> destroyed;
  LoadPluginWithPendingDisposal(destroyed.GetCallback());

  client_->TextSelectionChanged(blink::WebString::FromUtf8("a"), 0,
                                gfx::Range(0, 1));
  EXPECT_FALSE(destroyed.IsReady());

  EXPECT_TRUE(destroyed.Wait());
}

TEST_F(PdfViewWebPluginClientTest, UpdateTextInputStateDefersLayout) {
  base::test::TestFuture<void> destroyed;
  LoadPluginWithPendingDisposal(destroyed.GetCallback());

  client_->UpdateTextInputState();
  EXPECT_FALSE(destroyed.IsReady());

  EXPECT_TRUE(destroyed.Wait());
}

TEST_F(PdfViewWebPluginClientTest, UpdateSelectionBoundsDefersLayout) {
  base::test::TestFuture<void> destroyed;
  LoadPluginWithPendingDisposal(destroyed.GetCallback());

  client_->UpdateSelectionBounds();
  EXPECT_FALSE(destroyed.IsReady());

  EXPECT_TRUE(destroyed.Wait());
}

TEST_F(PdfViewWebPluginClientTest, PostMessageDefersDeliveryAndPreservesOrder) {
  LoadPlugin(
      "<embed id=\"plugin\" type=\"application/pdf\" width=\"100\" "
      "height=\"100\">");

  ExecuteJavaScriptForTests(
      "window.received = [];"
      "document.getElementById('plugin').addEventListener('message', "
      "e => window.received.push(e.data.type));");

  client_->PostMessage(base::DictValue().Set("type", "first"));
  client_->PostMessage(base::DictValue().Set("type", "second"));

  int count = -1;
  ASSERT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"window.received.length", &count));
  EXPECT_EQ(0, count);

  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"window.received.length", &count));
  EXPECT_EQ(2, count);

  int ordered = 0;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"window.received.join(',') === 'first,second' ? 1 : 0", &ordered));
  EXPECT_EQ(1, ordered);
}

TEST_F(PdfViewWebPluginClientTest,
       PostMessageCancelledWhenClientDestroyedBeforeTaskRuns) {
  LoadPlugin("<embed type=\"application/pdf\" width=\"100\" height=\"100\">");

  client_->PostMessage(base::DictValue().Set("type", "formFocusChange"));
  client_.reset();

  base::RunLoop().RunUntilIdle();
}

TEST_F(PdfViewWebPluginClientTest,
       PostMessageDoesNotCrashWhenPluginDetachedBeforeTaskRuns) {
  base::test::TestFuture<void> destroyed;
  LoadPlugin(
      "<embed id=\"plugin\" type=\"application/pdf\" width=\"100\" "
      "height=\"100\">",
      destroyed.GetCallback());

  ExecuteJavaScriptForTests(
      "window.received = 0;"
      "document.getElementById('plugin').addEventListener('message', "
      "() => window.received++);");

  client_->PostMessage(base::DictValue().Set("type", "formFocusChange"));
  EXPECT_FALSE(destroyed.IsReady());

  // Detach the plugin element before the deferred `DoPostMessage()` task runs.
  ExecuteJavaScriptForTests(
      "const plugin = document.getElementById('plugin');"
      "plugin.style.display = 'none';"
      "plugin.offsetTop;");
  EXPECT_TRUE(destroyed.IsReady());
  EXPECT_EQ(nullptr, client_->PluginContainer());

  base::RunLoop().RunUntilIdle();

  int received = -1;
  ASSERT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"window.received", &received));
  EXPECT_EQ(0, received);
}

// Verifies that FromV8Value() does not use-after-free its V8ValueConverter
// when a JS property getter destroys `PdfViewWebPluginClient` mid-conversion.
// Regression test for https://crbug.com/597530119.
TEST_F(PdfViewWebPluginClientTest,
       FromV8ValueSurvivesClientDestructionInGetter) {
  LoadPlugin(
      "<embed id=\"plugin\" type=\"application/pdf\" width=\"100\" "
      "height=\"100\">",
      base::BindLambdaForTesting([&]() { client_.reset(); }));

  v8::HandleScope handle_scope(Isolate());
  v8::Local<v8::Context> context = GetMainFrame()->MainWorldScriptContext();
  ASSERT_FALSE(context.IsEmpty());
  v8::MicrotasksScope microtasks(context,
                                 v8::MicrotasksScope::kDoNotRunMicrotasks);

  // Reading `first` detaches the plugin, destroying `client_` before `second`
  // is converted.
  v8::Local<v8::Value> js_message = GetMainFrame()->ExecuteScriptAndReturnValue(
      blink::WebScriptSource(blink::WebString::FromUtf8(R"(
          ({
            get first() {
              const plugin = document.getElementById('plugin');
              plugin.style.display = 'none';
              plugin.offsetTop;
              return 'first_value';
            },
            second: 'after_destroy',
          })
      )")));

  // Conversion must survive `client_` destruction and still convert `second`.
  std::unique_ptr<base::Value> converted =
      client_->FromV8Value(js_message, context);
  EXPECT_FALSE(client_);
  ASSERT_TRUE(converted);
  EXPECT_THAT(*converted, base::test::IsJson(R"({
    "first": "first_value",
    "second": "after_destroy"
  })"));
}

}  // namespace pdf
