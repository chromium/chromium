// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "services/network/public/mojom/content_security_policy.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_isolated_world_info.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/isolated_world_csp.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_util.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8.h"

namespace blink {
namespace {

using network::mojom::ContentSecurityPolicySource;
using network::mojom::ContentSecurityPolicyType;

constexpr char kPageUrl[] = "https://example.com/index.html";
constexpr char kExtensionOrigin[] = "chrome-extension://abcdefghijklmnop";
constexpr char kDefaultHtml[] =
    "<!DOCTYPE html><body><div id='d'></div></body>";
constexpr char kTrustedTypesNone[] =
    "require-trusted-types-for 'script'; trusted-types 'none';";
constexpr int32_t kMainWorld = DOMWrapperWorld::kMainWorldId;
constexpr int32_t kWorldId1 = 1001;
constexpr int32_t kWorldId2 = 1002;
constexpr int32_t kWorldId3 = 1003;
constexpr int32_t kAllTestWorldIds[] = {kWorldId1, kWorldId2, kWorldId3};

class PingRecordingWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  void DidDispatchPingLoader(const WebURL& url) override {
    dispatched_pings_.push_back(KURL(url));
  }
  const Vector<KURL>& DispatchedPings() const { return dispatched_pings_; }
  void ClearDispatchedPings() { dispatched_pings_.clear(); }

 private:
  Vector<KURL> dispatched_pings_;
};

class IsolatedWorldTrustedTypesTest : public SimTest {
 protected:
  void SetUp() override {
    ClearAllTestWorlds();
    SimTest::SetUp();
  }
  void TearDown() override {
    ping_client_ = nullptr;
    SimTest::TearDown();
    ClearAllTestWorlds();
  }
  std::unique_ptr<frame_test_helpers::TestWebFrameClient>
  CreateWebFrameClientForMainFrame() override {
    auto client = std::make_unique<PingRecordingWebFrameClient>();
    ping_client_ = client.get();
    return client;
  }

  void ClearAllTestWorlds() {
    for (int32_t id : kAllTestWorldIds) {
      SetIsolatedWorldInfo(id, WebIsolatedWorldInfo());
    }
    IsolatedWorldCSP::Get().ResetMayRequireTrustedTypesForTesting();
  }

  void SetWorldCSP(int32_t world_id, const String& csp) {
    WebIsolatedWorldInfo info;
    info.security_origin =
        WebSecurityOrigin::Create(WebURL(KURL(kExtensionOrigin)));
    info.content_security_policy = WebString(csp);
    SetIsolatedWorldInfo(world_id, info);
  }

  void AddCSP(ContentSecurityPolicy* csp,
              const String& header,
              ContentSecurityPolicyType type,
              const SecurityOrigin& origin) {
    csp->AddPolicies(ParseContentSecurityPolicies(
        header, type, ContentSecurityPolicySource::kHTTP, origin));
  }

  void LoadPage(const String& html = kDefaultHtml,
                const String& csp_header = String()) {
    SimRequest::Params params;
    if (!csp_header.IsNull()) {
      params.response_http_headers.insert("Content-Security-Policy",
                                          csp_header);
    }
    SimRequest req(kPageUrl, "text/html", params);
    LoadURL(kPageUrl);
    req.Complete(html);
    test::RunPendingTasks();
  }

  // Runs `body` inside an IIFE with `catchName(fn)` in scope.
  std::string Eval(int32_t world_id, const char* body) {
    std::string script =
        "(() => { const catchName = fn => { try { fn(); return 'OK'; } "
        "catch (e) { return e.name; } }; ";
    script += body;
    script += " })()";
    v8::Isolate* isolate = Window().GetIsolate();
    v8::HandleScope handle_scope(isolate);
    WebScriptSource source(WebString::FromUtf8(script));
    v8::Local<v8::Value> value =
        world_id == kMainWorld
            ? MainFrame().ExecuteScriptAndReturnValue(source)
            : MainFrame().ExecuteScriptInIsolatedWorldAndReturnValue(
                  world_id, source, BackForwardCacheAware::kAllow);
    return (!value.IsEmpty() && value->IsString())
               ? ToCoreString(isolate, value.As<v8::String>()).Utf8()
               : "<non-string>";
  }

  void InstallMainDefaultPolicy() {
    Eval(kMainWorld, R"JS(
      window.__mainCalls = 0;
      window.__mainDefault = trustedTypes.createPolicy('default', {
        createHTML: s => { window.__mainCalls++; return 'MAIN:' + s; },
        createScript: s => { window.__mainCalls++; return 'window.__m = 1;'; },
        createScriptURL: s => { window.__mainCalls++; return s; },
      });
    )JS");
  }

  DOMWrapperWorld& IsolatedWorld(int32_t world_id) {
    return *DOMWrapperWorld::EnsureIsolatedWorld(Window().GetIsolate(),
                                                 world_id);
  }
  String CheckJsUrl(const DOMWrapperWorld* world, const char* url) {
    return Window().CheckAndGetJavascriptUrl(world, KURL(url),
                                             /*element=*/nullptr, &Window());
  }
  PingRecordingWebFrameClient& PingClient() { return *ping_client_; }

