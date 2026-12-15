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
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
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
        member.call(globalThis.saved, 'div');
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
  EXPECT_EQ("undefined:undefined",
            Run(context, "typeof window + ':' + typeof WebAssembly"));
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
  EXPECT_EQ("TypeError: The sandbox world is destroyed.",
            Run(context, "try { document; 'no error' } catch (e) { e }"));
  // The world still has no access to the new window.
  EXPECT_EQ("undefined", Run(context, "typeof window"));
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
  expected.push_back("document");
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
        text.getBoundingClientRect() === null
      );
    })();
  )JS"));
}

TEST_F(SandboxWorldContextTest,
       SandboxWorldObjectMirrorCoreObjectsArraysFunctionsAndTraps) {
  SetBodyInnerHTML("<div id='root'>hello</div>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  EXPECT_EQ("setup", Run(main_context, R"JS(
    window.traps = [];
    Object.prototype.protoLeak = 'fromProto';
    Object.defineProperty(Array.prototype, '1', {
      get() { window.traps.push('arrayProto'); return 'bad'; },
      configurable: true,
    });
    const root = document.getElementById('root');
    const framelessNode =
        document.implementation.createHTMLDocument('').createElement('div');
    function MyWidget() { window.traps.push('fnCall'); }
    MyWidget.displayName = 'WidgetDisplay';
    const items = ['first', , 'third'];
    Object.defineProperty(items, 2, {
      get() { window.traps.push('arrayGetter'); return 'bad'; },
      enumerable: true,
      configurable: true,
    });
    const child = {
      label: 'Save',
      items,
      win: window,
      framelessNode,
    };
    const graph = {
      type: MyWidget,
      stateNode: root,
      child,
    };
    child.return = graph;
    Object.defineProperty(graph, 'hiddenData', {
      value: 'non-enum',
      enumerable: false,
      configurable: true,
    });
    Object.defineProperty(graph, 'trapGetter', {
      get() { window.traps.push('graphGetter'); return 'bad'; },
      enumerable: true,
      configurable: true,
    });
    window.sampleGraph = graph;
    'setup';
  )JS"));

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  {
    v8::Context::Scope main_scope(main_context);
    v8::Local<v8::Value> raw_graph;
    ASSERT_TRUE(main_context->Global()
                    ->Get(main_context, V8String(isolate, "sampleGraph"))
                    .ToLocal(&raw_graph));
    v8::Context::Scope sandbox_scope(context);
    v8::Local<v8::Value> mirrored;
    ASSERT_TRUE(sandbox_context->ObjectMirror()
                    ->MirrorValue(sandbox_context->GetScriptState(),
                                  main_context, raw_graph)
                    .ToLocal(&mirrored));
    ASSERT_TRUE(context->Global()
                    ->CreateDataProperty(context, V8String(isolate, "mirrored"),
                                         mirrored)
                    .FromMaybe(false));
  }

  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      const root = document.querySelector('#root');
      const g = mirrored;
      const fnNameDesc = Object.getOwnPropertyDescriptor(g.type, 'name');
      const hiddenDesc = Object.getOwnPropertyDescriptor(g, 'hiddenData');
      const forInKeys = [];
      for (const k in g) {
        forInKeys.push(k);
      }
      return String(
        g.stateNode === root &&
        g.child.return === g &&
        typeof g.type === 'object' &&
        g.type.name === 'MyWidget' &&
        ('name' in g.type) &&
        fnNameDesc &&
        fnNameDesc.value === 'MyWidget' &&
        fnNameDesc.enumerable === false &&
        Object.keys(g.type).join(',') === 'displayName' &&
        g.type.displayName === 'WidgetDisplay' &&
        g.hiddenData === 'non-enum' &&
        hiddenDesc &&
        hiddenDesc.value === 'non-enum' &&
        hiddenDesc.enumerable === false &&
        !Object.keys(g).includes('hiddenData') &&
        !forInKeys.includes('hiddenData') &&
        Object.getOwnPropertyNames(g).includes('hiddenData') &&
        !('hiddenData' in {...g}) &&
        JSON.stringify(g.type) === '{"displayName":"WidgetDisplay"}' &&
        g.child.label === 'Save' &&
        g.protoLeak === undefined &&
        g.trapGetter === undefined &&
        !Object.keys(g).includes('trapGetter') &&
        Array.isArray(g.child.items) &&
        g.child.items.length === 3 &&
        g.child.items[0] === 'first' &&
        g.child.items[1] === undefined &&
        g.child.items[2] === undefined &&
        JSON.stringify(g.child.items) === '["first",null,null]' &&
        Object.keys(g.child.win).length === 0 &&
        g.child.win.document === undefined &&
        Object.keys(g.child.framelessNode).length === 0 &&
        g.child.framelessNode.nodeName === undefined
      );
    })();
  )JS"));

  EXPECT_EQ("TypeError:TypeError:TypeError", Run(context, R"JS(
    (() => {
      'use strict';
      const tryOp = fn => { try { fn(); return 'ok'; } catch (e) { return e.name; } };
      return [
        tryOp(() => { mirrored.hacked = 1; }),
        tryOp(() => { mirrored.child.items.push('x'); }),
        tryOp(() => { mirrored.type(); }),
      ].join(':');
    })();
  )JS"));

  EXPECT_EQ("0", Run(main_context, "String(window.traps.length)"));
}

