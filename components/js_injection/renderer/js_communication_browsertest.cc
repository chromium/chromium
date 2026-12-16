// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/js_injection/renderer/js_communication.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "components/js_injection/common/interfaces.mojom.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/test/render_view_test.h"
#include "gin/converter.h"
#include "gin/function_template.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "v8/include/v8.h"

namespace js_injection {
namespace {

class JsCommunicationTest : public content::RenderViewTest {
 protected:
  void SetUp() override {
    content::RenderViewTest::SetUp();
    // Fail all requests, e.g. the ones made by fetch().
    CreateFakeURLLoaderFactory();
    // Deletes itself when the RenderFrame is destroyed.
    new JsCommunication(GetMainRenderFrame());
  }

  // Loads the page with `kInjectedScript` running in `world_id` at document
  // end, then has the page violate its CSP itself and waits for that violation
  // to be reported to it.
  void LoadPageWithInjectedScript(int32_t world_id) {
    static constexpr char kPageUrl[] = "https://example.test/";
    // A page with a Content Security Policy that disallows fetch() and requires
    // Trusted Types. It records the CSP violations that are reported to it.
    static constexpr char kPageHtml[] = R"(
    <html><head>
      <meta http-equiv="Content-Security-Policy"
            content="connect-src 'none'; require-trusted-types-for 'script'">
      <script>
        var violations = [];
        document.addEventListener('securitypolicyviolation',
            (e) => violations.push(e.sample || e.blockedURI));
      </script>
    </head><body></body></html>)";
    // Does things that the page's CSP disallows, and records in the (shared)
    // DOM whether they were allowed.
    static constexpr char16_t kInjectedScript[] =
        uR"(
    try {
      document.createElement('div').innerHTML = 'injected script';
      document.body.dataset.innerHtml = 'allowed';
    } catch (e) {
      document.body.dataset.innerHtml = 'blocked';
    }
    fetch('https://example.test/?token=secret').catch(() => {});
    )";

    JsCommunication* js_communication =
        JsCommunication::Get(GetMainRenderFrame());
    origin_matcher::OriginMatcher origin_matcher;
    ASSERT_TRUE(origin_matcher.AddRuleFromString("*"));
    js_communication->AddPersistentJavaScript(mojom::JavaScriptExecutable::New(
        /*script_id=*/1, kInjectedScript, std::move(origin_matcher),
        mojom::DocumentInjectionTime::kDocumentEnd, world_id));

    LoadHTMLWithUrlOverride(kPageHtml, kPageUrl);
    // Running the scripts is up to the embedder.
    js_communication->RunScripts(mojom::DocumentInjectionTime::kDocumentEnd);

    // Violations are reported asynchronously, but in order. Once the page's own
    // violation has been reported, any caused by the injected script have
    // therefore been reported too.
    base::RunLoop run_loop;
    ExposeFunctionToPage("onPageViolationReported", run_loop.QuitClosure());
    ExecuteJavaScriptForTests(R"(
        document.addEventListener('securitypolicyviolation', (e) => {
          if (e.sample === 'Element innerHTML|page') {
            onPageViolationReported();
          }
        });
        try {
          document.createElement('div').innerHTML = 'page';
        } catch {})");
    run_loop.Run();
  }

  // Makes `callback` callable as `name()` from the page's (i.e. the main)
  // world.
  void ExposeFunctionToPage(std::string_view name,
                            base::RepeatingClosure callback) {
    v8::HandleScope handle_scope(Isolate());
    v8::Local<v8::Context> context = GetMainFrame()->MainWorldScriptContext();
    v8::Context::Scope context_scope(context);
    v8::Local<v8::Function> function =
        gin::CreateFunctionTemplate(Isolate(), std::move(callback))
            ->GetFunction(context)
            .ToLocalChecked();
    context->Global()
        ->CreateDataProperty(context, gin::StringToV8(Isolate(), name),
                             function)
        .Check();
  }

  // Evaluates `script` in the page's (i.e. the main) world.
  std::string EvaluateInPage(std::string_view script) {
    v8::HandleScope handle_scope(Isolate());
    v8::Local<v8::Value> value = GetMainFrame()->ExecuteScriptAndReturnValue(
        blink::WebScriptSource(blink::WebString::FromUtf8(script)));
    std::string result;
    if (value.IsEmpty() || !gin::ConvertFromV8(Isolate(), value, &result)) {
      return "<not a string>";
    }
    return result;
  }
};

// Checks that the page's CSP neither restricts the injected script when it runs
// in an isolated world, nor reports the script's violations to the page.
TEST_F(JsCommunicationTest, PageCspDoesNotApplyToIsolatedWorld) {
  // Like the ids that WebView allocates for JavaScriptExecutionWorlds.
  constexpr int32_t kIsolatedWorldId = 1;
  ASSERT_NO_FATAL_FAILURE(LoadPageWithInjectedScript(kIsolatedWorldId));

  EXPECT_EQ("allowed", EvaluateInPage("document.body.dataset.innerHtml"));
  EXPECT_EQ(R"(["Element innerHTML|page"])",
            EvaluateInPage("JSON.stringify(violations)"));
}

// Checks that the injected script does violate the page's CSP when it runs in
// the page's world.
TEST_F(JsCommunicationTest, PageCspAppliesToMainWorld) {
  ASSERT_NO_FATAL_FAILURE(
      LoadPageWithInjectedScript(content::ISOLATED_WORLD_ID_GLOBAL));

  EXPECT_EQ("blocked", EvaluateInPage("document.body.dataset.innerHtml"));
  EXPECT_EQ(R"(["Element innerHTML|injected script",)"
            R"("https://example.test/?token=secret",)"
            R"("Element innerHTML|page"])",
            EvaluateInPage("JSON.stringify(violations)"));
}

}  // namespace
}  // namespace js_injection