 private:
  raw_ptr<PingRecordingWebFrameClient> ping_client_ = nullptr;
};

// Enforcing `trusted-types 'none'` (alone or with `default-src 'none';
// script-src 'none'`) blocks raw-string sinks, policy creation, and
// `javascript:` URLs without affecting the host main world.
TEST_F(IsolatedWorldTrustedTypesTest,
       EnforcedWorldBlocksSinksAndPolicyCreation) {
  LoadPage(
      "<!DOCTYPE html><body><div id='d'>x</div><div><span id='o'>o</span></div>"
      "<div id='sh'></div><iframe id='f'></iframe></body>");
  SetWorldCSP(kWorldId1, kTrustedTypesNone);
  SetWorldCSP(kWorldId2,
              "default-src 'none'; script-src 'none'; "
              "require-trusted-types-for 'script'; trusted-types 'none';");

  const char* kProbe = R"JS(
    const d = document.getElementById('d');
    const o = document.getElementById('o');
    const sh = document.getElementById('sh');
    const sr = sh.shadowRoot || sh.attachShadow({mode: 'open'});
    const f = document.getElementById('f');
    const s = document.createElement('script');
    const cases = [
      ['innerHTML', () => { d.innerHTML = '<b>x</b>'; }],
      ['outerHTML', () => { o.outerHTML = '<span>y</span>'; }],
      ['insertAdjacent', () => d.insertAdjacentHTML('beforeend', '<i>z</i>')],
      ['documentWrite', () => document.write('<b>w</b>')],
      ['domParser', () => new DOMParser().parseFromString('p', 'text/html')],
      ['range', () => document.createRange().createContextualFragment('<p>')],
      ['iframeSrcdoc', () => { f.srcdoc = '<p>s</p>'; }],
      ['shadowInnerHTML', () => { sr.innerHTML = '<p>sh</p>'; }],
      ['scriptText', () => { s.text = '1+1'; }],
      ['scriptTextContent', () => { s.textContent = '1+1'; }],
      ['scriptSrc', () => { s.src = 'https://example.com/a.js'; }],
      ['scriptAttrSrc', () => s.setAttribute('src', '/b.js')],
      ['setAttrOnclick', () => d.setAttribute('onclick', '1+1')],
      ['setTimeout', () => setTimeout('1+1', 0)],
      ['setInterval', () => setInterval('1+1', 0)],
      ['createPolicy', () => trustedTypes.createPolicy('p', {})],
      ['createDefault', () => trustedTypes.createPolicy('default', {})],
      ['eval', () => eval('1+1')],
      ['Function', () => new Function('return 1')],
    ];
    const other = cases.map(([k, fn]) => [k, catchName(fn)])
                       .filter(([, r]) => r !== 'TypeError')
                       .map(([k, r]) => k + ':' + r);
    return cases.length + '|' + other.join(',');
  )JS";

  EXPECT_EQ(Eval(kWorldId1, kProbe), "19|eval:EvalError,Function:EvalError");
  EXPECT_EQ(Eval(kWorldId2, kProbe), "19|eval:EvalError,Function:EvalError");
  EXPECT_TRUE(CheckJsUrl(&IsolatedWorld(kWorldId1), "javascript:1+1").IsNull());

  EXPECT_FALSE(Window().RequireTrustedTypes());
  EXPECT_EQ(Eval(kMainWorld, R"JS(
    const d = document.getElementById('d');
    d.innerHTML = '<span>main</span>';
    clearTimeout(setTimeout('void 0', 0));
    const p = trustedTypes.createPolicy('main-p', {createHTML: x => x});
    return [d.innerHTML, eval('2+3'), (new Function('return 9'))(),
            typeof p.createHTML('a')].join('|');
  )JS"),
            "<span>main</span>|5|9|object");
  EXPECT_EQ(CheckJsUrl(nullptr, "javascript:1+1"), "1+1");
}

// Each world enforces its own `trusted-types` allowlist, duplicate rule, and
// independent policy factory namespace.
TEST_F(IsolatedWorldTrustedTypesTest,
       AllowlistedPolicyDuplicatesAndWorldIsolation) {
  LoadPage();
  SetWorldCSP(kWorldId1,
              "require-trusted-types-for 'script'; trusted-types my-policy;");
  SetWorldCSP(kWorldId2,
              "require-trusted-types-for 'script'; "
              "trusted-types my-policy 'allow-duplicates';");
  SetWorldCSP(kWorldId3, kTrustedTypesNone);

  EXPECT_EQ(Eval(kWorldId1, R"JS(
    const p = trustedTypes.createPolicy('my-policy', {
      createHTML: s => s, createScript: s => s, createScriptURL: s => s,
    });
    const d = document.getElementById('d');
    d.innerHTML = p.createHTML('<b>safe</b>');
    const s = document.createElement('script');
    s.text = p.createScript('1+1');
    s.src = p.createScriptURL('https://example.com/ok.js');
    return [p.name, d.innerHTML, eval(p.createScript('20+22')),
            catchName(() => trustedTypes.createPolicy('other', {})),
            catchName(() => trustedTypes.createPolicy('my-policy', {})),
            catchName(() => { d.innerHTML = '<b>raw</b>'; })].join('|');
  )JS"),
            "my-policy|<b>safe</b>|42|TypeError|TypeError|TypeError");
  EXPECT_EQ(Eval(kWorldId2, R"JS(
    const p1 = trustedTypes.createPolicy('my-policy', {});
    const p2 = trustedTypes.createPolicy('my-policy', {});
    return String(Boolean(p1 && p2 && p1 !== p2));
  )JS"),
            "true");
  EXPECT_EQ(Eval(kMainWorld, R"JS(
    document.getElementById('d').innerHTML = 'main';
    return document.getElementById('d').innerHTML + '|' +
           trustedTypes.createPolicy('my-policy', {}).name;
  )JS"),
            "main|my-policy");
  EXPECT_EQ(Eval(kWorldId3,
                 "return catchName(() => "
                 "trustedTypes.createPolicy('my-policy', {}));"),
            "TypeError");
}