TEST_F(SandboxWorldContextTest,
       SandboxWorldObjectMirrorThrowsAfterWorldIsDestroyed) {
  SetBodyInnerHTML("<div id='target'>text</div>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("ok", Run(main_context, "window.obj = {a: 2, arr: [3]}; 'ok';"));

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();
  {
    v8::Context::Scope main_scope(main_context);
    v8::Local<v8::Value> raw_obj;
    ASSERT_TRUE(main_context->Global()
                    ->Get(main_context, V8String(isolate, "obj"))
                    .ToLocal(&raw_obj));
    v8::Context::Scope sandbox_scope(context);
    v8::Local<v8::Value> mirrored;
    ASSERT_TRUE(sandbox_context->ObjectMirror()
                    ->MirrorValue(sandbox_context->GetScriptState(),
                                  main_context, raw_obj)
                    .ToLocal(&mirrored));
    ASSERT_TRUE(context->Global()
                    ->CreateDataProperty(context, V8String(isolate, "savedObj"),
                                         mirrored)
                    .FromMaybe(false));
  }
  EXPECT_EQ("saved",
            Run(context, "globalThis.savedArr = savedObj.arr; 'saved'"));

  NavigateTo(KURL("https://other.example/"));
  ASSERT_FALSE(sandbox_context->IsAlive());

  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      const check = fn => {
        try { fn(); return false; } catch (e) {
          return e instanceof TypeError &&
              e.message.includes('The sandbox world is destroyed.');
        }
      };
      return String(
        check(() => savedObj.a) &&
        check(() => Object.keys(savedObj)) &&
        check(() => savedArr[0])
      );
    })();
  )JS"));
}

