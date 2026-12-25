// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"

#include <algorithm>
#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_node.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "v8/include/v8.h"

namespace blink {

// An inspector protocol test cannot cover a destroyed world: CDP cannot
// evaluate in a destroyed context. These tests run script directly in the
// v8::Context.
class SandboxWorldContextTest : public PageTestBase {
 protected:
  // Runs `source` in `context` and returns the result as a string. Returns
  // "exception: <message>" if the script throws.
  String Run(v8::Local<v8::Context> context, const char* source) {
    v8::Isolate* isolate = v8::Isolate::GetCurrent();
    v8::HandleScope handle_scope(isolate);
    v8::Context::Scope context_scope(context);
    v8::MicrotasksScope microtasks_scope(
        context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::TryCatch try_catch(isolate);
    v8::Local<v8::Value> result;
    v8::Local<v8::Script> script;
    if (!v8::Script::Compile(context, V8String(isolate, source))
             .ToLocal(&script) ||
        !script->Run(context).ToLocal(&result)) {
      v8::Local<v8::Message> message = try_catch.Message();
      return StrCat(
          {"exception: ", message.IsEmpty()
                              ? String("unknown")
                              : ToCoreString(isolate, message->Get())});
    }
    v8::Local<v8::String> string;
    if (!result->ToString(context).ToLocal(&string)) {
      return "exception: toString failed";
    }
    return ToCoreString(isolate, string);
  }
};

// Returns the sorted names of the own string-keyed properties of the global
// object of `context`. The list includes non-enumerable properties.
std::vector<std::string> GlobalPropertyNames(v8::Local<v8::Context> context) {
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  v8::Context::Scope context_scope(context);
  v8::Local<v8::Array> names =
      context->Global()
          ->GetPropertyNames(context, v8::KeyCollectionMode::kOwnOnly,
                             static_cast<v8::PropertyFilter>(
                                 v8::ALL_PROPERTIES | v8::SKIP_SYMBOLS),
                             v8::IndexFilter::kIncludeIndices,
                             v8::KeyConversionMode::kConvertToString)
          .ToLocalChecked();
  std::vector<std::string> result;
  for (uint32_t i = 0; i < names->Length(); ++i) {
    v8::Local<v8::Value> name = names->Get(context, i).ToLocalChecked();
    result.push_back(ToCoreString(isolate, name.As<v8::String>()).Utf8());
  }
  std::sort(result.begin(), result.end());
  return result;
}

// Calls each accessor and each method of the SandboxWorldNode prototype on a
// saved node. The script finds the members by reflection, so the test also
// covers members that are added later. Returns "<count>:<failures>".
const char kCallEachMember[] = R"JS(
  (function() {
    const proto = globalThis.savedPrototype;
    const failures = [];
    let count = 0;
    for (const name of Object.getOwnPropertyNames(proto)) {
      const descriptor = Object.getOwnPropertyDescriptor(proto, name);
      const member = descriptor.get ||
          (typeof descriptor.value === 'function' ? descriptor.value : null);
      if (!member) {
        continue;
      }
      count++;
      try {
        if (name === 'elementFromPoint' || name === 'elementsFromPoint') {
          member.call(globalThis.saved, 0, 0);
        } else if (name === 'contains') {
          member.call(globalThis.saved, null);
        } else if (name === 'checkVisibility') {
          member.call(globalThis.saved);
        } else {
          member.call(globalThis.saved, 'div');
        }
        failures.push(name + ' did not throw');
      } catch (e) {
        const expected = e instanceof TypeError &&
            e.message.includes('The sandbox world is destroyed.');
        if (!expected) {
          failures.push(name + ' threw ' + e);
        }
      }
    }
    return count + ':' + failures.join(', ');
  })()
)JS";

TEST_F(SandboxWorldContextTest, MembersWorkWhileWorldIsAlive) {
  SetBodyInnerHTML("<div id='target' data-x='1'>text</div>");
  SandboxWorldContext* sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  ASSERT_TRUE(sandbox_context->IsAlive());

  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("DIV:1:text",
            Run(context,
                "const node = document.querySelector('#target');"
                "node.nodeName + ':' + node.getAttribute('data-x') + ':' +"
                "    node.textContent"));
  EXPECT_EQ("true:true:undefined:undefined:undefined:undefined",
            Run(context,
                "(window === globalThis) + ':' + (self === globalThis) + ':' +"
                "    typeof WebAssembly + ':' +"
                "    typeof fetch + ':' + typeof XMLHttpRequest + ':' +"
                "    typeof Node"));
}

TEST_F(SandboxWorldContextTest, MembersThrowAfterWorldIsDestroyed) {
  SetBodyInnerHTML("<div id='target' data-x='1'>text</div>");
  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);

  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  // This handle keeps the context alive after the world is destroyed. Script
  // of the world can do the same with a pending promise reaction.
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("saved",
            Run(context,
                "globalThis.saved = document.querySelector('#target');"
                "globalThis.savedPrototype = Object.getPrototypeOf(saved);"
                "'saved'"));
  // While the world is alive, no member throws the destroyed-world error.
  // Each member is then reported as "did not throw". The count of members is
  // the text before the colon.
  String alive_result = Run(context, kCallEachMember);
  auto colon = alive_result.find(':');
  ASSERT_NE(String::npos, colon) << alive_result;
  String member_count = alive_result.substr(0, colon);
  EXPECT_NE("0", member_count);
  EXPECT_FALSE(alive_result.contains("threw")) << alive_result;

  // A cross-origin navigation destroys the window of the world.
  NavigateTo(KURL("https://other.example/"));
  ASSERT_FALSE(sandbox_context->IsAlive());

  // Each member throws. A member without the check fails this expectation.
  // The count must be the same as before, so the script found each member.
  EXPECT_EQ(StrCat({member_count, ":"}), Run(context, kCallEachMember));
  EXPECT_EQ(
      "TypeError: Failed to execute 'checkVisibility' on 'SandboxWorldNode': "
      "The sandbox world is destroyed.",
      Run(context,
          "try { saved.checkVisibility({checkOpacity: true}); 'no error' }"
          " catch (e) { e }"));
  EXPECT_EQ("TypeError: The sandbox world is destroyed.",
            Run(context, "try { document; 'no error' } catch (e) { e }"));
  // After destruction, accessing window, self, or unresolved globals also
  // throws the destroyed-world error.
  EXPECT_EQ("TypeError: The sandbox world is destroyed.",
            Run(context, "try { window; 'no error' } catch (e) { e }"));
  EXPECT_EQ("TypeError: The sandbox world is destroyed.",
            Run(context, "try { self; 'no error' } catch (e) { e }"));
  for (const char* expr : {
           "location",
           "innerWidth",
           "innerHeight",
           "scrollX",
           "scrollY",
           "pageXOffset",
           "pageYOffset",
           "devicePixelRatio",
           "visualViewport",
       }) {
    EXPECT_EQ(
        "TypeError: The sandbox world is destroyed.",
        Run(context, StrCat({"try { ", expr, "; 'no error' } catch (e) { e }"})
                         .Utf8()
                         .c_str()))
        << expr;
  }
  EXPECT_EQ(
      "TypeError: Failed to read a named property 'unresolvedGlobal' from "
      "'Object': The sandbox world is destroyed.",
      Run(context, "try { unresolvedGlobal; 'no error' } catch (e) { e }"));
}

// The global object of a sandbox world has the properties of a plain V8
// context, without `WebAssembly` and with `document`. The test compares with a
// plain context and has no fixed list, so a V8 change that adds or removes a
// built-in does not break the test. A change that gives a sandbox world a
// different extra global breaks the test.
TEST_F(SandboxWorldContextTest, GlobalsMatchPlainV8Context) {
  SandboxWorldContext* sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);

  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  std::vector<std::string> expected =
      GlobalPropertyNames(v8::Context::New(isolate));
  ASSERT_FALSE(expected.empty());
  auto web_assembly = std::ranges::find(expected, "WebAssembly");
  ASSERT_NE(expected.end(), web_assembly);
  expected.erase(web_assembly);
  ASSERT_EQ(expected.end(), std::ranges::find(expected, "document"));
  expected.push_back("devicePixelRatio");
  expected.push_back("document");
  expected.push_back("getComputedStyle");
  expected.push_back("innerHeight");
  expected.push_back("innerWidth");
  expected.push_back("location");
  expected.push_back("pageXOffset");
  expected.push_back("pageYOffset");
  expected.push_back("scrollX");
  expected.push_back("scrollY");
  expected.push_back("self");
  expected.push_back("visualViewport");
  expected.push_back("window");
  std::sort(expected.begin(), expected.end());

  EXPECT_EQ(expected, GlobalPropertyNames(
                          sandbox_context->GetScriptState()->GetContext()));
}