// Isolated worlds never invoke the host page's main-world `default` policy; a
// world with `trusted-types default` uses only its own `default` policy across
// sinks, DOM `<script>` text-node mutation, and `javascript:` URLs.
TEST_F(IsolatedWorldTrustedTypesTest, DefaultPolicyIsolatedPerWorld) {
  LoadPage();
  SetWorldCSP(kWorldId1, kTrustedTypesNone);
  SetWorldCSP(kWorldId2,
              "require-trusted-types-for 'script'; trusted-types default;");
  InstallMainDefaultPolicy();

  EXPECT_EQ(Eval(kWorldId1, R"JS(
    const d = document.getElementById('d');
    const r = catchName(() => { d.innerHTML = 'x'; });
    const s = document.createElement('script');
    s.appendChild(document.createTextNode('window.__pwn = 1'));
    document.body.appendChild(s);
    return (trustedTypes.defaultPolicy === null) + '|' + r;
  )JS"),
            "true|TypeError");
  EXPECT_TRUE(CheckJsUrl(&IsolatedWorld(kWorldId1), "javascript:1").IsNull());

  EXPECT_EQ(Eval(kWorldId2, R"JS(
    let calls = 0;
    const iso = trustedTypes.createPolicy('default', {
      createHTML: s => { calls++; return 'ISO:' + s; },
      createScript: s => { calls++; return '/*iso*/' + s; },
    });
    const d = document.getElementById('d');
    d.innerHTML = 'hello';
    clearTimeout(setTimeout('void 0', 0));
    const s = document.createElement('script');
    s.appendChild(document.createTextNode('window.__isoDom = 1'));
    document.body.appendChild(s);
    const dup = catchName(() => trustedTypes.createPolicy('default', {}));
    window.__readCalls = () => calls;
    return [trustedTypes.defaultPolicy === iso, d.innerHTML, dup, calls]
        .join('|');
  )JS"),
            "true|ISO:hello|TypeError|3");
  EXPECT_EQ(CheckJsUrl(&IsolatedWorld(kWorldId2), "javascript:40+2"),
            "/*iso*/40+2");
  EXPECT_EQ(Eval(kWorldId2, "return String(window.__readCalls());"), "4");
  EXPECT_EQ(Eval(kMainWorld, R"JS(
    return [window.__mainCalls, window.__pwn, window.__m, window.__isoDom,
            trustedTypes.defaultPolicy === window.__mainDefault].join('|');
  )JS"),
            "0|||1|true");
}