TEST_F(SandboxWorldContextTest,
       SandboxWorldObjectMirrorHandlesStackOverflowAndMalformedTrapCalls) {
  SetBodyInnerHTML("<div id='target'>text</div>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("ok",
            Run(main_context,
                "window.obj = {a: 1, b: {c: 2}}; window.arr = [1, 2]; 'ok';"));

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();
  {
    v8::Context::Scope main_scope(main_context);
    v8::Local<v8::Value> raw_obj;
    v8::Local<v8::Value> raw_arr;
    ASSERT_TRUE(main_context->Global()
                    ->Get(main_context, V8String(isolate, "obj"))
                    .ToLocal(&raw_obj));
    ASSERT_TRUE(main_context->Global()
                    ->Get(main_context, V8String(isolate, "arr"))
                    .ToLocal(&raw_arr));
    v8::Context::Scope sandbox_scope(context);
    v8::Local<v8::Value> obj_proxy;
    v8::Local<v8::Value> arr_proxy;
    ASSERT_TRUE(sandbox_context->ObjectMirror()
                    ->MirrorValue(sandbox_context->GetScriptState(),
                                  main_context, raw_obj)
                    .ToLocal(&obj_proxy));
    ASSERT_TRUE(sandbox_context->ObjectMirror()
                    ->MirrorValue(sandbox_context->GetScriptState(),
                                  main_context, raw_arr)
                    .ToLocal(&arr_proxy));
    ASSERT_TRUE(obj_proxy->IsProxy());
    ASSERT_TRUE(arr_proxy->IsProxy());
    v8::Local<v8::Value> handler = obj_proxy.As<v8::Proxy>()->GetHandler();
    ASSERT_TRUE(handler->IsObject());
    EXPECT_TRUE(handler->StrictEquals(arr_proxy.As<v8::Proxy>()->GetHandler()));
    ASSERT_TRUE(
        context->Global()
            ->CreateDataProperty(context, V8String(isolate, "obj"), obj_proxy)
            .FromMaybe(false));
    ASSERT_TRUE(
        context->Global()
            ->CreateDataProperty(context, V8String(isolate, "handler"), handler)
            .FromMaybe(false));
  }

  EXPECT_EQ("RangeError:RangeError:RangeError", Run(context, R"JS(
    (() => {
      const exhaust = (fn) => {
        try {
          const recurse = () => { fn(); return recurse(); };
          recurse();
          return 'no-error';
        } catch (e) {
          return e.name;
        }
      };
      return [
        exhaust(() => obj.b),
        exhaust(() => Object.keys(obj)),
        exhaust(() => Object.getOwnPropertyDescriptor(obj, 'a')),
      ].join(':');
    })();
  )JS"));

  EXPECT_EQ("undefined:undefined:undefined:false:false:undefined:null:null",
            Run(context, R"JS(
    [
      String(handler.get()),
      String(handler.get(123, 'a')),
      String(handler.get({}, 'a')),
      String(handler.has()),
      String(handler.has(123, 'a')),
      String(handler.getOwnPropertyDescriptor()),
      String(handler.getPrototypeOf()),
      String(handler.getPrototypeOf(123)),
    ].join(':');
  )JS"));
}

TEST_F(SandboxWorldContextTest,
       SandboxWorldObjectMirrorReleasesStaleObjectsOnGC) {
  SetBodyInnerHTML("<div id='target'>text</div>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("ok", Run(main_context, R"JS(
    let ephemeral = {payload: 'stale-fiber'};
    window.ephemeralRef = new WeakRef(ephemeral);
    window.ephemeralHolder = ephemeral;
    ephemeral = null;
    'ok';
  )JS"));

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  {
    v8::HandleScope inner(isolate);
    v8::Context::Scope main_scope(main_context);
    v8::Local<v8::Value> raw;
    ASSERT_TRUE(main_context->Global()
                    ->Get(main_context, V8String(isolate, "ephemeralHolder"))
                    .ToLocal(&raw));
    v8::Context::Scope sandbox_scope(context);
    v8::Local<v8::Value> mirrored;
    ASSERT_TRUE(
        sandbox_context->ObjectMirror()
            ->MirrorValue(sandbox_context->GetScriptState(), main_context, raw)
            .ToLocal(&mirrored));
    ASSERT_TRUE(mirrored->IsProxy());
  }

  EXPECT_EQ("dropped",
            Run(main_context, "window.ephemeralHolder = null; 'dropped';"));
  isolate->ClearKeptObjects();
  for (int i = 0; i < 3; ++i) {
    isolate->RequestGarbageCollectionForTesting(
        v8::Isolate::kFullGarbageCollection);
  }
  EXPECT_EQ("undefined",
            Run(main_context, "typeof window.ephemeralRef.deref()"));

  // Mirroring more than kSweepInterval (256) ephemeral objects triggers
  // periodic dead-entry sweeping and releases dead entries and buckets on GC.
  EXPECT_EQ("ok", Run(main_context, R"JS(
    window.batch = [];
    window.batchRefs = [];
    for (let i = 0; i < 300; i++) {
      const o = {idx: i};
      window.batch.push(o);
      window.batchRefs.push(new WeakRef(o));
    }
    'ok';
  )JS"));
  {
    v8::HandleScope inner(isolate);
    v8::Context::Scope main_scope(main_context);
    v8::Local<v8::Value> raw_batch;
    ASSERT_TRUE(main_context->Global()
                    ->Get(main_context, V8String(isolate, "batch"))
                    .ToLocal(&raw_batch));
    ASSERT_TRUE(raw_batch->IsArray());
    v8::Local<v8::Array> arr = raw_batch.As<v8::Array>();
    v8::Context::Scope sandbox_scope(context);
    for (uint32_t i = 0; i < arr->Length(); ++i) {
      v8::Local<v8::Value> elem;
      ASSERT_TRUE(arr->Get(main_context, i).ToLocal(&elem));
      v8::Local<v8::Value> mirrored;
      ASSERT_TRUE(sandbox_context->ObjectMirror()
                      ->MirrorValue(sandbox_context->GetScriptState(),
                                    main_context, elem)
                      .ToLocal(&mirrored));
      ASSERT_TRUE(mirrored->IsProxy());
    }
  }
  EXPECT_EQ("dropped", Run(main_context, "window.batch = null; 'dropped';"));
  isolate->ClearKeptObjects();
  for (int i = 0; i < 3; ++i) {
    isolate->RequestGarbageCollectionForTesting(
        v8::Isolate::kFullGarbageCollection);
  }
  EXPECT_EQ("0", Run(main_context,
                     "String(window.batchRefs.filter(r => r.deref()).length)"));
}

}  // namespace blink