// A destroyed world drops its node references. A retained wrapper then does
// not keep a node alive that is no longer in the document.
TEST_F(SandboxWorldContextTest, DestroyedWorldDropsNodes) {
  SetBodyInnerHTML("<div id='target'>text</div>");
  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  WeakPersistent<Element> target =
      GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);

  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();
  // The global object of the sandbox world retains the wrapper.
  EXPECT_EQ("saved", Run(context,
                         "globalThis.saved = document.querySelector('#target');"
                         "'saved'"));

  // Only the wrapper refers to the node after this point.
  target->remove();
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
  ASSERT_TRUE(target);

  NavigateTo(KURL("https://other.example/"));
  ASSERT_FALSE(sandbox_context->IsAlive());
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);

  EXPECT_FALSE(target);
  // The wrapper is still reachable from the global object.
  EXPECT_EQ("object", Run(context, "typeof saved"));
}

TEST_F(SandboxWorldContextTest, SandboxWorldNodeDomAndLayoutPrimitives) {
  SetBodyInnerHTML(
      "<style>"
      "  #box { display: block; width: 120px; height: 40px; }"
      "</style>"
      "<section id='outer' class='card primary'>"
      "  text-node"
      "  <div id='box' class='inner active'><span>hi</span></div>"
      "</section>"
      "<div id='host'></div>"
      "<input id='name' value='initial'>"
      "<input id='secret' type='password' value='hunter2'>"
      "<input id='cb' type='checkbox' checked>"
      "<input id='radio' type='radio' checked>"
      "<textarea id='bio'>notes</textarea>"
      "<select id='plan'><option value='free'>Free</option>"
      "<option value='pro' selected>Pro</option></select>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    document.getElementById('name').value = 'Ada';
    document.getElementById('bio').value = 'edited';
    const host = document.getElementById('host');
    host.attachShadow({mode: 'closed'}).innerHTML = '<span>shadow</span>';
    'setup';
  )JS"));

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ(
      "box:inner active:DIV:true:1:DIV:true:true:false:TypeError:TypeError:"
      "shadow:Ada:null:null:null:true:true:null:edited:pro:true:true:"
      "120:40:true:true:true:true",
      Run(context, R"JS(
    const outer = document.querySelector('#outer');
    const box = document.querySelector('#box');
    const span = document.querySelector('span');
    const secret = document.querySelector('#secret');
    const rect = box.getBoundingClientRect();
    let closestErr = 'none';
    try { box.closest('!!!'); } catch (e) { closestErr = e.name; }
    let matchesErr = 'none';
    try { box.matches('!!!'); } catch (e) { matchesErr = e.name; }
    [
      box.id,
      box.className,
      box.tagName,
      Object.isFrozen(outer.children),
      outer.children.length,
      outer.children[0].tagName,
      span.closest('.card') === outer,
      box.matches('div.inner.active'),
      box.matches('section'),
      closestErr,
      matchesErr,
      document.querySelector('#host').shadowRoot.textContent,
      document.querySelector('#name').value,
      String(secret.value),
      String(secret.getAttribute('value')),
      String(secret.getAttribute('VALUE')),
      document.querySelector('#cb').checked,
      document.querySelector('#radio').checked,
      String(document.querySelector('#name').checked),
      document.querySelector('#bio').value,
      document.querySelector('#plan').value,
      Object.getPrototypeOf(rect) === Object.prototype,
      Object.isFrozen(rect),
      rect.width,
      rect.height,
      rect.left === rect.x,
      rect.top === rect.y,
      rect.right === rect.x + rect.width,
      rect.bottom === rect.y + rect.height,
    ].join(':');
  )JS"));

  // Non-element nodes (document and text nodes) return null/empty/false for
  // element-only members.
  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      const text = document.querySelector('#outer').firstChild;
      return String(
        document.tagName === null &&
        document.id === '' &&
        document.className === '' &&
        document.shadowRoot === null &&
        document.children.length === 1 &&
        document.value === null &&
        document.checked === null &&
        document.closest('div') === null &&
        document.matches('div') === false &&
        document.getBoundingClientRect() === null &&
        document.dataset === null &&
        document.body === document.querySelector('body') &&
        document.body.tagName === 'BODY' &&
        document.body.body === null &&
        text.nodeType === 3 &&
        text.tagName === null &&
        text.id === '' &&
        text.className === '' &&
        text.shadowRoot === null &&
        text.children.length === 0 &&
        text.value === null &&
        text.checked === null &&
        text.closest('div') === null &&
        text.matches('div') === false &&
        text.getBoundingClientRect() === null &&
        text.body === null &&
        text.dataset === null
      );
    })();
  )JS"));
}

TEST_F(SandboxWorldContextTest, SandboxWorldNodeBodyAndDatasetReadOnly) {
  SetBodyInnerHTML(R"HTML(
    <div id='item' data-foo='bar' data-foo-bar='baz' data-a-1='num'
         data-a--b='dash' data-empty='' data-__proto__='safe'></div>
  )HTML");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  EXPECT_EQ("setup", Run(main_context, R"JS(
    document.body.setAttribute('data-theme', 'dark');
    document.body.setAttribute('data-page-id', 'checkout');
    const item = document.getElementById('item');
    item.setAttributeNS('https://example.com/ns', 'data-ns-key', 'ignored');
    item.setAttributeNS(null, 'data-BadUpper', 'ignored');
    'setup';
  )JS"));

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      'use strict';
      const throwsTypeError = fn => {
        try { fn(); return false; } catch (e) { return e.name === 'TypeError'; }
      };
      const body = document.body;
      const bodyDs = body.dataset;
      const item = document.querySelector('#item');
      const ds = item.dataset;
      return String(
        body === document.querySelector('body') &&
        body.tagName === 'BODY' &&
        body.body === null &&
        bodyDs.theme === 'dark' &&
        bodyDs.pageId === 'checkout' &&
        Object.isFrozen(bodyDs) &&
        Object.getPrototypeOf(bodyDs) === Object.prototype &&
        Object.isFrozen(ds) &&
        Object.getPrototypeOf(ds) === Object.prototype &&
        ds.foo === 'bar' &&
        ds.fooBar === 'baz' &&
        ds['a-1'] === 'num' &&
        ds['a-B'] === 'dash' &&
        ds.empty === '' &&
        ds['__proto__'] === 'safe' &&
        !('nsKey' in ds) &&
        !('BadUpper' in ds) &&
        !('badUpper' in ds) &&
        Object.keys(ds).sort().join(',') ===
            '__proto__,a-1,a-B,empty,foo,fooBar' &&
        JSON.parse(JSON.stringify(bodyDs)).pageId === 'checkout' &&
        throwsTypeError(() => { bodyDs.theme = 'light'; }) &&
        throwsTypeError(() => { delete bodyDs.theme; }) &&
        throwsTypeError(() => { ds.added = 'x'; }) &&
        document.dataset === null
      );
    })();
  )JS"));

  // Main-world data-* attributes remain untouched.
  EXPECT_EQ("dark:bar", Run(main_context, R"JS(
        document.body.getAttribute('data-theme') + ':' +
            document.getElementById('item').getAttribute('data-foo')
      )JS"));

  // Removing <body> makes document.body return null.
  EXPECT_EQ("removed", Run(main_context, "document.body.remove(); 'removed';"));
  EXPECT_EQ("true", Run(context, "String(document.body === null)"));
}