// Non-TT isolated-world CSPs (MV2 `""`, MV3 default) bypass main-world Trusted
// Types; an unregistered world inherits host enforcement without invoking the
// main world's `default` policy.
TEST_F(IsolatedWorldTrustedTypesTest,
       WorldsWithoutTrustedTypesBypassMainWorld) {
  LoadPage(kDefaultHtml,
           "require-trusted-types-for 'script'; trusted-types default;");
  // Check bypass before installing any main-world default policy.
  EXPECT_EQ(Eval(kMainWorld, R"JS(
    return catchName(() => { document.getElementById('d').innerHTML = 'x'; }) +
           ',' + catchName(() => trustedTypes.createPolicy('other', {}));
  )JS"),
            "TypeError,TypeError");

  SetWorldCSP(kWorldId1, "");
  EXPECT_EQ(Eval(kWorldId1, R"JS(
    const d = document.getElementById('d'); d.innerHTML = '<b>mv2</b>';
    const s = document.createElement('script'); s.text = '1'; s.src = '/a.js';
    clearTimeout(setTimeout('void 0', 0));
    const p = trustedTypes.createPolicy('mv2', {});
    return [d.innerHTML, eval('3+4'), p.name].join('|');
  )JS"),
            "<b>mv2</b>|7|mv2");
  EXPECT_EQ(CheckJsUrl(&IsolatedWorld(kWorldId1), "javascript:1+1"), "1+1");

  // MV3 default CSP bypasses TT for sinks/createPolicy (its `script-src 'self'`
  // blocks inline/javascript: URLs).
  SetWorldCSP(kWorldId2, "script-src 'self'; object-src 'self'");
  EXPECT_EQ(Eval(kWorldId2, R"JS(
    const d = document.getElementById('d'); d.innerHTML = '<b>mv3</b>';
    const s = document.createElement('script'); s.text = '1'; s.src = '/b.js';
    return d.innerHTML + '|' + trustedTypes.createPolicy('mv3', {}).name;
  )JS"),
            "<b>mv3</b>|mv3");

  InstallMainDefaultPolicy();
  EXPECT_FALSE(IsolatedWorldCSP::Get().HasContentSecurityPolicy(kWorldId3));
  EXPECT_EQ(Eval(kWorldId3, R"JS(
    const d = document.getElementById('d');
    const s = document.createElement('script');
    const res = [catchName(() => { d.innerHTML = 'x'; }),
                 catchName(() => { s.text = '1'; }),
                 catchName(() => { s.src = 'https://example.com/x.js'; }),
                 catchName(() => setTimeout('1', 0))].join('|');
    const ds = document.createElement('script');
    ds.appendChild(document.createTextNode('window.__noCspDom = 1'));
    document.body.appendChild(ds);
    return res;
  )JS"),
            "TypeError|TypeError|TypeError|TypeError");
  EXPECT_TRUE(CheckJsUrl(&IsolatedWorld(kWorldId3), "javascript:1+1").IsNull());
  EXPECT_EQ(
      Eval(kMainWorld, "return window.__mainCalls + '|' + window.__noCspDom;"),
      "0|undefined");
}

// Isolated-world violations log to the console without firing host-page
// `securitypolicyviolation` events, `ReportingObserver` reports, or
// `report-uri` pings (with a main-world positive control).
TEST_F(IsolatedWorldTrustedTypesTest, ViolationsDoNotReachHostPage) {
  LoadPage();
  SetWorldCSP(kWorldId1,
              "require-trusted-types-for 'script'; trusted-types 'none'; "
              "report-uri https://example.com/csp-report; report-to ep;");
  Eval(kMainWorld, R"JS(
    window.__doc = 0; window.__win = 0; window.__obs = 0;
    document.addEventListener('securitypolicyviolation', () => window.__doc++);
    window.addEventListener('securitypolicyviolation', () => window.__win++);
    new ReportingObserver(r => { window.__obs += r.length; },
                          {types: ['csp-violation']}).observe();
  )JS");

  const wtf_size_t console_before = ConsoleMessages().size();
  PingClient().ClearDispatchedPings();
  Eval(kWorldId1, R"JS(
    catchName(() => { document.getElementById('d').innerHTML = '<b>x</b>'; });
    catchName(() => eval('1+1'));
    catchName(() => trustedTypes.createPolicy('blocked', {}));
    const s = document.createElement('script');
    s.appendChild(document.createTextNode('window.__isoV = 1'));
    document.body.appendChild(s);
  )JS");
  EXPECT_TRUE(CheckJsUrl(&IsolatedWorld(kWorldId1), "javascript:1+1").IsNull());
  test::RunPendingTasks();

  EXPECT_GT(ConsoleMessages().size(), console_before);
  EXPECT_EQ(Eval(kMainWorld, "return [__doc, __win, __obs].join(',');"),
            "0,0,0");
  EXPECT_TRUE(PingClient().DispatchedPings().empty());

  SimSubresourceRequest report("https://example.com/main-report", "text/plain");
  AddCSP(Window().GetContentSecurityPolicy(),
         "require-trusted-types-for 'script'; trusted-types 'none'; "
         "report-uri https://example.com/main-report;",
         ContentSecurityPolicyType::kEnforce, *Window().GetSecurityOrigin());
  Eval(kMainWorld,
       "catchName(() => { document.getElementById('d').innerHTML = 'm'; });");
  report.Complete("");
  test::RunPendingTasks();

  EXPECT_EQ(
      Eval(kMainWorld, "return [__doc > 0, __win > 0, __obs > 0].join(',');"),
      "true,true,true");
  ASSERT_FALSE(PingClient().DispatchedPings().empty());
  EXPECT_EQ(PingClient().DispatchedPings()[0].GetString(),
            "https://example.com/main-report");
}

// Report-only Trusted Types on an isolated world logs to the console without
// blocking sinks/policy creation or firing host-page violation events.
TEST_F(IsolatedWorldTrustedTypesTest, ReportOnlyWorldReportsButDoesNotBlock) {
  LoadPage();
  Eval(kMainWorld, R"JS(
    window.__doc = 0;
    document.addEventListener('securitypolicyviolation', () => window.__doc++);
  )JS");
  SetWorldCSP(kWorldId1, "object-src 'none'");
  DOMWrapperWorld& world = IsolatedWorld(kWorldId1);
  ContentSecurityPolicy* iso_csp =
      Window().GetContentSecurityPolicyForWorld(&world);
  ASSERT_NE(iso_csp, nullptr);
  ASSERT_NE(iso_csp, Window().GetContentSecurityPolicy());
  AddCSP(iso_csp,
         "require-trusted-types-for 'script'; trusted-types my-policy;",
         ContentSecurityPolicyType::kReport,
         *SecurityOrigin::Create(KURL(kExtensionOrigin)));

  EXPECT_TRUE(Window().RequireTrustedTypesForWorld(world));
  EXPECT_FALSE(Window().RequireTrustedTypes());
  const wtf_size_t console_before = ConsoleMessages().size();
  EXPECT_EQ(Eval(kWorldId1, R"JS(
    const d = document.getElementById('d'); d.innerHTML = '<i>ro</i>';
    return [d.innerHTML, eval('10+5'),
            trustedTypes.createPolicy('other', {}).name].join('|');
  )JS"),
            "<i>ro</i>|15|other");
  EXPECT_EQ(CheckJsUrl(&world, "javascript:2+2"), "2+2");
  EXPECT_GT(ConsoleMessages().size(), console_before);
  EXPECT_EQ(Eval(kMainWorld, "return String(window.__doc);"), "0");
}

// Sticky `MayRequireTrustedTypes()` transitions, per-world gate matrix
// (including outside-V8 main-world fallback), lazy CSP creation before context
// initialization, and cached-CSP clearing.
TEST_F(IsolatedWorldTrustedTypesTest, GateMatrixAndStickyHint) {
  LoadPage();
  EXPECT_FALSE(RequireTrustedTypesCheck(nullptr));
  auto& reg = IsolatedWorldCSP::Get();
  auto ext = SecurityOrigin::Create(KURL(kExtensionOrigin));

  EXPECT_FALSE(reg.MayRequireTrustedTypes());
  reg.SetContentSecurityPolicy(kWorldId2, "object-src 'none'", ext);
  EXPECT_FALSE(reg.MayRequireTrustedTypes());
  reg.SetContentSecurityPolicy(
      kWorldId2, "REQUIRE-TRUSTED-TYPES-FOR 'script'; trusted-types 'none';",
      ext);
  EXPECT_TRUE(reg.MayRequireTrustedTypes());
  reg.SetContentSecurityPolicy(kWorldId2, "", ext);
  EXPECT_TRUE(reg.MayRequireTrustedTypes());
  reg.SetContentSecurityPolicy(kWorldId2, String(), nullptr);
  EXPECT_TRUE(reg.MayRequireTrustedTypes());

  // Dynamic AddPolicies() on a non-TT isolated-world CSP also sets the hint.
  reg.ResetMayRequireTrustedTypesForTesting();
  reg.SetContentSecurityPolicy(kWorldId2, "object-src 'none'", ext);
  DOMWrapperWorld& empty_world = IsolatedWorld(kWorldId2);
  ContentSecurityPolicy* dyn =
      Window().GetContentSecurityPolicyForWorld(&empty_world);
  ASSERT_NE(dyn, nullptr);
  ASSERT_NE(dyn, Window().GetContentSecurityPolicy());
  EXPECT_FALSE(reg.MayRequireTrustedTypes());
  AddCSP(dyn, "require-trusted-types-for 'script';",
         ContentSecurityPolicyType::kEnforce, *ext);
  EXPECT_TRUE(reg.MayRequireTrustedTypes());
  Window().ClearIsolatedWorldCSPForTesting(kWorldId2);
  reg.SetContentSecurityPolicy(kWorldId2, String(), nullptr);
  reg.ResetMayRequireTrustedTypesForTesting();

  DOMWrapperWorld& main_world =
      DOMWrapperWorld::MainWorld(Window().GetIsolate());
  DOMWrapperWorld& tt_world = IsolatedWorld(kWorldId1);
  DOMWrapperWorld& no_csp_world = IsolatedWorld(kWorldId3);
  SetWorldCSP(kWorldId1, kTrustedTypesNone);
  SetWorldCSP(kWorldId2, "");
  EXPECT_TRUE(reg.MayRequireTrustedTypes());

  auto check_in = [&](DOMWrapperWorld& w) {
    v8::HandleScope hs(Window().GetIsolate());
    ScriptState::Scope scope(ToScriptState(GetDocument().GetFrame(), w));
    return RequireTrustedTypesCheck(&Window());
  };
  struct GateCase {
    STACK_ALLOCATED();

   public:
    DOMWrapperWorld* world;
    bool main_off;
    bool main_on_after_clear;
  };
  const GateCase kCases[] = {{&main_world, false, true},
                             {&tt_world, true, false},
                             {&empty_world, false, false},
                             {&no_csp_world, false, true}};

  // Query before any ScriptState exists for `tt_world` (lazy CSP creation).
  for (const auto& c : kCases) {
    EXPECT_EQ(Window().RequireTrustedTypesForWorld(*c.world), c.main_off);
  }
  EXPECT_EQ(Window().GetCurrentWorld(), nullptr);
  EXPECT_FALSE(RequireTrustedTypesCheck(&Window()));
  EXPECT_EQ(CheckJsUrl(nullptr, "javascript:1+1"), "1+1");
  for (const auto& c : kCases) {
    EXPECT_EQ(check_in(*c.world), c.main_off);
  }
  EXPECT_EQ(Eval(kWorldId1, "return catchName(() => eval('1+1'));"),
            "EvalError");

  // Overwriting registry preserves the cached CSP until explicitly cleared.
  SetWorldCSP(kWorldId1, "");
  EXPECT_TRUE(reg.MayRequireTrustedTypes());
  EXPECT_TRUE(check_in(tt_world));
  Window().ClearIsolatedWorldCSPForTesting(kWorldId1);
  EXPECT_FALSE(Window().RequireTrustedTypesForWorld(tt_world));
  EXPECT_FALSE(check_in(tt_world));

  AddCSP(Window().GetContentSecurityPolicy(),
         "require-trusted-types-for 'script';",
         ContentSecurityPolicyType::kEnforce, *Window().GetSecurityOrigin());
  for (const auto& c : kCases) {
    EXPECT_EQ(Window().RequireTrustedTypesForWorld(*c.world),
              c.main_on_after_clear);
    EXPECT_EQ(check_in(*c.world), c.main_on_after_clear);
  }
  EXPECT_EQ(Window().GetCurrentWorld(), nullptr);
  EXPECT_TRUE(RequireTrustedTypesCheck(&Window()));
  EXPECT_TRUE(CheckJsUrl(nullptr, "javascript:1+1").IsNull());
}