TEST_F(SandboxWorldContextTest, SandboxWorldGlobalLocationAndViewport) {
  NavigateTo(
      KURL("https://user:secret@example.test:8443/path/to/page?a=1&b=2#sec"));
  SetBodyInnerHTML("<div style='width: 2000px; height: 2000px'></div>");
  UpdateAllLifecyclePhasesForTest();

  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("scrolled", Run(main_context, R"JS(
    window.scrollTo(40, 80);
    'scrolled';
  )JS"));
  UpdateAllLifecyclePhasesForTest();

  String main_metrics = Run(main_context, R"JS(
    [
      window.innerWidth,
      window.innerHeight,
      window.scrollX,
      window.scrollY,
      window.pageXOffset,
      window.pageYOffset,
      window.devicePixelRatio,
      window.visualViewport.offsetLeft,
      window.visualViewport.offsetTop,
      window.visualViewport.pageLeft,
      window.visualViewport.pageTop,
      window.visualViewport.width,
      window.visualViewport.height,
      window.visualViewport.scale,
    ].join(':')
  )JS");

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("", Run(context, R"JS(
    (() => {
      'use strict';
      const throwsTypeError = fn => {
        try { fn(); return false; } catch (e) { return e.name === 'TypeError'; }
      };
      const loc = window.location;
      const vv = window.visualViewport;
      const checks = [
        ['locFrozen', Object.isFrozen(loc)],
        ['locProto', Object.getPrototypeOf(loc) === Object.prototype],
        ['locFresh', window.location !== loc],
        ['href', loc.href === 'https://example.test:8443/path/to/page?a=1&b=2#sec'],
        ['origin', loc.origin === 'https://example.test:8443'],
        ['protocol', loc.protocol === 'https:'],
        ['host', loc.host === 'example.test:8443'],
        ['hostname', loc.hostname === 'example.test'],
        ['port', loc.port === '8443'],
        ['pathname', loc.pathname === '/path/to/page'],
        ['search', loc.search === '?a=1&b=2'],
        ['hash', loc.hash === '#sec'],
        ['locHrefWrite', throwsTypeError(() => { loc.href = 'https://evil.test/'; })],
        ['windowLocWrite', throwsTypeError(() => { window.location = 'https://evil.test/'; })],
        ['scrollNonZero', window.scrollX === 40 && window.scrollY === 80],
        ['pageOffsets', window.pageXOffset === window.scrollX &&
                        window.pageYOffset === window.scrollY],
        ['dprPositive', window.devicePixelRatio > 0],
        ['vvNotNull', vv !== null],
        ['vvFrozen', Object.isFrozen(vv)],
        ['vvProto', Object.getPrototypeOf(vv) === Object.prototype],
        ['vvFresh', window.visualViewport !== vv],
        ['vvWrite', throwsTypeError(() => { vv.scale = 2; })],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));

  EXPECT_EQ(main_metrics, Run(context, R"JS(
    [
      window.innerWidth,
      window.innerHeight,
      window.scrollX,
      window.scrollY,
      window.pageXOffset,
      window.pageYOffset,
      window.devicePixelRatio,
      window.visualViewport.offsetLeft,
      window.visualViewport.offsetTop,
      window.visualViewport.pageLeft,
      window.visualViewport.pageTop,
      window.visualViewport.width,
      window.visualViewport.height,
      window.visualViewport.scale,
    ].join(':')
  )JS"));

  // Same-document URL updates (pushState / hash) are reflected on next read.
  EXPECT_EQ("pushed", Run(main_context, R"JS(
    history.pushState(null, '', '/next?x=9#end');
    'pushed';
  )JS"));
  EXPECT_EQ("https://example.test:8443/next?x=9#end:/next:?x=9:#end",
            Run(context,
                "location.href + ':' + location.pathname + ':' + "
                "location.search + ':' + location.hash"));

  // Default port omits the port string.
  NavigateTo(KURL("https://example.test/default-port"));
  Persistent<SandboxWorldContext> default_port_context =
      SandboxWorldContext::Create(GetFrame(), "default port");
  ASSERT_TRUE(default_port_context);
  EXPECT_EQ("https://example.test/default-port:example.test:",
            Run(default_port_context->GetScriptState()->GetContext(),
                "location.href + ':' + location.host + ':' + location.port"));
}

TEST_F(SandboxWorldContextTest, SandboxWorldNodeDocumentAndTreeScopeApis) {
  NavigateTo(KURL("https://example.test/doc?q=1#top"));
  SetBodyInnerHTML(R"HTML(
    <style>
      #box { position: fixed; left: 10px; top: 10px; width: 80px; height: 40px; }
      #host { position: fixed; left: 120px; top: 10px; width: 80px; height: 40px; }
    </style>
    <div id='box'>hello</div>
    <input id='inp' type='text'>
    <div id='host'></div>
  )HTML");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    const host = document.getElementById('host');
    const sr = host.attachShadow({mode: 'closed'});
    sr.innerHTML =
        '<div id="inner" style="width:80px;height:40px">' +
        '<input id="sinp" type="text"></div>';
    document.getElementById('inp').focus();
    'setup';
  )JS"));
  UpdateAllLifecyclePhasesForTest();

  String main_doc_state = Run(main_context, R"JS(
    JSON.stringify([
      document.scrollingElement ? document.scrollingElement.tagName : null,
      document.readyState,
      document.referrer,
      document.visibilityState,
      document.hidden,
    ])
  )JS");

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  // Unset document.title returns '' (not null).
  EXPECT_EQ("", Run(context, "document.title"));
  EXPECT_EQ("titled",
            Run(main_context, "document.title = 'Sandbox Title'; 'titled';"));

  EXPECT_EQ(main_doc_state, Run(context, R"JS(
    JSON.stringify([
      document.scrollingElement ? document.scrollingElement.tagName : null,
      document.readyState,
      document.referrer,
      document.visibilityState,
      document.hidden,
    ])
  )JS"));

  EXPECT_EQ("", Run(context, R"JS(
    (() => {
      'use strict';
      const throwsTypeError = fn => {
        try { fn(); return false; } catch (e) { return e.name === 'TypeError'; }
      };
      const box = document.getElementById('box');
      const inp = document.getElementById('inp');
      const host = document.getElementById('host');
      const shadow = host.shadowRoot;
      const inner = shadow.getElementById('inner');
      const docLoc = document.location;
      const hit = document.elementFromPoint(20, 20);
      const hits = document.elementsFromPoint(20, 20);
      const shadowHit = shadow.elementFromPoint(130, 20);
      const shadowHits = shadow.elementsFromPoint(130, 20);
      const checks = [
        ['documentElement', document.documentElement === document.querySelector('html')],
        ['head', document.head === document.querySelector('head')],
        ['URL', document.URL === 'https://example.test/doc?q=1#top'],
        ['title', document.title === 'Sandbox Title'],
        ['locationFrozen', Object.isFrozen(docLoc)],
        ['locationProto', Object.getPrototypeOf(docLoc) === Object.prototype],
        ['locationFresh', document.location !== docLoc && docLoc !== window.location],
        ['locationHref', docLoc.href === window.location.href],
        ['locationNoNav', !('assign' in docLoc) && !('replace' in docLoc) && !('reload' in docLoc)],
        ['locationWrite', throwsTypeError(() => { document.location = 'https://evil.test/'; }) &&
                          throwsTypeError(() => { docLoc.href = 'https://evil.test/'; })],
        ['activeElement', document.activeElement === inp],
        ['shadowActiveOutside', shadow.activeElement === null],
        ['getElementById', box === document.querySelector('#box')],
        ['getElementByIdMissing', document.getElementById('missing') === null],
        ['getElementByIdEmpty', document.getElementById('') === null],
        ['shadowGetElementById', inner.tagName === 'DIV'],
        ['elementFromPoint', hit === box],
        ['elementsFromPointOrder', hits.length > 0 && hits[0] === box],
        ['elementFromPointRetarget', document.elementFromPoint(130, 20) === host],
        ['shadowElementFromPoint', shadowHit === inner || shadowHit === shadow.getElementById('sinp')],
        ['shadowElementsFromPoint', shadowHits.includes(inner)],
        ['outOfBounds', document.elementFromPoint(-100, -100) === null &&
                        document.elementsFromPoint(-100, -100).length === 0],
        ['nonFiniteThrows', throwsTypeError(() => document.elementFromPoint(NaN, 0)) &&
                            throwsTypeError(() => document.elementsFromPoint(Infinity, 0))],
        ['shadowNonDocNulls',
         shadow.documentElement === null &&
         shadow.head === null &&
         shadow.scrollingElement === null &&
         shadow.URL === null &&
         shadow.title === null &&
         shadow.readyState === null &&
         shadow.referrer === null &&
         shadow.visibilityState === null &&
         shadow.hidden === null &&
         shadow.location === null],
        ['elemTitle', box.title === ''],
        ['textTitle', box.firstChild.title === null],
        ['nonDocNulls',
         box.documentElement === null &&
         box.head === null &&
         box.scrollingElement === null &&
         box.URL === null &&
         box.readyState === null &&
         box.referrer === null &&
         box.visibilityState === null &&
         box.hidden === null &&
         box.location === null &&
         box.activeElement === null &&
         box.getElementById('box') === null &&
         box.elementFromPoint(20, 20) === null &&
         box.elementsFromPoint(20, 20).length === 0],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));

  // Focusing inside a shadow root reports host on document.activeElement and
  // the inner input on shadow.activeElement.
  GetDocument()
      .getElementById(AtomicString("host"))
      ->AuthorShadowRoot()
      ->getElementById(AtomicString("sinp"))
      ->Focus();
  EXPECT_EQ("true:true", Run(context, R"JS(
    const host = document.getElementById('host');
    const shadow = host.shadowRoot;
    (document.activeElement === host) + ':' +
        (shadow.activeElement === shadow.getElementById('sinp'))
  )JS"));

  // Removing <head> makes document.head return null.
  EXPECT_EQ("removed", Run(main_context, "document.head.remove(); 'removed';"));
  EXPECT_EQ("true", Run(context, "String(document.head === null)"));
}

// Verifies read-only traversal, innerText, shadow DOM, and query APIs on
// SandboxWorldNode, including content-visibility:hidden, password inputs,
// closed and UA shadow roots, uppercase HTML tag names via createElementNS,
// quirks-mode class matching, detached subtrees, and cross-world contains().
TEST_F(SandboxWorldContextTest, SandboxWorldNodeTraversalInnerTextAndShadow) {
  SetBodyInnerHTML(R"HTML(
    <div id='wrap'>
      text-before
      <span id='first' class='item alpha'>visible</span>
      <span id='hidden' class='item' style='display:none'>secret</span>
      <p id='last' class='item alpha beta'>end</p>
    </div>
    <div id='locked' style='content-visibility:hidden'>locked-text</div>
    <div id='empty'></div>
    <input id='pw' type='password' value='hunter2'>
    <svg id='svg'><linearGradient id='grad'></linearGradient></svg>
    <div id='host'>slotted-text<!-- c --><em id='slotted'>el</em></div>
    <slot id='lightSlot'></slot>
    <details id='details'><summary id='summary'>toggle</summary>body</details>
  )HTML");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    // Attach a closed shadow root with a slot to test slot assignment APIs.
    const host = document.getElementById('host');
    host.attachShadow({mode: 'closed'}).innerHTML =
        '<slot id="s" class="x"></slot>';
    // Create an uppercase XHTML element to verify case-sensitive tag matching.
    const upper = document.createElementNS('http://www.w3.org/1999/xhtml', 'DIV');
    upper.id = 'upperNs';
    document.getElementById('wrap').appendChild(upper);
    'setup';
  )JS"));
  UpdateAllLifecyclePhasesForTest();

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  Persistent<SandboxWorldContext> other_context =
      SandboxWorldContext::Create(GetFrame(), "other world");
  ASSERT_TRUE(other_context);

  EXPECT_EQ("", Run(context, R"JS(
    (() => {
      const wrap = document.getElementById('wrap');
      const text = wrap.firstChild;
      const first = document.getElementById('first');
      const hidden = document.getElementById('hidden');
      const last = document.getElementById('last');
      const upperNs = document.getElementById('upperNs');
      const host = document.getElementById('host');
      const slotted = document.getElementById('slotted');
      const slottedText = host.firstChild;
      const shadow = host.shadowRoot;
      const slot = shadow.getElementById('s');
      const checks = [
        ['innerTextExcludesHidden',
         wrap.innerText.includes('visible') &&
         !wrap.innerText.includes('secret') &&
         wrap.innerText.includes('end')],
        ['innerTextLocked', document.getElementById('locked').innerText === ''],
        ['innerTextEmpty', document.getElementById('empty').innerText === ''],
        ['innerTextPassword', document.getElementById('pw').innerText === ''],
        ['innerTextSvg', document.getElementById('svg').innerText === null],
        ['innerTextText', text.innerText === null],
        ['nonElementInnerText', document.innerText === null],
        ['parentElement', first.parentElement === wrap],
        ['docElemParentElement', document.documentElement.parentElement === null],
        ['slotParentElement', slot.parentElement === null],
        ['docParentElement', document.parentElement === null],
        ['firstElementChild', wrap.firstElementChild === first],
        ['lastElementChild', wrap.lastElementChild === upperNs],
        ['nextElementSibling', first.nextElementSibling === hidden],
        ['previousElementSibling', last.previousElementSibling === hidden],
        ['childElementCount', wrap.childElementCount === 4],
        ['textChildMetrics', text.firstElementChild === null &&
                             text.lastElementChild === null &&
                             text.childElementCount === 0 &&
                             text.getElementsByTagName('*').length === 0 &&
                             text.getElementsByClassName('item').length === 0],
        ['isConnected', first.isConnected === true],
        ['containsTrue', wrap.contains(first) === true],
        ['containsSelf', wrap.contains(wrap) === true],
        ['containsFalse', first.contains(wrap) === false],
        ['containsNull', wrap.contains(null) === false],
        ['hostDoesNotContainSlot', host.contains(slot) === false],
        ['getRootNodeDoc', first.getRootNode() === document],
        ['getRootNodeShadow', slot.getRootNode() === shadow],
        ['shadowHost', shadow.host === host],
        ['nonShadowHost', host.host === null],
        ['assignedSlot', slotted.assignedSlot === slot],
        ['assignedSlotText', slottedText.assignedSlot === slot],
        ['unslottedNull', first.assignedSlot === null],
        ['uaAssignedSlotNull', document.getElementById('summary').assignedSlot === null],
        ['assignedNodes', slot.assignedNodes().length === 2 &&
                          slot.assignedNodes()[0] === slottedText &&
                          slot.assignedNodes()[1] === slotted],
        ['assignedElements', slot.assignedElements().length === 1 &&
                             slot.assignedElements()[0] === slotted],
        ['lightSlotEmpty', document.getElementById('lightSlot').assignedNodes().length === 0],
        ['nonSlotAssigned', first.assignedNodes().length === 0 &&
                            first.assignedElements().length === 0],
        ['getElementsByTagName', wrap.getElementsByTagName('span').length === 2],
        ['getElementsByTagNameUpper', wrap.getElementsByTagName('SPAN').length === 2],
        ['getElementsByTagNameStar', wrap.getElementsByTagName('*').length === 4],
        ['getElementsByTagNameSvgCase',
         document.getElementsByTagName('linearGradient').length === 1 &&
         document.getElementsByTagName('lineargradient').length === 0],
        ['getElementsByTagNameUpperNs',
         wrap.getElementsByTagName('div').length === 0 &&
         wrap.getElementsByTagName('DIV').length === 0],
        ['getElementsByTagNameShadow', shadow.getElementsByTagName('slot').length === 0],
        ['getElementsByClassName', wrap.getElementsByClassName('alpha item').length === 2],
        ['getElementsByClassNameStandardsCase', wrap.getElementsByClassName('ALPHA ITEM').length === 0],
        ['getElementsByClassNameEmpty', wrap.getElementsByClassName('').length === 0],
        ['getElementsByClassNameWhitespace', wrap.getElementsByClassName('   ').length === 0],
        ['getElementsByClassNameShadow', shadow.getElementsByClassName('x').length === 0],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));

  // In quirks mode, getElementsByClassName matches ASCII case-insensitively.
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  EXPECT_EQ("added", Run(main_context, R"JS(
    const q = document.createElement('div');
    q.className = 'QuirkClass';
    document.getElementById('wrap').appendChild(q);
    'added';
  )JS"));
  EXPECT_EQ("1", Run(context,
                     "String(document.getElementById('wrap')"
                     ".getElementsByClassName('QUIRKCLASS').length)"));

  // A detached node and its descendants return the detached subtree root from
  // getRootNode().
  EXPECT_EQ("saved",
            Run(context,
                "globalThis.detached = document.getElementById('first');"
                "'saved';"));
  EXPECT_EQ("removed",
            Run(main_context,
                "document.getElementById('first').remove(); 'removed';"));
  EXPECT_EQ("true", Run(context,
                        "String(detached.isConnected === false && "
                        "detached.getRootNode() === detached && "
                        "detached.firstChild.getRootNode() === detached)"));

  // contains() rejects a SandboxWorldNode belonging to a different world.
  DummyExceptionStateForTesting es;
  EXPECT_FALSE(
      sandbox_context->Wrap(GetDocument().documentElement())
          ->contains(other_context->Wrap(GetDocument().documentElement()), es));
  EXPECT_FALSE(es.HadException());
}

// Verifies frozen getClientRects() results adjusted for scroll, scroll/client/
// offset geometry, password-input scroll clamping to avoid leaking value length
// or caret offset, null offset* on non-HTML SVG elements, checkVisibility()
// options, and non-Element fallbacks.
TEST_F(SandboxWorldContextTest, SandboxWorldNodeLayoutScrollAndVisibility) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #scroller {
        position: absolute;
        left: 15px;
        top: 25px;
        overflow: scroll;
        width: 100px;
        height: 50px;
        border: 5px solid black;
      }
      #inner { width: 300px; height: 200px; }
      #wrap { width: 40px; }
      #none { display: none; }
      #zeroOpacity { opacity: 0; width: 20px; height: 20px; }
      #hiddenVis { visibility: hidden; width: 20px; height: 20px; }
      #pw { width: 30px; }
    </style>
    <div id='scroller'><div id='inner'></div></div>
    <div id='wrap'><span id='multi'>line1<br>line2</span></div>
    <div id='none'>gone</div>
    <div id='zeroOpacity'>transparent</div>
    <div id='hiddenVis'>invisible</div>
    <input id='pw' type='password' value='aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'>
    <svg id='svg' width='20' height='10'></svg>
    <div id='txtHost'>plain-text</div>
  )HTML");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    const scroller = document.getElementById('scroller');
    scroller.scrollTop = 25;
    scroller.scrollLeft = 30;
    const pw = document.getElementById('pw');
    pw.scrollLeft = 50;
    'setup';
  )JS"));
  UpdateAllLifecyclePhasesForTest();

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("", Run(context, R"JS(
    (() => {
      const scroller = document.getElementById('scroller');
      const inner = document.getElementById('inner');
      const multi = document.getElementById('multi');
      const none = document.getElementById('none');
      const zeroOpacity = document.getElementById('zeroOpacity');
      const hiddenVis = document.getElementById('hiddenVis');
      const pw = document.getElementById('pw');
      const svg = document.getElementById('svg');
      const text = document.getElementById('txtHost').firstChild;
      const rects = scroller.getClientRects();
      const r0 = rects.length > 0 ? rects[0] : null;
      const innerRects = inner.getClientRects();
      const multiRects = multi.getClientRects();
      const noneRects = none.getClientRects();
      const checks = [
        ['rectsFrozen', Object.isFrozen(rects)],
        ['rectsArrayProto', Object.getPrototypeOf(rects) === Array.prototype],
        ['rectsLength', rects.length === 1],
        ['rect0Frozen', r0 !== null && Object.isFrozen(r0)],
        ['rect0Proto', r0 !== null && Object.getPrototypeOf(r0) === Object.prototype],
        ['rect0Fields', r0 !== null &&
                        r0.x === 15 && r0.y === 25 &&
                        r0.left === 15 && r0.top === 25 &&
                        r0.width === 110 && r0.height === 60 &&
                        r0.right === 125 && r0.bottom === 85],
        ['innerRectScrolled', innerRects.length === 1 &&
                              innerRects[0].left === 15 + 5 - 30 &&
                              innerRects[0].top === 25 + 5 - 25],
        ['multiRects', Object.isFrozen(multiRects) && multiRects.length > 1],
        ['noneRectsEmpty', Object.isFrozen(noneRects) && noneRects.length === 0],
        ['docRectsEmpty', Object.isFrozen(document.getClientRects()) &&
                          document.getClientRects().length === 0],
        ['scrollWidth', scroller.scrollWidth >= 300],
        ['scrollHeight', scroller.scrollHeight >= 200],
        ['scrollTop', scroller.scrollTop === 25],
        ['scrollLeft', scroller.scrollLeft === 30],
        ['clientWidth', scroller.clientWidth > 0 && scroller.clientWidth <= 100],
        ['clientHeight', scroller.clientHeight > 0 && scroller.clientHeight <= 50],
        ['offsetWidth', scroller.offsetWidth === 110],
        ['offsetHeight', scroller.offsetHeight === 60],
        ['offsetTop', scroller.offsetTop === 25],
        ['offsetLeft', scroller.offsetLeft === 15],
        ['pwClamped', pw.scrollWidth === pw.clientWidth &&
                      pw.scrollHeight === pw.clientHeight &&
                      pw.scrollLeft === 0 &&
                      pw.scrollTop === 0],
        ['svgElementVsHtml', typeof svg.scrollWidth === 'number' &&
                             typeof svg.clientWidth === 'number' &&
                             svg.offsetWidth === null &&
                             svg.offsetHeight === null &&
                             svg.offsetTop === null &&
                             svg.offsetLeft === null],
        ['visible', scroller.checkVisibility() === true],
        ['displayNone', none.checkVisibility() === false],
        ['opacityDefault', zeroOpacity.checkVisibility() === true],
        ['opacityChecked', zeroOpacity.checkVisibility({checkOpacity: true}) === false],
        ['opacityProperty', zeroOpacity.checkVisibility({opacityProperty: true}) === false],
        ['visibilityDefault', hiddenVis.checkVisibility() === true],
        ['visibilityCSS', hiddenVis.checkVisibility({checkVisibilityCSS: true}) === false],
        ['visibilityProperty', hiddenVis.checkVisibility({visibilityProperty: true}) === false],
        ['contentVisibilityAuto', scroller.checkVisibility({contentVisibilityAuto: true}) === true],
        ['nonElementNulls',
         document.scrollWidth === null &&
         document.scrollHeight === null &&
         document.scrollTop === null &&
         document.scrollLeft === null &&
         document.clientWidth === null &&
         document.clientHeight === null &&
         document.offsetWidth === null &&
         document.offsetHeight === null &&
         document.offsetTop === null &&
         document.offsetLeft === null &&
         document.checkVisibility() === false &&
         text.scrollWidth === null &&
         text.offsetWidth === null &&
         text.getClientRects().length === 0 &&
         text.checkVisibility() === false],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));
}

// Verifies read-only form and element state properties on SandboxWorldNode,
// HTMLOptionElement.value, HTMLOutputElement.disabled exclusion, null/empty
// fallbacks, missing/empty/invalid URL attributes, live selection updates,
// SVG tabIndex/title, and HTMLBaseElement.href resolution.
TEST_F(SandboxWorldContextTest, SandboxWorldNodeFormAndElementState) {
  NavigateTo(KURL("https://example.test/dir/page.html"));
  SetBodyInnerHTML(R"HTML(
    <form id='frm' name='main_form'>
      <fieldset id='fs' disabled>
        <input id='email' type='email' name='user_email'
               placeholder='you@example.test'
               required readonly disabled tabindex='2' title='Email field'>
        <input id='bareInput' type='text'>
        <input id='imgInput' type='image' src='btn.png' alt='Go'>
        <textarea id='ta' name='bio' placeholder='Write here'
                  required readonly disabled>hello</textarea>
        <output id='out'></output>
        <output id='outDisabled' disabled></output>
      </fieldset>
      <select id='multi' name='tags' multiple>
        <optgroup id='grp' disabled>
          <option id='optA' value='a' selected>A</option>
        </optgroup>
        <option id='optB' value='b' disabled>B</option>
        <option id='optC' value='c' selected>C</option>
      </select>
      <select id='single'>
        <option id='sOpt1' value='one'>One</option>
        <option id='sOpt2' value='two' selected>Two</option>
        <option id='sOptText'>  Two   Words </option>
      </select>
      <select id='emptySel'></select>
      <button id='btn' type='submit' name='go'>Go</button>
    </form>
    <a id='link' href='/docs/intro' name='anchor_name'>Docs</a>
    <a id='linkMissing'>NoHref</a>
    <a id='linkEmpty' href=''>EmptyHref</a>
    <a id='linkInvalid' href='  http://[::1  '>BadHref</a>
    <area id='area' href='area.html' alt='Area'>
    <link id='cssLink' rel='stylesheet' href='style.css' disabled>
    <img id='pic' src='img/logo.png' alt='Logo'>
    <img id='barePic'>
    <img id='emptySrc' src=''>
    <img id='invalidSrc' src='http://[::1'>
    <iframe id='frame' name='subframe' src='child.html'></iframe>
    <meta id='meta' name='description' content='desc'>
    <script id='scr' src='app.js'></script>
    <video id='vid' src='v.mp4'><track id='trk' src='t.vtt'></video>
    <audio id='aud' src='a.mp3'><source id='srcEl' src='s.mp3'></audio>
    <embed id='emb' src='e.bin'>
    <svg id='svg' tabindex='0'></svg>
    <math id='math' tabindex='0'></math>
    <div id='plain'>plain</div>
  )HTML");

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("", Run(context, R"JS(
    (() => {
      const frm = document.getElementById('frm');
      const fs = document.getElementById('fs');
      const email = document.getElementById('email');
      const bareInput = document.getElementById('bareInput');
      const imgInput = document.getElementById('imgInput');
      const ta = document.getElementById('ta');
      const out = document.getElementById('out');
      const outDisabled = document.getElementById('outDisabled');
      const multi = document.getElementById('multi');
      const grp = document.getElementById('grp');
      const optA = document.getElementById('optA');
      const optB = document.getElementById('optB');
      const optC = document.getElementById('optC');
      const single = document.getElementById('single');
      const sOpt1 = document.getElementById('sOpt1');
      const sOpt2 = document.getElementById('sOpt2');
      const sOptText = document.getElementById('sOptText');
      const emptySel = document.getElementById('emptySel');
      const btn = document.getElementById('btn');
      const link = document.getElementById('link');
      const linkMissing = document.getElementById('linkMissing');
      const linkEmpty = document.getElementById('linkEmpty');
      const linkInvalid = document.getElementById('linkInvalid');
      const area = document.getElementById('area');
      const cssLink = document.getElementById('cssLink');
      const pic = document.getElementById('pic');
      const barePic = document.getElementById('barePic');
      const emptySrc = document.getElementById('emptySrc');
      const invalidSrc = document.getElementById('invalidSrc');
      const frame = document.getElementById('frame');
      const meta = document.getElementById('meta');
      const scr = document.getElementById('scr');
      const vid = document.getElementById('vid');
      const trk = document.getElementById('trk');
      const aud = document.getElementById('aud');
      const srcEl = document.getElementById('srcEl');
      const emb = document.getElementById('emb');
      const svg = document.getElementById('svg');
      const math = document.getElementById('math');
      const plain = document.getElementById('plain');
      const checks = [
        ['emailType', email.type === 'email'],
        ['emailName', email.name === 'user_email'],
        ['emailPlaceholder', email.placeholder === 'you@example.test'],
        ['emailRequired', email.required === true],
        ['emailReadOnly', email.readOnly === true],
        ['emailDisabled', email.disabled === true],
        ['emailMultiple', email.multiple === false],
        ['emailTabIndex', email.tabIndex === 2],
        ['emailTitle', email.title === 'Email field'],
        ['bareInputEmpty', bareInput.placeholder === '' &&
                           bareInput.name === '' &&
                           bareInput.alt === '' &&
                           bareInput.src === ''],
        ['fieldsetDisabled', fs.disabled === true && fs.type === 'fieldset'],
        ['textarea', ta.type === 'textarea' &&
                     ta.name === 'bio' &&
                     ta.placeholder === 'Write here' &&
                     ta.required === true &&
                     ta.readOnly === true &&
                     ta.disabled === true],
        ['outputDisabledNull', out.disabled === null &&
                               outDisabled.disabled === null &&
                               out.type === 'output'],
        ['optgroupDisabled', grp.disabled === true],
        ['multiType', multi.type === 'select-multiple'],
        ['multiName', multi.name === 'tags'],
        ['multiMultiple', multi.multiple === true],
        ['multiSelectedIndex', multi.selectedIndex === 0],
        ['multiOptions', Object.isFrozen(multi.options) &&
                         multi.options !== multi.options &&
                         multi.options.length === 3 &&
                         multi.options[0] === optA &&
                         multi.options[2] === optC],
        ['multiSelectedOptions',
         Object.isFrozen(multi.selectedOptions) &&
         multi.selectedOptions !== multi.selectedOptions &&
         multi.selectedOptions.length === 2 &&
         multi.selectedOptions[0] === optA &&
         multi.selectedOptions[1] === optC &&
         multi.selectedOptions.map(o => o.value).join(',') === 'a,c'],
        ['optASelected', optA.selected === true && optA.value === 'a'],
        ['optBDisabled', optB.disabled === true && optB.selected === false],
        ['optTextValue', sOptText.value === 'Two Words'],
        ['singleSelect', single.type === 'select-one' &&
                         single.selectedIndex === 1 &&
                         single.selectedOptions.length === 1 &&
                         single.selectedOptions[0] === sOpt2 &&
                         sOpt1.selected === false &&
                         sOpt2.selected === true],
        ['emptySelect', emptySel.selectedIndex === -1 &&
                        emptySel.options.length === 0],
        ['btnType', btn.type === 'submit' && btn.name === 'go'],
        ['names', frm.name === 'main_form' &&
                  link.name === 'anchor_name' &&
                  frame.name === 'subframe' &&
                  meta.name === 'description'],
        ['linkHref', link.href === 'https://example.test/docs/intro'],
        ['linkHrefEdges',
         linkMissing.href === '' &&
         linkEmpty.href === 'https://example.test/dir/page.html' &&
         linkInvalid.href === '  http://[::1  '],
        ['areaAndLink', area.href === 'https://example.test/dir/area.html' &&
                        area.alt === 'Area' &&
                        cssLink.href === 'https://example.test/dir/style.css' &&
                        cssLink.disabled === true],
        ['picSrcAlt', pic.src === 'https://example.test/dir/img/logo.png' &&
                      pic.alt === 'Logo' &&
                      barePic.src === '' &&
                      barePic.alt === '' &&
                      emptySrc.src === 'https://example.test/dir/page.html' &&
                      invalidSrc.src === 'http://[::1'],
        ['otherSrc',
         imgInput.src === 'https://example.test/dir/btn.png' &&
         imgInput.alt === 'Go' &&
         frame.src === 'https://example.test/dir/child.html' &&
         scr.src === 'https://example.test/dir/app.js' &&
         vid.src === 'https://example.test/dir/v.mp4' &&
         trk.src === 'https://example.test/dir/t.vtt' &&
         aud.src === 'https://example.test/dir/a.mp3' &&
         srcEl.src === 'https://example.test/dir/s.mp3' &&
         emb.src === 'https://example.test/dir/e.bin'],
        ['svgAndMathTabIndex', svg.title === null && svg.tabIndex === 0 &&
                               math.title === null && math.tabIndex === 0],
        ['plainNulls',
         plain.disabled === null &&
         plain.readOnly === null &&
         plain.required === null &&
         plain.multiple === null &&
         plain.selected === null &&
         plain.selectedIndex === null &&
         Object.isFrozen(plain.options) &&
         plain.options.length === 0 &&
         Object.isFrozen(plain.selectedOptions) &&
         plain.selectedOptions.length === 0 &&
         plain.placeholder === null &&
         plain.type === null &&
         plain.name === null &&
         plain.href === null &&
         plain.src === null &&
         plain.alt === null &&
         plain.tabIndex === -1 &&
         document.tabIndex === null],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));

  // Live option.selected mutations from the main world are reflected.
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("mutated", Run(main_context, R"JS(
    document.getElementById('sOpt1').selected = true;
    'mutated';
  )JS"));
  EXPECT_EQ("0:true:false:true", Run(context, R"JS(
    const single = document.getElementById('single');
    const sOpt1 = document.getElementById('sOpt1');
    const sOpt2 = document.getElementById('sOpt2');
    single.selectedIndex + ':' + sOpt1.selected + ':' + sOpt2.selected + ':' +
        (single.selectedOptions.length === 1 &&
         single.selectedOptions[0] === sOpt1);
  )JS"));

  // Verify HTMLBaseElement.href without an href attribute returns document.URL,
  // and with a relative href resolves against the document's fallback base URL.
  EXPECT_EQ("added", Run(main_context, R"JS(
    const base = document.createElement('base');
    base.id = 'base';
    document.head.appendChild(base);
    'added';
  )JS"));
  EXPECT_EQ("https://example.test/dir/page.html",
            Run(context, "document.getElementById('base').href"));
  EXPECT_EQ("set", Run(main_context, R"JS(
    document.getElementById('base').setAttribute('href', 'sub/');
    'set';
  )JS"));
  EXPECT_EQ("https://example.test/dir/sub/",
            Run(context, "document.getElementById('base').href"));
}

TEST_F(SandboxWorldContextTest, SandboxWorldNodeRedactsSensitiveFormControls) {
  SetBodyInnerHTML(
      "<input id='cc' type='text' value='attr-secret'>"
      "<textarea id='note'></textarea>"
      "<select id='exp'><option value='01'>01</option>"
      "<option value='12'>12</option></select>"
      "<input id='pw' type='password' value='hunter2'>"
      "<input id='emptied-pw' type='password' value='attr-pw'>"
      "<input id='cb' type='checkbox' checked>"
      "<input id='plain' type='text' value='public'>"
      "<div id='outer'>before"
      "<span id='masked' style='-webkit-text-security: disc'>css-secret</span>"
      "after</div>"
      "<div id='clones'></div>");
  UpdateAllLifecyclePhasesForTest();

  auto* cc = To<HTMLInputElement>(GetElementById("cc"));
  cc->SetAutofillValue("4111111111111111", WebAutofillState::kAutofilled,
                       IsSensitiveAutofillValue(true));

  auto* note = To<HTMLTextAreaElement>(GetElementById("note"));
  note->SetAutofillValue("sensitive note", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));

  auto* exp = To<HTMLSelectElement>(GetElementById("exp"));
  exp->SetAutofillValue("12", WebAutofillState::kAutofilled,
                        IsSensitiveAutofillValue(true));

  // Flip a password input to type="text": it must stay redacted.
  auto* pw = To<HTMLInputElement>(GetElementById("pw"));
  pw->setType(input_type_names::kText);

  // Emptying a password input must still redact its `value` attribute.
  auto* emptied_pw = To<HTMLInputElement>(GetElementById("emptied-pw"));
  emptied_pw->SetValue("");

  // Marking a checkbox sensitive must redact checked().
  auto* cb = To<HTMLInputElement>(GetElementById("cb"));
  cb->SetSensitiveValueFilled(true);

  // Cloned sensitive nodes must stay redacted.
  Element* clones = GetElementById("clones");
  auto* cc_clone = To<HTMLInputElement>(cc->cloneNode(/*deep=*/true));
  cc_clone->setAttribute(html_names::kIdAttr, AtomicString("cc-clone"));
  clones->AppendChild(cc_clone);

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    document.querySelector('#cc').__valAttr =
        document.querySelector('#cc').getAttributeNode('value');
    document.querySelector('#plain').__valAttr =
        document.querySelector('#plain').getAttributeNode('value');
    'setup';
  )JS"));
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ(
      "null:null:null:null:null:null:null:null:null:null:null:null:public:"
      "null:null:null:beforeafter:null:null:public:public:null:null",
      Run(context, R"JS(
    [
      String(document.querySelector('#cc').value),
      String(document.querySelector('#cc').getAttribute('value')),
      String(document.querySelector('#cc').getAttribute('VALUE')),
      String(document.querySelector('#note').value),
      String(document.querySelector('#exp').value),
      String(document.querySelector('#pw').value),
      String(document.querySelector('#pw').getAttribute('value')),
      String(document.querySelector('#emptied-pw').value),
      String(document.querySelector('#emptied-pw').getAttribute('value')),
      String(document.querySelector('#cb').checked),
      String(document.querySelector('#cc-clone').value),
      String(document.querySelector('#cc-clone').getAttribute('value')),
      document.querySelector('#plain').value,
      String(document.querySelector('#masked').textContent),
      String(document.querySelector('#masked').getChildNodes()[0].nodeValue),
      String(document.querySelector('#masked').getChildNodes()[0].textContent),
      document.querySelector('#outer').textContent,
      String(document.querySelector('#cc').__valAttr.nodeValue),
      String(document.querySelector('#cc').__valAttr.textContent),
      document.querySelector('#plain').__valAttr.nodeValue,
      document.querySelector('#plain').__valAttr.textContent,
      String(document.querySelector('#exp').children[1].textContent),
      String(document.querySelector('#exp').children[1].getAttribute('value')),
    ].join(':');
  )JS"));
}

TEST_F(SandboxWorldContextTest, SandboxWorldNodeRedactsSensitiveCssMaskedDiv) {
  SetBodyInnerHTML(
      "<div id='wrap'>before"
      "<div id='masked-div' style='-webkit-text-security: disc'>"
      "lead<span>nested-secret</span>tail"
      "</div>after</div>"
      "<div id='shadow-host' style='-webkit-text-security: disc'></div>"
      "<div id='shadow-host-el' style='-webkit-text-security: disc'></div>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    document.querySelector('#shadow-host')
        .attachShadow({mode: 'open'}).textContent = 'shadow-secret';
    document.querySelector('#shadow-host-el')
        .attachShadow({mode: 'open'}).innerHTML =
        '<span>nested-shadow-secret</span>';
    'setup';
  )JS"));
  UpdateAllLifecyclePhasesForTest();

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("null:null:null:null:null:null:null:beforeafter:null:null::null",
            Run(context, R"JS(
    const maskedDiv = document.querySelector('#masked-div');
    const shadowHost = document.querySelector('#shadow-host');
    const shadowHostEl = document.querySelector('#shadow-host-el');
    [
      String(maskedDiv.textContent),
      String(maskedDiv.firstChild.nodeValue),
      String(maskedDiv.lastChild.nodeValue),
      String(maskedDiv.children[0].textContent),
      String(maskedDiv.children[0].firstChild.nodeValue),
      String(maskedDiv.getChildNodes()[0].nodeValue),
      String(maskedDiv.getChildNodes()[1].textContent),
      document.querySelector('#wrap').textContent,
      String(shadowHost.shadowRoot.textContent),
      String(shadowHost.shadowRoot.firstChild.nodeValue),
      shadowHostEl.shadowRoot.textContent,
      String(shadowHostEl.shadowRoot.firstChild.textContent),
    ].join(':');
  )JS"));
}

TEST_F(SandboxWorldContextTest,
       SandboxWorldNodeRedactsSelectInnerTextSlottedAndScroll) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #ccScroll, #pwFlipped, #pubInput { width: 30px; }
      #taScroll, #pubTa { width: 40px; height: 20px; }
      #customSel { appearance: base-select; }
    </style>
    <div id='selectWrap'>before<select id='sensSel'><option id='sOptA' value='01'>01</option><optgroup label='g'><option id='sOptB' value='12'>12</option></optgroup></select>after</div>
    <select id='pubSel'><option id='pOpt1' value='a'>A</option><option id='pOpt2' value='b' selected>B</option></select>
    <div id='customSelectWrap'>start<select id='customSel' size='2'><option id='customOpt'>before <span id='customOptSecret' style='-webkit-text-security: disc'>opt-secret</span><script>/*ignored*/</script> after</option></select>end</div>
    <div id='cssOuter'>start<div id='maskedDiv' style='-webkit-text-security: disc'>lead<span id='maskedChild'>nested-secret</span>tail</div>end</div>
    <div id='hiddenWrap' style='display:none'>visible-hidden<select id='hiddenSensSel'><option value='99'>secret-opt</option></select>done</div>
    <div id='slotHost'><span id='slottedSecret' slot='secret'>slotted-span</span><span id='slottedHiddenSecret' slot='secret' style='display:none'>hidden-slotted</span><span id='slottedPublic' slot='public'>slotted-ok</span></div>
    <div id='rawTextSlotHost'>slotted-raw-text</div>
    <input id='ccScroll' type='text'>
    <input id='pwFlipped' type='password' value='aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'>
    <textarea id='taScroll' wrap='off'></textarea>
    <input id='pubInput' type='text' value='aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'>
    <textarea id='pubTa' wrap='off'>aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa
bbbbbbbbbbbbbbbbbbbbbbbbbbbbbb
cccccccccccccccccccccccccccccc
dddddddddddddddddddddddddddddd</textarea>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* sens_sel = To<HTMLSelectElement>(GetElementById("sensSel"));
  sens_sel->SetAutofillValue("12", WebAutofillState::kAutofilled,
                             IsSensitiveAutofillValue(true));

  auto* hidden_sens_sel =
      To<HTMLSelectElement>(GetElementById("hiddenSensSel"));
  hidden_sens_sel->SetAutofillValue("99", WebAutofillState::kAutofilled,
                                    IsSensitiveAutofillValue(true));

  auto* cc_scroll = To<HTMLInputElement>(GetElementById("ccScroll"));
  cc_scroll->SetAutofillValue("41111111111111114111111111111111",
                              WebAutofillState::kAutofilled,
                              IsSensitiveAutofillValue(true));

  auto* pw_flipped = To<HTMLInputElement>(GetElementById("pwFlipped"));
  pw_flipped->setType(input_type_names::kText);

  auto* ta_scroll = To<HTMLTextAreaElement>(GetElementById("taScroll"));
  ta_scroll->SetAutofillValue(
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"
      "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\n"
      "cccccccccccccccccccccccccccccc\n"
      "dddddddddddddddddddddddddddddd",
      WebAutofillState::kAutofilled, IsSensitiveAutofillValue(true));

  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    const slotHost = document.getElementById('slotHost');
    slotHost.attachShadow({mode: 'open'}).innerHTML =
        '<div style="-webkit-text-security: disc">shadow-latch' +
        '<slot name="secret"></slot></div>' +
        '<div><slot name="public"></slot></div>';
    const rawTextSlotHost = document.getElementById('rawTextSlotHost');
    rawTextSlotHost.attachShadow({mode: 'open'}).innerHTML =
        '<div style="-webkit-text-security: disc"><slot></slot></div>';
    for (const id of ['ccScroll', 'pwFlipped', 'pubInput']) {
      document.getElementById(id).scrollLeft = 50;
    }
    for (const id of ['taScroll', 'pubTa']) {
      const ta = document.getElementById(id);
      ta.scrollLeft = 50;
      ta.scrollTop = 20;
    }
    'setup';
  )JS"));
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(GetElementById("customOptSecret"));
  EXPECT_TRUE(
      GetElementById("customOptSecret")->ShouldRedactSensitiveContent());
  EXPECT_FALSE(GetElementById("customOpt")->ShouldRedactSensitiveContent());
  EXPECT_FALSE(GetElementById("customSel")->ShouldRedactSensitiveContent());

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("", Run(context, R"JS(
    (() => {
      const selectWrap = document.getElementById('selectWrap');
      const sensSel = document.getElementById('sensSel');
      const sOptA = document.getElementById('sOptA');
      const sOptB = document.getElementById('sOptB');
      const pubSel = document.getElementById('pubSel');
      const pOpt2 = document.getElementById('pOpt2');
      const customSelectWrap = document.getElementById('customSelectWrap');
      const customSel = document.getElementById('customSel');
      const customOpt = document.getElementById('customOpt');
      const customOptSecret = document.getElementById('customOptSecret');
      const cssOuter = document.getElementById('cssOuter');
      const maskedDiv = document.getElementById('maskedDiv');
      const maskedChild = document.getElementById('maskedChild');
      const hiddenWrap = document.getElementById('hiddenWrap');
      const slotHost = document.getElementById('slotHost');
      const slottedSecret = document.getElementById('slottedSecret');
      const slottedHiddenSecret =
          document.getElementById('slottedHiddenSecret');
      const slottedPublic = document.getElementById('slottedPublic');
      const rawTextSlotHost = document.getElementById('rawTextSlotHost');
      const rawSlottedText = rawTextSlotHost.firstChild;
      const ccScroll = document.getElementById('ccScroll');
      const pwFlipped = document.getElementById('pwFlipped');
      const taScroll = document.getElementById('taScroll');
      const pubInput = document.getElementById('pubInput');
      const pubTa = document.getElementById('pubTa');

      const checks = [
        ['sensSelSelectedIndex', sensSel.selectedIndex === null],
        ['sensSelSelectedOptions',
         Object.isFrozen(sensSel.selectedOptions) &&
         sensSel.selectedOptions.length === 0],
        ['sensSelOptionsSelected',
         sOptA.selected === null && sOptB.selected === null],
        ['sensSelInnerText',
         sensSel.innerText === '' && sOptB.innerText === ''],
        ['selectWrapInnerText', selectWrap.innerText === 'beforeafter'],
        ['customSelInnerText', customSel.innerText === 'before after'],
        ['customOptInnerText', customOpt.innerText === 'before after'],
        ['customOptSecretInnerText', customOptSecret.innerText === ''],
        ['customSelectWrapInnerText',
         customSelectWrap.innerText === 'start\nbefore after\nend'],
        ['pubSelUnredacted',
         pubSel.selectedIndex === 1 &&
         pubSel.selectedOptions.length === 1 &&
         pubSel.selectedOptions[0] === pOpt2 &&
         pOpt2.selected === true &&
         pubSel.innerText.includes('B')],
        ['maskedInnerText',
         maskedDiv.innerText === '' && maskedChild.innerText === ''],
        ['cssOuterInnerText',
         cssOuter.innerText.includes('start') &&
         cssOuter.innerText.includes('end') &&
         !cssOuter.innerText.includes('lead') &&
         !cssOuter.innerText.includes('nested-secret') &&
         !cssOuter.innerText.includes('tail')],
        ['hiddenWrapInnerText', hiddenWrap.innerText === 'visible-hiddendone'],
        ['rawSlottedTextRedacted',
         rawSlottedText.nodeValue === null &&
         rawSlottedText.textContent === null &&
         rawTextSlotHost.textContent === null &&
         rawTextSlotHost.innerText === ''],
        ['slottedSecretRedacted',
         slottedSecret.textContent === null &&
         slottedSecret.innerText === '' &&
         slottedHiddenSecret.textContent === null &&
         slottedHiddenSecret.firstChild.nodeValue === null &&
         slottedHiddenSecret.innerText === ''],
        ['slottedPublicVisible',
         slottedPublic.textContent === 'slotted-ok' &&
         slottedPublic.innerText === 'slotted-ok'],
        ['slotHostTextContent', slotHost.textContent === 'slotted-ok'],
        ['slotHostInnerText', slotHost.innerText === 'slotted-ok'],
        ['ccScrollClamped',
         ccScroll.scrollWidth === ccScroll.clientWidth &&
         ccScroll.scrollHeight === ccScroll.clientHeight &&
         ccScroll.scrollLeft === 0 &&
         ccScroll.scrollTop === 0],
        ['pwFlippedClamped',
         pwFlipped.scrollWidth === pwFlipped.clientWidth &&
         pwFlipped.scrollHeight === pwFlipped.clientHeight &&
         pwFlipped.scrollLeft === 0 &&
         pwFlipped.scrollTop === 0],
        ['taScrollClamped',
         taScroll.scrollWidth === taScroll.clientWidth &&
         taScroll.scrollHeight === taScroll.clientHeight &&
         taScroll.scrollLeft === 0 &&
         taScroll.scrollTop === 0],
        ['pubInputScrollUnredacted',
         pubInput.scrollWidth > pubInput.clientWidth &&
         pubInput.scrollLeft > 0],
        ['pubTaScrollUnredacted',
         pubTa.scrollWidth > pubTa.clientWidth &&
         pubTa.scrollHeight > pubTa.clientHeight &&
         pubTa.scrollLeft > 0 &&
         pubTa.scrollTop > 0],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));
}

TEST_F(SandboxWorldContextTest, SandboxWorldNodeRedactsDirtySlotAssignments) {
  SetBodyInnerHTML(R"HTML(
    <div id='slotHost'><span id='slottedMoveToSecret' slot='public'>move-me</span><span id='slottedStayPublic' slot='public'>stay-public</span></div>
    <div id='rawTextSlotHost'>initial-raw</div>
  )HTML");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    (() => {
      const slotHost = document.getElementById('slotHost');
      slotHost.attachShadow({mode: 'open'}).innerHTML =
          '<div style="-webkit-text-security: disc">shadow-latch' +
          '<slot name="secret"></slot></div>' +
          '<div><slot name="public"></slot></div>';
      const rawTextSlotHost = document.getElementById('rawTextSlotHost');
      rawTextSlotHost.attachShadow({mode: 'open'}).innerHTML =
          '<div style="-webkit-text-security: disc">shadow-latch' +
          '<slot></slot></div>';
      return 'setup';
    })();
  )JS"));
  UpdateAllLifecyclePhasesForTest();

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("", Run(context, R"JS(
    (() => {
      const slottedMoveToSecret =
          document.getElementById('slottedMoveToSecret');
      const slotHost = document.getElementById('slotHost');
      const checks = [
        ['baselineMoveText', slottedMoveToSecret.textContent === 'move-me'],
        ['baselineHostText', slotHost.textContent === 'move-mestay-public'],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));

  // Mutate light DOM and slot attributes in the main world without running a
  // lifecycle update so slot assignment stays dirty.
  EXPECT_EQ("mutated", Run(main_context, R"JS(
    (() => {
      const slotHost = document.getElementById('slotHost');
      const appendedSecret = document.createElement('span');
      appendedSecret.id = 'appendedSecret';
      appendedSecret.slot = 'secret';
      appendedSecret.textContent = 'appended-secret';
      slotHost.appendChild(appendedSecret);

      const appendedInput = document.createElement('input');
      appendedInput.id = 'appendedInput';
      appendedInput.slot = 'secret';
      appendedInput.setAttribute('value', 'appended-input-secret');
      slotHost.appendChild(appendedInput);

      const appendedCheckbox = document.createElement('input');
      appendedCheckbox.id = 'appendedCheckbox';
      appendedCheckbox.type = 'checkbox';
      appendedCheckbox.checked = true;
      appendedCheckbox.slot = 'secret';
      slotHost.appendChild(appendedCheckbox);

      const appendedSelect = document.createElement('select');
      appendedSelect.id = 'appendedSelect';
      appendedSelect.slot = 'secret';
      const appendedOpt = document.createElement('option');
      appendedOpt.id = 'appendedOpt';
      appendedOpt.value = 's';
      appendedOpt.selected = true;
      appendedOpt.textContent = 'S';
      appendedSelect.appendChild(appendedOpt);
      slotHost.appendChild(appendedSelect);

      document.getElementById('slottedMoveToSecret').slot = 'secret';

      const rawTextSlotHost = document.getElementById('rawTextSlotHost');
      rawTextSlotHost.appendChild(document.createTextNode('appended-raw-secret'));
      return 'mutated';
    })();
  )JS"));

  EXPECT_EQ("", Run(context, R"JS(
    (() => {
      const slotHost = document.getElementById('slotHost');
      const appendedSecret = document.getElementById('appendedSecret');
      const appendedInput = document.getElementById('appendedInput');
      const appendedCheckbox = document.getElementById('appendedCheckbox');
      const appendedSelect = document.getElementById('appendedSelect');
      const appendedOpt = document.getElementById('appendedOpt');
      const slottedMoveToSecret =
          document.getElementById('slottedMoveToSecret');
      const slottedStayPublic = document.getElementById('slottedStayPublic');
      const rawTextSlotHost = document.getElementById('rawTextSlotHost');

      const checks = [
        ['appendedSecretRedacted',
         appendedSecret.textContent === null &&
         appendedSecret.firstChild.nodeValue === null],
        ['appendedInputRedacted',
         appendedInput.value === null &&
         appendedInput.getAttribute('value') === null],
        ['appendedCheckboxRedacted', appendedCheckbox.checked === null],
        ['appendedSelectRedacted',
         appendedSelect.value === null &&
         appendedSelect.selectedIndex === null &&
         appendedSelect.selectedOptions.length === 0 &&
         appendedOpt.selected === null],
        ['reslottedRedacted',
         slottedMoveToSecret.textContent === null &&
         slottedMoveToSecret.firstChild.nodeValue === null],
        ['publicSiblingVisible',
         slottedStayPublic.textContent === 'stay-public' &&
         slotHost.textContent === 'stay-public'],
        ['rawTextAppendedRedacted',
         rawTextSlotHost.lastChild.nodeValue === null &&
         rawTextSlotHost.lastChild.textContent === null &&
         rawTextSlotHost.textContent === null],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));
}
}  // namespace blink