// When an isolated world's frame is detached (so `ToScriptState()` returns
// nullptr), `GetStringFromScriptHelper()` fails closed rather than invoking a
// default policy or returning the raw script. Worlds that do not require
// Trusted Types are unaffected.
TEST_F(IsolatedWorldTrustedTypesTest, DetachedFrameNullScriptStateFailsClosed) {
  LoadPage("<!DOCTYPE html><body><iframe id='f'></iframe></body>");
  SetWorldCSP(kWorldId1,
              "require-trusted-types-for 'script'; trusted-types default;");
  SetWorldCSP(kWorldId2, kTrustedTypesNone);
  SetWorldCSP(kWorldId3, "");

  auto* child_frame = To<WebLocalFrameImpl>(MainFrame().FirstChild());
  ASSERT_NE(child_frame, nullptr);
  // Keep the window alive across frame detachment below.
  Persistent<LocalDOMWindow> child_window =
      child_frame->GetFrame()->DomWindow();
  ASSERT_NE(child_window.Get(), nullptr);

  // Install a permissive default policy in the child frame's isolated world so
  // returning null after detach proves the `!script_state` fail-closed branch
  // ran rather than the "no default policy" failure branch.
  Eval(kWorldId1, "window.__childCalls = 0;");
  child_frame->ExecuteScriptInIsolatedWorld(
      kWorldId1, WebScriptSource(WebString::FromUtf8(R"JS(
        trustedTypes.createPolicy('default', {
          createScript: s => { parent.__childCalls++; return '/*child*/' + s; },
        });
      )JS")),
      BackForwardCacheAware::kAllow);

  DOMWrapperWorld& world1 = IsolatedWorld(kWorldId1);
  DOMWrapperWorld& world2 = IsolatedWorld(kWorldId2);
  DOMWrapperWorld& no_tt_world = IsolatedWorld(kWorldId3);
  EXPECT_EQ(Window().CheckAndGetJavascriptUrl(&world1, KURL("javascript:1+1"),
                                              /*element=*/nullptr,
                                              child_window.Get()),
            "/*child*/1+1");
  EXPECT_EQ(Eval(kWorldId1, "return String(window.__childCalls);"), "1");
  EXPECT_EQ(Window().CheckAndGetJavascriptUrl(
                &no_tt_world, KURL("javascript:1+1"),
                /*element=*/nullptr, child_window.Get()),
            "1+1");

  // Detach the iframe so `child_window->GetFrame()` and `ToScriptState()` are
  // both null.
  Eval(kMainWorld, "document.getElementById('f').remove();");
  EXPECT_EQ(child_window->GetFrame(), nullptr);
  EXPECT_EQ(ToScriptState(child_window.Get(), world1), nullptr);
  EXPECT_EQ(ToScriptState(child_window.Get(), world2), nullptr);

  // Cached CSP + default policy fails closed without invoking the policy.
  EXPECT_TRUE(Window()
                  .CheckAndGetJavascriptUrl(&world1, KURL("javascript:2+2"),
                                            /*element=*/nullptr,
                                            child_window.Get())
                  .IsNull());
  EXPECT_EQ(Eval(kWorldId1, "return String(window.__childCalls);"), "1");

  // Uncached isolated-world CSP (lazily created on the detached window) also
  // fails closed without crashing.
  EXPECT_TRUE(Window()
                  .CheckAndGetJavascriptUrl(&world2, KURL("javascript:3+3"),
                                            /*element=*/nullptr,
                                            child_window.Get())
                  .IsNull());

  // A non-TT isolated world is unaffected by the detached initiator.
  EXPECT_EQ(Window().CheckAndGetJavascriptUrl(
                &no_tt_world, KURL("javascript:4+4"),
                /*element=*/nullptr, child_window.Get()),
            "4+4");
}

// Cross-frame DOM sinks (e.g. `iframe.contentDocument.body.innerHTML`) enforce
// the caller's isolated-world Trusted Types policy on the target frame's
// `LocalDOMWindow`, accept TrustedHTML from an allowlisted policy, and scope
// `default` policy lookup to the target window's instance of that world.
TEST_F(IsolatedWorldTrustedTypesTest,
       CrossFrameDomSinkEnforcesIsolatedWorldPolicy) {
  LoadPage("<!DOCTYPE html><body><iframe id='f'></iframe></body>");
  SetWorldCSP(kWorldId1,
              "require-trusted-types-for 'script'; trusted-types my-policy;");
  SetWorldCSP(kWorldId2,
              "require-trusted-types-for 'script'; trusted-types default;");
  SetWorldCSP(kWorldId3, "");

  auto* child_frame = To<WebLocalFrameImpl>(MainFrame().FirstChild());
  ASSERT_NE(child_frame, nullptr);
  LocalDOMWindow* child_window = child_frame->GetFrame()->DomWindow();
  ASSERT_NE(child_window, nullptr);
  ASSERT_NE(child_window, &Window());

  Eval(kMainWorld, R"JS(
    window.__parentViolations = 0;
    window.__childViolations = 0;
    window.__childMainCalls = 0;
    const f = document.getElementById('f');
    document.addEventListener('securitypolicyviolation',
                              () => window.__parentViolations++);
    f.contentDocument.addEventListener('securitypolicyviolation',
                                       () => window.__childViolations++);
    f.contentWindow.trustedTypes.createPolicy('default', {
      createHTML: s => { window.__childMainCalls++; return 'CHILD_MAIN:' + s; },
    });
  )JS");

  EXPECT_EQ(Eval(kWorldId1, R"JS(
    const f = document.getElementById('f');
    const body = f.contentDocument.body;
    const sinkErr = catchName(() => { body.innerHTML = '<b>x</b>'; });
    const policyErr =
        catchName(() => f.contentWindow.trustedTypes.createPolicy('p', {}));
    const afterBlocked = body.innerHTML;
    const p = trustedTypes.createPolicy('my-policy', {createHTML: s => s});
    body.innerHTML = p.createHTML('<i>ok</i>');
    return [sinkErr, policyErr, afterBlocked, body.innerHTML].join('|');
  )JS"),
            "TypeError|TypeError||<i>ok</i>");

  EXPECT_EQ(Eval(kWorldId2, R"JS(
    const f = document.getElementById('f');
    const body = f.contentDocument.body;
    let parentCalls = 0;
    trustedTypes.createPolicy('default', {
      createHTML: s => { parentCalls++; return 'PARENT:' + s; },
    });
    const withoutChildDefault = catchName(() => { body.innerHTML = 'raw'; });
    f.contentWindow.trustedTypes.createPolicy('default', {
      createHTML: s => 'CHILD_ISO:' + s,
    });
    body.innerHTML = 'ok';
    return [withoutChildDefault, parentCalls, body.innerHTML].join('|');
  )JS"),
            "TypeError|0|CHILD_ISO:ok");

  // Non-TT isolated worlds and the main world are unaffected.
  EXPECT_EQ(Eval(kWorldId3, R"JS(
    const body = document.getElementById('f').contentDocument.body;
    body.innerHTML = '<b>iso-raw</b>';
    return body.innerHTML;
  )JS"),
            "<b>iso-raw</b>");

  test::RunPendingTasks();
  EXPECT_FALSE(child_window->RequireTrustedTypes());
  EXPECT_EQ(Eval(kMainWorld, R"JS(
    const f = document.getElementById('f');
    f.contentDocument.body.innerHTML = '<span>main</span>';
    return [f.contentDocument.body.innerHTML, window.__childMainCalls,
            window.__parentViolations, window.__childViolations].join('|');
  )JS"),
            "<span>main</span>|0|0|0");
}

// A `trusted-types` directive without `require-trusted-types-for` restricts
// `trustedTypes.createPolicy()` in that isolated world without setting the
// `MayRequireTrustedTypes()` hint or blocking raw-string sinks, `eval`, or
// `javascript:` URLs (and does not leak violations or inherit host-page
// enforcement).
TEST_F(IsolatedWorldTrustedTypesTest,
       TrustedTypesDirectiveWithoutRequireTrustedTypesFor) {
  LoadPage();
  Eval(kMainWorld, R"JS(
    window.__violations = 0;
    document.addEventListener('securitypolicyviolation',
                              () => window.__violations++);
  )JS");
  SetWorldCSP(kWorldId1, "trusted-types allowed;");
  SetWorldCSP(kWorldId2, "trusted-types 'none';");

  DOMWrapperWorld& world1 = IsolatedWorld(kWorldId1);
  DOMWrapperWorld& world2 = IsolatedWorld(kWorldId2);
  EXPECT_FALSE(IsolatedWorldCSP::Get().MayRequireTrustedTypes());
  EXPECT_FALSE(Window().RequireTrustedTypesForWorld(world1));
  EXPECT_FALSE(Window().RequireTrustedTypesForWorld(world2));

  EXPECT_EQ(Eval(kWorldId1, R"JS(
    const d = document.getElementById('d');
    d.innerHTML = '<b>raw</b>';
    const s = document.createElement('script');
    s.text = '1+1';
    s.src = 'https://example.com/a.js';
    clearTimeout(setTimeout('void 0', 0));
    const p = trustedTypes.createPolicy('allowed', {createHTML: x => x});
    return [d.innerHTML, eval('2+3'), p.name,
            catchName(() => trustedTypes.createPolicy('allowed', {})),
            catchName(() => trustedTypes.createPolicy('other', {})),
            catchName(() => trustedTypes.createPolicy('default', {}))]
        .join('|');
  )JS"),
            "<b>raw</b>|5|allowed|TypeError|TypeError|TypeError");
  EXPECT_EQ(CheckJsUrl(&world1, "javascript:1+1"), "1+1");

  EXPECT_EQ(Eval(kWorldId2, R"JS(
    const d = document.getElementById('d');
    d.innerHTML = '<i>ok</i>';
    return [d.innerHTML, eval('4+5'),
            catchName(() => trustedTypes.createPolicy('any', {})),
            catchName(() => trustedTypes.createPolicy('default', {}))]
        .join('|');
  )JS"),
            "<i>ok</i>|9|TypeError|TypeError");
  EXPECT_EQ(CheckJsUrl(&world2, "javascript:2+2"), "2+2");

  test::RunPendingTasks();
  EXPECT_FALSE(IsolatedWorldCSP::Get().MayRequireTrustedTypes());
  EXPECT_EQ(Eval(kMainWorld, R"JS(
    const p = trustedTypes.createPolicy('other', {});
    return window.__violations + '|' + p.name;
  )JS"),
            "0|other");

  // Even if the host page requires Trusted Types, an isolated world with only
  // `trusted-types` still does not require Trusted Types for sinks, while the
  // main world does.
  AddCSP(Window().GetContentSecurityPolicy(),
         "require-trusted-types-for 'script';",
         ContentSecurityPolicyType::kEnforce, *Window().GetSecurityOrigin());
  EXPECT_TRUE(Window().RequireTrustedTypes());
  EXPECT_FALSE(Window().RequireTrustedTypesForWorld(world1));
  EXPECT_EQ(Eval(kWorldId1, R"JS(
    const d = document.getElementById('d');
    d.innerHTML = '<span>still-raw</span>';
    return d.innerHTML;
  )JS"),
            "<span>still-raw</span>");
  EXPECT_EQ(CheckJsUrl(&world1, "javascript:3+3"), "3+3");
  EXPECT_EQ(Eval(kMainWorld, R"JS(
    return catchName(() => { document.getElementById('d').innerHTML = 'x'; });
  )JS"),
            "TypeError");
}

// When an isolated world's `default` policy returns `null`, enforcing sinks,
// `eval`, DOM `<script>` text-node mutations, and `javascript:` URLs are all
// rejected without falling back to the main world's `default` policy or firing
// host-page violation events.
TEST_F(IsolatedWorldTrustedTypesTest,
       IsolatedDefaultPolicyReturningNullRejects) {
  LoadPage("<!DOCTYPE html><body><div id='d'>orig</div></body>");
  SetWorldCSP(kWorldId1,
              "require-trusted-types-for 'script'; trusted-types default;");
  InstallMainDefaultPolicy();
  Eval(kMainWorld, R"JS(
    window.__violations = 0;
    document.addEventListener('securitypolicyviolation',
                              () => window.__violations++);
  )JS");

  EXPECT_EQ(Eval(kWorldId1, R"JS(
    let calls = 0;
    trustedTypes.createPolicy('default', {
      createHTML: () => { calls++; return null; },
      createScript: () => { calls++; return null; },
      createScriptURL: () => { calls++; return null; },
    });
    window.__readCalls = () => calls;
    const d = document.getElementById('d');
    const s = document.createElement('script');
    const results = [
      catchName(() => { d.innerHTML = '<b>x</b>'; }),
      catchName(() => { s.text = '1+1'; }),
      catchName(() => { s.src = 'https://example.com/a.js'; }),
      catchName(() => setTimeout('1+1', 0)),
      catchName(() => eval('1+1')),
    ];
    const ds = document.createElement('script');
    ds.appendChild(document.createTextNode('window.__rejectedDom = 1'));
    document.body.appendChild(ds);
    return [...results, d.innerHTML, calls].join('|');
  )JS"),
            "TypeError|TypeError|TypeError|TypeError|EvalError|orig|6");
  EXPECT_TRUE(CheckJsUrl(&IsolatedWorld(kWorldId1), "javascript:1+1").IsNull());
  EXPECT_EQ(Eval(kWorldId1, "return String(window.__readCalls());"), "7");

  test::RunPendingTasks();
  EXPECT_EQ(Eval(kMainWorld, R"JS(
    return [window.__mainCalls, window.__rejectedDom, window.__violations]
        .join('|');
  )JS"),
            "0||0");
}

}  // namespace
}  // namespace blink
