// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"

#include <cstdint>
#include <optional>

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_node.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "v8/include/v8.h"

namespace blink {

class SandboxWorldObjectMirrorTest : public PageTestBase {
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

  // Reads `main_name` from `main_context`'s global object, mirrors it into
  // `sandbox_context`, and optionally attaches it as `sandbox_name` on the
  // sandbox global object.
  v8::Local<v8::Value> MirrorMainWorldGlobal(
      SandboxWorldContext* sandbox_context,
      v8::Local<v8::Context> main_context,
      const char* main_name,
      const char* sandbox_name = nullptr) {
    v8::Isolate* isolate = v8::Isolate::GetCurrent();
    v8::Local<v8::Context> sandbox_v8_context =
        sandbox_context->GetScriptState()->GetContext();
    v8::Local<v8::Value> raw_value;
    {
      v8::Context::Scope main_scope(main_context);
      EXPECT_TRUE(main_context->Global()
                      ->Get(main_context, V8String(isolate, main_name))
                      .ToLocal(&raw_value));
    }
    v8::Context::Scope sandbox_scope(sandbox_v8_context);
    v8::Local<v8::Value> mirrored;
    EXPECT_TRUE(sandbox_context->ObjectMirror()
                    ->MirrorValue(main_context, raw_value)
                    .ToLocal(&mirrored));
    if (sandbox_name && !mirrored.IsEmpty()) {
      EXPECT_TRUE(sandbox_v8_context->Global()
                      ->CreateDataProperty(sandbox_v8_context,
                                           V8String(isolate, sandbox_name),
                                           mirrored)
                      .FromMaybe(false));
    }
    return mirrored;
  }

  void CollectGarbage(v8::Isolate* isolate) {
    isolate->ClearKeptObjects();
    for (int i = 0; i < 3; ++i) {
      isolate->RequestGarbageCollectionForTesting(
          v8::Isolate::kFullGarbageCollection);
    }
  }
};

TEST_F(SandboxWorldObjectMirrorTest, CoreObjectsArraysFunctionsAndTraps) {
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

  MirrorMainWorldGlobal(sandbox_context.Get(), main_context, "sampleGraph",
                        "mirrored");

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

TEST_F(SandboxWorldObjectMirrorTest, ThrowsAfterWorldIsDestroyed) {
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

  MirrorMainWorldGlobal(sandbox_context.Get(), main_context, "obj", "savedObj");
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

TEST_F(SandboxWorldObjectMirrorTest,
       HandlesStackOverflowAndMalformedTrapCalls) {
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

  v8::Local<v8::Value> obj_proxy =
      MirrorMainWorldGlobal(sandbox_context.Get(), main_context, "obj", "obj");
  v8::Local<v8::Value> arr_proxy =
      MirrorMainWorldGlobal(sandbox_context.Get(), main_context, "arr");
  ASSERT_FALSE(obj_proxy.IsEmpty());
  ASSERT_TRUE(obj_proxy->IsProxy());
  ASSERT_FALSE(arr_proxy.IsEmpty());
  ASSERT_TRUE(arr_proxy->IsProxy());
  {
    v8::Context::Scope sandbox_scope(context);
    v8::Local<v8::Value> handler = obj_proxy.As<v8::Proxy>()->GetHandler();
    ASSERT_TRUE(handler->IsObject());
    EXPECT_TRUE(handler->StrictEquals(arr_proxy.As<v8::Proxy>()->GetHandler()));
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

TEST_F(SandboxWorldObjectMirrorTest, ReleasesStaleObjectsOnGC) {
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
    v8::Local<v8::Value> mirrored = MirrorMainWorldGlobal(
        sandbox_context.Get(), main_context, "ephemeralHolder");
    ASSERT_FALSE(mirrored.IsEmpty());
    ASSERT_TRUE(mirrored->IsProxy());
  }

  EXPECT_EQ("dropped",
            Run(main_context, "window.ephemeralHolder = null; 'dropped';"));
  CollectGarbage(isolate);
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
                      ->MirrorValue(main_context, elem)
                      .ToLocal(&mirrored));
      ASSERT_FALSE(mirrored.IsEmpty());
      ASSERT_TRUE(mirrored->IsProxy());
    }
  }
  EXPECT_EQ("dropped", Run(main_context, "window.batch = null; 'dropped';"));
  CollectGarbage(isolate);
  EXPECT_EQ("0", Run(main_context,
                     "String(window.batchRefs.filter(r => r.deref()).length)"));
}

TEST_F(SandboxWorldObjectMirrorTest, GlobalShadowOnWriteAndWebIdlFiltering) {
  SetBodyInnerHTML("<div id='target'>hello</div>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  EXPECT_EQ("setup", Run(main_context, R"JS(
    window.traps = [];
    window.foo = 42;
    window.keepReadOnly = 'main-val';
    window.result = 'HOSTILE_INJECTION';
    window.i = 0;
    window.varShadow = 'MAIN_VAR';
    window.appState = {user: 'Ada', nested: [1, 2]};
    window.elRef = document.getElementById('target');
    function pageFn() { window.traps.push('pageFn'); return 99; }
    pageFn.tag = 'fn-tag';
    window.pageFn = pageFn;
    Object.defineProperty(window, 'nonEnumGlobal', {
      value: 'non-enum-val',
      enumerable: false,
      configurable: true,
    });
    Object.defineProperty(window, 'trapGlobal', {
      get() { window.traps.push('trapGlobal'); return 'bad'; },
      enumerable: true,
      configurable: true,
    });
    // Force lazy WebIDL namespace installation before testing filtering.
    void window.CSS;
    'setup';
  )JS"));

  SandboxWorldContext* sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  // Standard browser JS semantics: `window === self === globalThis`, and
  // `foo`, `window.foo`, `self.foo`, and `globalThis.foo` all resolve to the
  // mirrored main-world value.
  EXPECT_EQ("true", Run(context, R"JS(
    (() => String(
      window === globalThis &&
      self === globalThis &&
      window.document === document &&
      window.getComputedStyle === getComputedStyle &&
      foo === 42 &&
      window.foo === 42 &&
      globalThis.foo === 42 &&
      self.foo === 42 &&
      result === 'HOSTILE_INJECTION' &&
      appState.user === 'Ada' &&
      window.appState === appState &&
      Array.isArray(appState.nested) &&
      JSON.stringify(appState) === '{"user":"Ada","nested":[1,2]}' &&
      elRef === document.querySelector('#target') &&
      typeof pageFn === 'object' &&
      pageFn.name === 'pageFn' &&
      pageFn.tag === 'fn-tag' &&
      nonEnumGlobal === 'non-enum-val' &&
      !Object.keys(globalThis).includes('nonEnumGlobal')
    ))();
  )JS"));

  // Sandbox-local shadow-on-write on globalThis: sloppy-mode assignments
  // (`result = ...`), loops (`for (i = 0; ...)`), and top-level `var` create
  // sandbox own properties that shadow main-world globals without mutating the
  // main world or hanging the loop.
  EXPECT_EQ("hello:3:3:sandbox-var", Run(context, R"JS(
    result = document.querySelector('#target').textContent;
    let sum = 0;
    for (i = 0; i < 3; i++) {
      sum++;
    }
    var varShadow = 'sandbox-var';
    result + ':' + sum + ':' + i + ':' + varShadow;
  )JS"));

  // Calling a mirrored main-world function fails; it is never callable.
  EXPECT_EQ("TypeError", Run(context, R"JS(
    (() => {
      try { pageFn(); return 'called'; } catch (e) { return e.name; }
    })();
  )JS"));

  // Blink WebIDL constructors, operations, accessors, and namespaces stay
  // hidden on globalThis / window.
  EXPECT_EQ("true", Run(context, R"JS(
    (() => String(
      typeof fetch === 'undefined' &&
      typeof window.fetch === 'undefined' &&
      typeof XMLHttpRequest === 'undefined' &&
      typeof WebSocket === 'undefined' &&
      typeof Node === 'undefined' &&
      typeof localStorage === 'undefined' &&
      typeof CSS === 'undefined' &&
      typeof WebAssembly === 'undefined' &&
      typeof trapGlobal === 'undefined' &&
      typeof document.cookie === 'undefined'
    ))();
  )JS"));

  // Top-level writes shadow locally in the sandbox world (leaving main world
  // untouched), while deleting an unshadowed mirrored global or mutating any
  // nested mirrored object throws TypeError in strict mode.
  EXPECT_EQ("99:99:TypeError:TypeError:7:8", Run(context, R"JS(
    (() => {
      'use strict';
      window.foo = 99;
      let delErr = 'none';
      try { delete window.keepReadOnly; } catch (e) { delErr = e.name; }
      let nestedErr = 'none';
      try { window.appState.user = 'hacked'; } catch (e) { nestedErr = e.name; }
      const localX = 7;
      globalThis.scratch = 8;
      return [
        window.foo,
        foo,
        delErr,
        nestedErr,
        localX,
        scratch,
      ].join(':');
    })();
  )JS"));

  // Main world stays unmodified and zero traps ran.
  EXPECT_EQ("42:main-val:HOSTILE_INJECTION:0:MAIN_VAR:Ada:undefined:0",
            Run(main_context,
                "window.foo + ':' + window.keepReadOnly + ':' +"
                "    window.result + ':' + window.i + ':' +"
                "    window.varShadow + ':' + window.appState.user + ':' +"
                "    typeof window.scratch + ':' + window.traps.length"));
}

TEST_F(SandboxWorldObjectMirrorTest, TransparentDomExpandosAndFormFailClosed) {
  SetBodyInnerHTML(
      "<div id='root'>hello</div>"
      "<div id='untouched'>plain</div>"
      "<form id='form'><input name='x'></form>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  EXPECT_EQ("setup", Run(main_context, R"JS(
    window.traps = [];
    const root = document.getElementById('root');
    function MyWidget() {}
    MyWidget.displayName = 'WidgetDisplay';
    const childFiber = {memoizedProps: {total: '$49.00'}};
    const fiber = {
      type: MyWidget,
      stateNode: root,
      child: childFiber,
    };
    childFiber.return = fiber;
    Object.defineProperty(root, 'trapExpando', {
      get() { window.traps.push('nodeGetter'); return 'bad'; },
      enumerable: true,
      configurable: true,
    });
    root.__reactFiber$1 = fiber;
    root.querySelector = 'shadow-qs';
    root.toString = 'shadow-to-string';
    const form = document.getElementById('form');
    form.__reactFiber$form = {ok: true};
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
      const root = document.querySelector('#root');
      globalThis.savedRoot = root;
      const untouched = document.querySelector('#untouched');
      const form = document.querySelector('#form');
      const fiber = root.__reactFiber$1;
      let writeErr = 'none';
      try { root.__reactFiber$1 = null; } catch (e) { writeErr = e.name; }
      let protoWriteErr = 'none';
      try { root.querySelector = null; } catch (e) { protoWriteErr = e.name; }
      let delErr = 'none';
      try { delete root.__reactFiber$1; } catch (e) { delErr = e.name; }
      const sym = Symbol('x');
      let symWriteErr = 'none';
      try { root[sym] = 1; } catch (e) { symWriteErr = e.name; }
      let symDefErr = 'none';
      try {
        Object.defineProperty(root, sym, {value: 1});
      } catch (e) {
        symDefErr = e.name;
      }
      let symDelErr = 'none';
      try { delete root[sym]; } catch (e) { symDelErr = e.name; }
      return String(
        Object.keys(untouched).length === 0 &&
        Object.keys(root).join(',') === '__reactFiber$1' &&
        Object.getOwnPropertyNames(root).join(',') === '__reactFiber$1' &&
        Reflect.ownKeys(root).join(',') === '__reactFiber$1' &&
        typeof root.querySelector === 'function' &&
        typeof root.toString === 'function' &&
        Object.getOwnPropertyDescriptor(root, 'querySelector') === undefined &&
        fiber.stateNode === root &&
        fiber.child.return === fiber &&
        fiber.child.memoizedProps.total === '$49.00' &&
        typeof fiber.type === 'object' &&
        fiber.type.displayName === 'WidgetDisplay' &&
        typeof root.trapExpando === 'undefined' &&
        Object.keys(form).length === 0 &&
        form.__reactFiber$form.ok === true &&
        writeErr === 'TypeError' &&
        protoWriteErr === 'TypeError' &&
        delErr === 'TypeError' &&
        symWriteErr === 'TypeError' &&
        symDefErr === 'TypeError' &&
        symDelErr === 'TypeError'
      );
    })();
  )JS"));

  EXPECT_EQ("0", Run(main_context, "String(window.traps.length)"));

  // Named property queries on a detached SandboxWorldNode throw the
  // destroyed-world TypeError instead of returning kNo with a pending
  // exception.
  NavigateTo(KURL("https://other.example/"));
  ASSERT_FALSE(sandbox_context->IsAlive());
  EXPECT_EQ(
      "TypeError: Failed to read a named property 'foo' from "
      "'SandboxWorldNode': The sandbox world is destroyed.",
      Run(context, "try { 'foo' in savedRoot; 'ok' } catch (e) { e }"));
}

TEST_F(SandboxWorldObjectMirrorTest, UnwrapsMainWorldProxiesWithoutTraps) {
  SetBodyInnerHTML("<div id='root'>hello</div>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  // Create a target object in a separate V8 realm so we can wrap it in a
  // main-world Proxy and verify cross-realm proxy targets fail closed.
  {
    v8::Local<v8::Context> other_context = v8::Context::New(isolate);
    v8::Local<v8::Object> foreign_target;
    {
      v8::Context::Scope other_scope(other_context);
      foreign_target = v8::Object::New(isolate);
      ASSERT_TRUE(foreign_target
                      ->CreateDataProperty(other_context,
                                           V8String(isolate, "secret"),
                                           V8String(isolate, "other-realm"))
                      .FromMaybe(false));
    }
    v8::Context::Scope main_scope(main_context);
    ASSERT_TRUE(main_context->Global()
                    ->CreateDataProperty(main_context,
                                         V8String(isolate, "crossRealmTarget"),
                                         foreign_target)
                    .FromMaybe(false));
  }

  EXPECT_EQ("setup", Run(main_context, R"JS(
    window.traps = [];
    const inner = new Proxy([10, 20], {
      get() { window.traps.push('innerGet'); return 999; },
      ownKeys() { window.traps.push('innerOwnKeys'); return []; },
    });
    window.reactiveStore = new Proxy({count: 42, items: inner}, {
      get() { window.traps.push('outerGet'); return 0; },
      ownKeys() { window.traps.push('outerOwnKeys'); return []; },
      getOwnPropertyDescriptor() {
        window.traps.push('outerDesc');
        return undefined;
      },
    });
    const revocable = Proxy.revocable({secret: 7}, {
      get() { window.traps.push('revokedGet'); return 999; },
    });
    revocable.revoke();
    window.revokedProxy = revocable.proxy;

    const wrapDepth = (target, depth) => {
      let current = target;
      for (let level = 0; level < depth; level++) {
        current = new Proxy(current, {
          get() { window.traps.push('deepGet'); return 'bad'; },
        });
      }
      return current;
    };
    window.depth16Proxy = wrapDepth({leaf: 'ok16'}, 16);
    window.depth17Proxy = wrapDepth({leaf: 'no17'}, 17);
    window.depth17Fetch = wrapDepth(window.fetch, 17);

    function proxiedHelper() { window.traps.push('fnApply'); }
    proxiedHelper.tag = 'helper-tag';
    window.proxiedFn = new Proxy(proxiedHelper, {
      get() { window.traps.push('fnGet'); return 'bad'; },
      apply() { window.traps.push('fnTrapApply'); },
    });

    window.crossRealmProxy = new Proxy(window.crossRealmTarget, {
      get() { window.traps.push('iframeGet'); return 'bad'; },
    });

    window.nestedProxies = {
      revoked: revocable.proxy,
      depth16: window.depth16Proxy,
      depth17: window.depth17Proxy,
      crossRealm: window.crossRealmProxy,
    };
    window.proxiedFetch = new Proxy(window.fetch, {
      apply() { window.traps.push('fetchApply'); },
    });
    window.proxiedDoc = new Proxy(document, {
      get() { window.traps.push('docGet'); return 'bad'; },
    });
    'setup';
  )JS"));

  SandboxWorldContext* sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("42", Run(context, "String(reactiveStore.count)"));
  EXPECT_EQ("true", Run(context, "String(Array.isArray(reactiveStore.items))"));
  EXPECT_EQ("[10,20]", Run(context, "JSON.stringify(reactiveStore.items)"));
  EXPECT_EQ("count,items",
            Run(context, "Object.keys(reactiveStore).sort().join(',')"));

  // Revoked, over-depth (17 levels), and cross-realm proxies remain hidden on
  // `window`, while 16-level chains unwrap cleanly.
  EXPECT_EQ("ok16", Run(context, "String(depth16Proxy.leaf)"));
  EXPECT_EQ("undefined", Run(context, "typeof depth17Proxy"));
  EXPECT_EQ("undefined", Run(context, "typeof depth17Fetch"));
  EXPECT_EQ("undefined", Run(context, "typeof revokedProxy"));
  EXPECT_EQ("undefined", Run(context, "typeof crossRealmProxy"));
  EXPECT_EQ("undefined", Run(context, "typeof proxiedFetch"));

  // Nested revoked, over-depth (17 levels), and cross-realm proxies surface as
  // opaque empty proxies; 16 levels unwrap.
  EXPECT_EQ("ok16", Run(context, "String(nestedProxies.depth16.leaf)"));
  EXPECT_EQ("0",
            Run(context, "String(Object.keys(nestedProxies.depth17).length)"));
  EXPECT_EQ("undefined", Run(context, "typeof nestedProxies.depth17.leaf"));
  EXPECT_EQ("0",
            Run(context, "String(Object.keys(nestedProxies.revoked).length)"));
  EXPECT_EQ("undefined", Run(context, "typeof nestedProxies.revoked.secret"));
  EXPECT_EQ("0", Run(context,
                     "String(Object.keys(nestedProxies.crossRealm).length)"));
  EXPECT_EQ("undefined",
            Run(context, "typeof nestedProxies.crossRealm.secret"));

  // Proxy around a JS function mirrors as a non-callable object with metadata.
  EXPECT_EQ("object", Run(context, "typeof proxiedFn"));
  EXPECT_EQ("proxiedHelper", Run(context, "String(proxiedFn.name)"));
  EXPECT_EQ("helper-tag", Run(context, "String(proxiedFn.tag)"));
  EXPECT_EQ("TypeError", Run(context, R"JS(
    (() => {
      try { proxiedFn(); return 'ok'; } catch (e) { return e.name; }
    })()
  )JS"));

  // Proxy around a same-window DOM node shares identity with its mirror.
  EXPECT_EQ("true", Run(context, "String(proxiedDoc === document)"));

  EXPECT_EQ("0", Run(main_context, "String(window.traps.length)"));
}

TEST_F(SandboxWorldObjectMirrorTest, MapAndSetReadOnly) {
  SetBodyInnerHTML("<div id='root'>hello</div>");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  EXPECT_EQ("setup", Run(main_context, R"JS(
    window.traps = [];
    const root = document.getElementById('root');
    const objKey = {id: 'k1'};
    window.objKey = objKey;
    window.stateMap = new Map([
      ['coupon', 'SAVE20'],
      [objKey, {nested: 7}],
      [root, 'root-val'],
      [NaN, 'nan-val'],
      [-0, 'zero-val'],
      [undefined, 'undef-val'],
      [window, 'opaque-val'],
    ]);
    window.stateSet = new Set(['ready', objKey, root, NaN, -0, undefined]);
    window.proxiedMap = new Proxy(new Map([['reactive', 123]]), {
      get() { window.traps.push('proxyMapGet'); return undefined; },
    });
    class SubMap extends Map {
      get(key) {
        window.traps.push('subMapGet:' + String(key));
        return 'trapped';
      }
    }
    window.subMap = new SubMap([['a', 'real-a']]);
    'setup';
  )JS"));

  Persistent<SandboxWorldContext> sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("true", Run(context, "String(stateMap instanceof Map)"));
  EXPECT_EQ("[object Map]",
            Run(context, "Object.prototype.toString.call(stateMap)"));
  EXPECT_EQ("7", Run(context, "String(stateMap.size)"));
  EXPECT_EQ("true", Run(context, "String('size' in stateMap)"));
  EXPECT_EQ("true", Run(context, "String('get' in stateMap)"));
  EXPECT_EQ("true", Run(context, "String(stateMap.get === stateMap.get)"));
  EXPECT_EQ(
      "true",
      Run(context, "String(stateMap[Symbol.iterator] === stateMap.entries)"));
  EXPECT_EQ(
      "true",
      Run(context, "String(stateSet[Symbol.iterator] === stateSet.values)"));
  EXPECT_EQ("true", Run(context, "String(stateSet.keys === stateSet.values)"));
  EXPECT_EQ(
      "get:entries:values:next",
      Run(context,
          "[stateMap.get.name, stateMap.entries.name, stateSet.values.name, "
          "stateMap.keys().next.name].join(':')"));
  EXPECT_EQ(
      "true:2:ready",
      Run(context,
          "[Object.getPrototypeOf(stateMap.keys()) === Iterator.prototype, "
          "stateMap.keys().take(2).toArray().length, "
          "stateSet.values().filter(val => typeof val === 'string').toArray()"
          ".join(',')].join(':')"));
  EXPECT_EQ("SAVE20", Run(context, "String(stateMap.get('coupon'))"));
  EXPECT_EQ("true", Run(context, "String(stateMap.has('coupon'))"));
  EXPECT_EQ("false", Run(context, "String(stateMap.has('missing'))"));
  EXPECT_EQ("7", Run(context, "String(stateMap.get(objKey).nested)"));
  EXPECT_EQ(
      "root-val",
      Run(context, "String(stateMap.get(document.querySelector('#root')))"));
  EXPECT_EQ("false", Run(context, "String(stateMap.has({}))"));

  // NaN, -0 / +0, undefined keys, and no-arg get().
  EXPECT_EQ("nan-val", Run(context, "String(stateMap.get(NaN))"));
  EXPECT_EQ("true", Run(context, "String(stateMap.has(NaN))"));
  EXPECT_EQ("zero-val", Run(context, "String(stateMap.get(0))"));
  EXPECT_EQ("zero-val", Run(context, "String(stateMap.get(-0))"));
  EXPECT_EQ("undef-val", Run(context, "String(stateMap.get(undefined))"));
  EXPECT_EQ("undef-val", Run(context, "String(stateMap.get())"));

  // Opaque keys (like `window`) cannot be unwrapped back to their original key.
  EXPECT_EQ("undefined", Run(context, R"JS(
    (() => {
      const keys = [...stateMap.keys()];
      return String(stateMap.get(keys[6]));
    })()
  )JS"));

  // Detached method retains its cell binding.
  EXPECT_EQ("SAVE20", Run(context,
                          "(() => { const getter = stateMap.get; return "
                          "String(getter('coupon')); })()"));

  // Allow-list hides mutators and unsupported Map/Set prototype methods in both
  // `get` and `has`.
  EXPECT_EQ("undefined:false:undefined:false:undefined:false:undefined:false",
            Run(context, R"JS(
    [
      typeof stateMap.set,
      'set' in stateMap,
      typeof stateMap.delete,
      'delete' in stateMap,
      typeof stateMap.clear,
      'clear' in stateMap,
      typeof stateMap.getOrInsert,
      'getOrInsert' in stateMap,
    ].join(':')
  )JS"));
  EXPECT_EQ("undefined:false:undefined:false:undefined:false:undefined:false",
            Run(context, R"JS(
    [
      typeof stateSet.add,
      'add' in stateSet,
      typeof stateSet.delete,
      'delete' in stateSet,
      typeof stateSet.clear,
      'clear' in stateSet,
      typeof stateSet.union,
      'union' in stateSet,
    ].join(':')
  )JS"));

  // Iterators and forEach work lazily and preserve identity.
  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      const root = document.querySelector('#root');
      const seenMap = [];
      stateMap.forEach((val, key) => seenMap.push(typeof key + ':' + typeof val));
      const seenSet = [];
      stateSet.forEach(val => seenSet.push(typeof val));
      const firstKey = stateMap.keys().next();
      const entries = [...stateMap];
      const setVals = [...stateSet];
      const setEntries = [...stateSet.entries()];
      return String(
        firstKey.done === false &&
        firstKey.value === 'coupon' &&
        entries.length === 7 &&
        entries[1][0] === objKey &&
        entries[2][0] === root &&
        seenMap.length === 7 &&
        stateSet instanceof Set &&
        Object.prototype.toString.call(stateSet) === '[object Set]' &&
        stateSet.size === 6 &&
        ('size' in stateSet) &&
        stateSet.has === stateSet.has &&
        stateSet.has('ready') === true &&
        stateSet.has(objKey) === true &&
        stateSet.has(root) === true &&
        stateSet.has(NaN) === true &&
        stateSet.has(0) === true &&
        stateSet.has(undefined) === true &&
        stateSet.has({}) === false &&
        setVals.length === 6 &&
        setEntries.length === 6 &&
        setEntries[2][0] === root &&
        setEntries[2][1] === root &&
        seenSet.length === 6
      );
    })()
  )JS"));

  // Main-world Proxy(Map) and Map subclass do not trigger traps or overrides.
  EXPECT_EQ("123", Run(context, "String(proxiedMap.get('reactive'))"));
  EXPECT_EQ("real-a", Run(context, "String(subMap.get('a'))"));
  EXPECT_EQ("0", Run(main_context, "String(window.traps.length)"));
  EXPECT_EQ("7:6", Run(main_context, "stateMap.size + ':' + stateSet.size"));

  // Exhausted iterators release their snapshot and stay done on repeat next().
  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      const iter = stateMap.keys();
      while (!iter.next().done) {}
      const again = iter.next();
      return String(again.done === true && again.value === undefined);
    })()
  )JS"));

  // Retained `get` and iterator throw after the sandbox world is destroyed.
  EXPECT_EQ("saved", Run(context, R"JS(
    globalThis.savedGet = stateMap.get;
    globalThis.savedIter = stateMap.keys();
    'saved';
  )JS"));
  NavigateTo(KURL("https://other.example/"));
  ASSERT_FALSE(sandbox_context->IsAlive());
  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      const throwsDestroyed = fn => {
        try { fn(); return false; } catch (err) {
          return err instanceof TypeError &&
              err.message.includes('The sandbox world is destroyed.');
        }
      };
      return String(
        throwsDestroyed(() => savedGet('coupon')) &&
        throwsDestroyed(() => savedIter.next())
      );
    })()
  )JS"));
}

TEST_F(SandboxWorldObjectMirrorTest, DateRegExpErrorAndURLReadOnly) {
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  // Enable detailed stack trace capture while creating `boom` so we also test
  // the stack-frame formatting loop in FormatErrorStack.
  isolate->SetCaptureStackTraceForUncaughtExceptions(true, 10);
  EXPECT_EQ("setup", Run(main_context, R"JS(
    window.traps = [];
    window.when = new Date(Date.UTC(2026, 0, 15, 12, 30, 0));
    window.when.settings = 'expando-ok';
    window.pat = /foo(\d+)/gi;
    window.pat.lastIndex = 0;
    Error.prepareStackTrace = () => {
      window.traps.push('prepareStackTrace');
      return 'HIJACKED';
    };
    function createBoom() {
      return new TypeError('bad input');
    }
    window.boom = createBoom();
    window.boom.code = 'E_BAD';
    class MyError extends Error {}
    window.subErr = new MyError('sub');
    window.link = new URL('https://alice:secret@example.com:8443/shop/cart?a=1&a=2&b=3#top');
    window.link.customTag = 'nav';
    'setup';
  )JS"));
  isolate->SetCaptureStackTraceForUncaughtExceptions(false, 0);

  SandboxWorldContext* sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  // Date: read-only methods, Symbol.toPrimitive, own `set*` expando, hidden
  // mutators in both `get` and `has`.
  EXPECT_EQ("true", Run(context, "String(when instanceof Date)"));
  EXPECT_EQ("2026", Run(context, "String(when.getUTCFullYear())"));
  EXPECT_EQ("2026-01-15T12:30:00.000Z", Run(context, "when.toISOString()"));
  EXPECT_EQ("true", Run(context, "String((when + '') === when.toString())"));
  EXPECT_EQ("expando-ok", Run(context, "String(when.settings)"));
  EXPECT_EQ("true", Run(context, "String('settings' in when)"));
  EXPECT_EQ("undefined:false:undefined:false", Run(context, R"JS(
    [
      typeof when.setTime,
      'setTime' in when,
      typeof when.setFullYear,
      'setFullYear' in when,
    ].join(':')
  )JS"));

  // RegExp: properties, global exec() loop advancing sandbox-local lastIndex
  // without mutating main world, Symbol.match/matchAll/replace/search/split,
  // and hidden compile().
  EXPECT_EQ("true", Run(context, "String(pat instanceof RegExp)"));
  EXPECT_EQ("foo(\\d+)", Run(context, "pat.source"));
  EXPECT_EQ("gi", Run(context, "pat.flags"));
  EXPECT_EQ("true:true", Run(context, "pat.global + ':' + pat.ignoreCase"));
  EXPECT_EQ("/foo(\\d+)/gi", Run(context, "pat.toString()"));
  EXPECT_EQ("undefined:false",
            Run(context, "typeof pat.compile + ':' + ('compile' in pat)"));
  EXPECT_EQ("1,2", Run(context, R"JS(
    (() => {
      const found = [];
      let match;
      while ((match = pat.exec('foo1 bar FOO2')) !== null) {
        found.push(match[1]);
        if (found.length > 5) break;
      }
      return found.join(',');
    })()
  )JS"));
  EXPECT_EQ("true", Run(context, "String(pat.test('FOO42'))"));
  EXPECT_EQ("FOO1,foo2", Run(context, "'FOO1 bar foo2'.match(pat).join(',')"));
  EXPECT_EQ("1,2", Run(context,
                       "[...'FOO1 bar foo2'.matchAll(pat)].map(match => "
                       "match[1]).join(',')"));
  EXPECT_EQ("X bar X", Run(context, "'FOO1 bar foo2'.replace(pat, 'X')"));
  EXPECT_EQ("4", Run(context, "String('bar FOO9'.search(pat))"));
  EXPECT_EQ("a,1,b,2,c", Run(context, "'aFOO1bfoo2c'.split(pat).join(',')"));

  // Error: standard name/message/code/toString, stack frames formatted without
  // running Error.prepareStackTrace, and Error subclass defaults to "Error".
  EXPECT_EQ("true", Run(context, "String(boom instanceof Error)"));
  EXPECT_EQ("TypeError", Run(context, "boom.name"));
  EXPECT_EQ("bad input", Run(context, "boom.message"));
  EXPECT_EQ("E_BAD", Run(context, "boom.code"));
  EXPECT_EQ("TypeError: bad input", Run(context, "boom.toString()"));
  EXPECT_EQ("true", Run(context, R"JS(
    String(
      typeof boom.stack === 'string' &&
      boom.stack.includes('TypeError: bad input') &&
      boom.stack.includes('createBoom') &&
      !boom.stack.includes('HIJACKED')
    )
  )JS"));
  EXPECT_EQ("Error", Run(context, "subErr.name"));

  // URL: all components including username/password/searchParams, own expandos
  // in ownKeys, and frozen read-only searchParams.
  EXPECT_EQ("https://alice:secret@example.com:8443/shop/cart?a=1&a=2&b=3#top",
            Run(context, "link.href"));
  EXPECT_EQ("https://example.com:8443", Run(context, "link.origin"));
  EXPECT_EQ("https:", Run(context, "link.protocol"));
  EXPECT_EQ("alice", Run(context, "link.username"));
  EXPECT_EQ("secret", Run(context, "link.password"));
  EXPECT_EQ("example.com", Run(context, "link.hostname"));
  EXPECT_EQ("8443", Run(context, "link.port"));
  EXPECT_EQ("/shop/cart", Run(context, "link.pathname"));
  EXPECT_EQ("?a=1&a=2&b=3", Run(context, "link.search"));
  EXPECT_EQ("#top", Run(context, "link.hash"));
  EXPECT_EQ("true", Run(context, "String(link.toString() === link.href)"));
  EXPECT_EQ("true",
            Run(context,
                "String(JSON.stringify(link) === JSON.stringify(link.href))"));
  EXPECT_EQ("1:1,2:true:false:3:a=1&a=2&b=3", Run(context, R"JS(
    [
      link.searchParams.get('a'),
      link.searchParams.getAll('a').join(','),
      link.searchParams.has('b', '3'),
      link.searchParams.has('missing'),
      link.searchParams.size,
      link.searchParams.toString(),
    ].join(':')
  )JS"));
  EXPECT_EQ("true", Run(context, R"JS(
    String(
      Object.keys(link).includes('pathname') &&
      Object.keys(link).includes('username') &&
      Object.keys(link).includes('searchParams') &&
      Object.keys(link).includes('customTag') &&
      link.customTag === 'nav' &&
      ('href' in link)
    )
  )JS"));

  // Main-world RegExp lastIndex, Date, and traps are untouched.
  EXPECT_EQ("0:2026:0", Run(main_context,
                            "window.pat.lastIndex + ':' +"
                            "    window.when.getUTCFullYear() + ':' +"
                            "    window.traps.length"));
}

TEST_F(SandboxWorldObjectMirrorTest, BinaryBuffersAndViewsReadOnly) {
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  EXPECT_EQ("setup", Run(main_context, R"JS(
    const buf = new ArrayBuffer(16);
    const bytes = new Uint8Array(buf);
    for (let i = 0; i < 16; i++) {
      bytes[i] = i + 1;
    }
    window.rawBuf = buf;
    window.u8 = new Uint8Array(buf, 2, 4);
    window.onHeapU8 = new Uint8Array([10, 20, 30]);
    window.f16 = new Float16Array([1.5, -0.5]);
    window.f64 = new Float64Array([1.5, -2.25]);
    window.bi64 = new BigInt64Array([1234567890123456n]);
    window.dv = new DataView(buf, 4, 8);
    window.dv.settings = 'expando-ok';

    // DataView buffer with known float32/float64/bigint64/biguint64 payloads.
    const dvPayload = new ArrayBuffer(24);
    const dvInit = new DataView(dvPayload);
    dvInit.setFloat32(0, 3.5, true);
    dvInit.setFloat64(4, -12.75, false);
    dvInit.setBigInt64(12, -987654321012345n, true);
    window.dvTypes = new DataView(dvPayload);

    // Detached buffer and views.
    const toDetach = new ArrayBuffer(8);
    window.detachedTa = new Uint8Array(toDetach);
    window.detachedDv = new DataView(toDetach);
    toDetach.transfer();
    window.detachedBuf = toDetach;

    // Resizable ArrayBuffer + length-tracking TypedArray view.
    window.resBuf = new ArrayBuffer(4, {maxByteLength: 16});
    window.resView = new Uint8Array(window.resBuf);
    window.resView.set([11, 22, 33, 44]);

    // Buffer exceeding the 64 MiB per-slice sandbox read limit.
    window.hugeBuf = new ArrayBuffer(65 * 1024 * 1024);
    new Uint8Array(window.hugeBuf, 0, 4).set([7, 8, 9, 10]);

    // Blink-created TypedArray (TextEncoder).
    window.encoded = new TextEncoder().encode('abc');
    'setup';
  )JS"));

  // Attach a SharedArrayBuffer and a cross-realm ArrayBuffer from C++ so the
  // test runs without COOP/COEP headers or subframe creation.
  {
    v8::Context::Scope main_scope(main_context);
    v8::MicrotasksScope microtasks_scope(
        main_context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    auto sab = v8::SharedArrayBuffer::New(isolate, 4);
    std::optional<base::span<uint8_t>> sab_span =
        sab->GetBackingStore()->MutableByteSpan();
    ASSERT_TRUE(sab_span.has_value());
    base::span<uint8_t> dst(*sab_span);
    dst[0] = 41;
    dst[1] = 42;
    dst[2] = 43;
    dst[3] = 44;
    ASSERT_TRUE(
        main_context->Global()
            ->Set(main_context, V8AtomicString(isolate, "sharedBuf"), sab)
            .FromMaybe(false));

    auto other_realm = v8::Context::New(isolate);
    v8::Local<v8::ArrayBuffer> other_buf;
    {
      v8::Context::Scope other_scope(other_realm);
      other_buf = v8::ArrayBuffer::New(isolate, 8);
    }
    ASSERT_TRUE(main_context->Global()
                    ->Set(main_context,
                          V8AtomicString(isolate, "crossRealmBuf"), other_buf)
                    .FromMaybe(false));
  }

  SandboxWorldContext* sandbox_context =
      SandboxWorldContext::Create(GetFrame(), "test world");
  ASSERT_TRUE(sandbox_context);
  v8::Local<v8::Context> context =
      sandbox_context->GetScriptState()->GetContext();

  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      'use strict';
      const throwsNamed = (fn, errName) => {
        try { fn(); return false; } catch (err) { return err.name === errName; }
      };

      const copiedBuf = rawBuf.slice(0, 4);
      new Uint8Array(copiedBuf)[0] = 255;
      const copiedTa = u8.slice(1, 3);
      copiedTa[0] = 99;
      const copiedOnHeap = onHeapU8.slice(1);
      copiedOnHeap[0] = 99;

      // Negative non-integer slice bounds truncate toward zero first.
      const negZeroSlice = new Uint8Array(rawBuf.slice(-0.5));
      const negOneSlice = new Uint8Array(rawBuf.slice(-1.5));

      // SharedArrayBuffer exposes growable (not resizable/detached) and slices
      // into an isolated sandbox ArrayBuffer.
      const sabSlice = new Uint8Array(sharedBuf.slice(1, 3));

      // Direct constructor wrapping of mirrored ArrayBuffer does not work;
      // rawBuf.slice() is the supported copy-out path.
      const directUint8 = new Uint8Array(rawBuf);

      const iter = u8[Symbol.iterator]();

      return String(
        rawBuf instanceof ArrayBuffer &&
        Object.prototype.toString.call(rawBuf) === '[object ArrayBuffer]' &&
        rawBuf.byteLength === 16 &&
        rawBuf.detached === false &&
        typeof rawBuf.transfer === 'undefined' &&
        typeof rawBuf.resize === 'undefined' &&
        !('transfer' in rawBuf) &&
        !('resize' in rawBuf) &&
        copiedBuf instanceof ArrayBuffer &&
        copiedBuf.byteLength === 4 &&
        negZeroSlice.length === 16 &&
        negZeroSlice[0] === 1 &&
        negOneSlice.length === 1 &&
        negOneSlice[0] === 16 &&
        directUint8.length === 0 &&
        throwsNamed(() => new DataView(rawBuf), 'TypeError') &&
        sharedBuf instanceof SharedArrayBuffer &&
        Object.prototype.toString.call(sharedBuf) ===
            '[object SharedArrayBuffer]' &&
        sharedBuf.byteLength === 4 &&
        sharedBuf.maxByteLength === 4 &&
        sharedBuf.growable === false &&
        !('resizable' in sharedBuf) &&
        !('detached' in sharedBuf) &&
        sabSlice.join(',') === '42,43' &&
        u8 instanceof Uint8Array &&
        Object.prototype.toString.call(u8) === '[object Uint8Array]' &&
        u8.length === 4 &&
        u8.byteOffset === 2 &&
        u8.BYTES_PER_ELEMENT === 1 &&
        u8.buffer === rawBuf &&
        u8[0] === 3 &&
        u8[3] === 6 &&
        ('2' in u8) &&
        !('4' in u8) &&
        Object.keys(u8).join(',') === '0,1,2,3' &&
        Object.getPrototypeOf(iter) === Iterator.prototype &&
        [...u8].join(',') === '3,4,5,6' &&
        u8.slice().join(',') === '3,4,5,6' &&
        copiedTa instanceof Uint8Array &&
        copiedTa.length === 2 &&
        copiedTa[1] === 5 &&
        copiedOnHeap.join(',') === '99,30' &&
        onHeapU8[1] === 20 &&
        typeof u8.set === 'undefined' &&
        typeof u8.fill === 'undefined' &&
        typeof u8.subarray === 'undefined' &&
        typeof u8.indexOf === 'undefined' &&
        !('set' in u8) &&
        !('indexOf' in u8) &&
        throwsNamed(() => { u8[0] = 77; }, 'TypeError') &&
        f16 instanceof Float16Array &&
        f16[0] === 1.5 &&
        f16[1] === -0.5 &&
        [...f16].join(',') === '1.5,-0.5' &&
        f64 instanceof Float64Array &&
        f64[0] === 1.5 &&
        f64[1] === -2.25 &&
        bi64 instanceof BigInt64Array &&
        bi64[0] === 1234567890123456n &&
        dv instanceof DataView &&
        Object.prototype.toString.call(dv) === '[object DataView]' &&
        dv.byteLength === 8 &&
        dv.byteOffset === 4 &&
        dv.buffer === rawBuf &&
        dv.settings === 'expando-ok' &&
        dv.getUint8(0) === 5 &&
        dv.getUint8(-0.5) === 5 &&
        dv.getUint16(0, false) === 0x0506 &&
        dv.getUint16(0, true) === 0x0605 &&
        typeof dv.setUint8 === 'undefined' &&
        typeof dv.setUint32 === 'undefined' &&
        !('setUint8' in dv) &&
        throwsNamed(() => dv.getUint8(-1), 'RangeError') &&
        throwsNamed(() => dv.getUint8(8), 'RangeError') &&
        throwsNamed(() => dv.getUint8(1e30), 'RangeError') &&
        throwsNamed(() => dv.getUint8(Infinity), 'RangeError') &&
        dvTypes.getFloat32(0, true) === 3.5 &&
        dvTypes.getFloat64(4, false) === -12.75 &&
        dvTypes.getBigInt64(12, true) === -987654321012345n &&
        dvTypes.getBigUint64(12, true) ===
            BigInt.asUintN(64, -987654321012345n) &&
        detachedBuf.detached === true &&
        detachedBuf.byteLength === 0 &&
        throwsNamed(() => detachedBuf.slice(), 'TypeError') &&
        detachedTa[0] === undefined &&
        throwsNamed(() => detachedTa.slice(), 'TypeError') &&
        throwsNamed(() => detachedDv.getUint8(0), 'TypeError') &&
        resBuf.resizable === true &&
        resBuf.byteLength === 4 &&
        resBuf.maxByteLength === 16 &&
        resView.length === 4 &&
        [...resView].join(',') === '11,22,33,44' &&
        throwsNamed(() => hugeBuf.slice(), 'RangeError') &&
        new Uint8Array(hugeBuf.slice(0, 4)).join(',') === '7,8,9,10' &&
        encoded instanceof Uint8Array &&
        [...encoded].join(',') === '97,98,99' &&
        typeof crossRealmBuf === 'undefined'
      );
    })();
  )JS"));

  // Resizing the main-world resizable ArrayBuffer is reflected in the
  // length-tracking view without recreating the proxy.
  EXPECT_EQ("resized", Run(main_context, R"JS(
    resBuf.resize(6);
    resView[4] = 55;
    resView[5] = 66;
    'resized';
  )JS"));
  EXPECT_EQ("6:11,22,33,44,55,66",
            Run(context, "resBuf.byteLength + ':' + [...resView].join(',')"));

  // Main-world backing bytes remain completely unmodified.
  EXPECT_EQ("1:3:4:20",
            Run(main_context,
                "new Uint8Array(rawBuf)[0] + ':' + u8[0] + ':' + u8[1] + ':' +"
                "    onHeapU8[1]"));
}

TEST_F(SandboxWorldObjectMirrorTest, GetComputedStyleReadOnly) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #box {
        display: block;
        float: left;
        color: rgb(1, 2, 3);
        background-color: rgb(4, 5, 6);
        --accent: hotpink;
      }
      #box::before {
        content: 'hi';
        color: rgb(7, 8, 9);
      }
    </style>
    <div id='box'>hello</div><div id='host'></div>
  )HTML");
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();
  EXPECT_EQ("setup", Run(main_context, R"JS(
    document.getElementById('host')
        .attachShadow({mode: 'closed'}).innerHTML = '<span>shadow</span>';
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
      const box = document.querySelector('#box');
      const textNode = box.firstChild;
      const shadowRoot = document.querySelector('#host').shadowRoot;
      const style = getComputedStyle(box);
      const before = getComputedStyle(box, '::before');
      const invalidPseudo = getComputedStyle(box, '::nonexistent');
      const keys = Object.keys(style);
      const json = JSON.parse(JSON.stringify(style));
      const colorDesc = Object.getOwnPropertyDescriptor(style, 'color');
      const accentDesc = Object.getOwnPropertyDescriptor(style, '--accent');
      const idx0Desc = Object.getOwnPropertyDescriptor(style, '0');
      const iter = style[Symbol.iterator]();
      const spread = [...style];
      const forOfFirst = (() => {
        for (const prop of style) {
          return prop;
        }
        return '';
      })();

      return String(
        Object.prototype.toString.call(style) ===
            '[object CSSStyleDeclaration]' &&
        style.display === 'block' &&
        style.cssFloat === 'left' &&
        ('cssFloat' in style) &&
        style.color === 'rgb(1, 2, 3)' &&
        style.backgroundColor === 'rgb(4, 5, 6)' &&
        style.getPropertyValue('background-color') === 'rgb(4, 5, 6)' &&
        style['background-color'] === 'rgb(4, 5, 6)' &&
        style.getPropertyValue('--accent').trim() === 'hotpink' &&
        style['--accent'].trim() === 'hotpink' &&
        ('--accent' in style) &&
        !('--missing' in style) &&
        typeof style.length === 'number' &&
        style.length > 0 &&
        typeof style.item(0) === 'string' &&
        style.item(0).length > 0 &&
        style[0] === style.item(0) &&
        ('0' in style) &&
        !(String(style.length) in style) &&
        style[style.length] === undefined &&
        keys.length === style.length &&
        keys.includes('color') &&
        keys.includes('--accent') &&
        json.color === 'rgb(1, 2, 3)' &&
        colorDesc && colorDesc.value === 'rgb(1, 2, 3)' &&
        colorDesc.writable === false && colorDesc.enumerable === true &&
        accentDesc && accentDesc.value.trim() === 'hotpink' &&
        idx0Desc && idx0Desc.value === style[0] &&
        Object.getPrototypeOf(iter) === Iterator.prototype &&
        spread.length === style.length &&
        spread[0] === style[0] &&
        forOfFirst === style[0] &&
        ('color' in style) &&
        ('getPropertyValue' in style) &&
        (Symbol.iterator in style) &&
        typeof style.setProperty === 'undefined' &&
        typeof style.removeProperty === 'undefined' &&
        !('setProperty' in style) &&
        before.color === 'rgb(7, 8, 9)' &&
        invalidPseudo.length === 0 &&
        invalidPseudo.color === '' &&
        throwsTypeError(() => { style.color = 'red'; }) &&
        throwsTypeError(() => getComputedStyle({})) &&
        throwsTypeError(() => getComputedStyle(document)) &&
        throwsTypeError(() => getComputedStyle(textNode)) &&
        throwsTypeError(() => getComputedStyle(shadowRoot))
      );
    })();
  )JS"));

  // A SandboxWorldNode belonging to a different SandboxWorldContext is
  // rejected by getComputedStyle().
  Persistent<SandboxWorldContext> other_sandbox =
      SandboxWorldContext::Create(GetFrame(), "other world");
  ASSERT_TRUE(other_sandbox);
  {
    v8::Local<v8::Value> foreign_v8;
    {
      v8::Local<v8::Context> other_ctx =
          other_sandbox->GetScriptState()->GetContext();
      v8::Context::Scope other_scope(other_ctx);
      SandboxWorldNode* foreign_node = other_sandbox->Wrap(
          GetDocument().getElementById(AtomicString("box")));
      ASSERT_TRUE(foreign_node);
      foreign_v8 = ToV8Traits<SandboxWorldNode>::ToV8(
          other_sandbox->GetScriptState(), foreign_node);
    }
    v8::Context::Scope scope(context);
    v8::MicrotasksScope microtasks_scope(
        context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    ASSERT_TRUE(
        context->Global()
            ->Set(context, V8AtomicString(isolate, "foreignBox"), foreign_v8)
            .FromMaybe(false));
  }
  EXPECT_EQ("TypeError", Run(context, R"JS(
    (() => {
      try {
        getComputedStyle(foreignBox);
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })();
  )JS"));

  // Retaining only the iterator (after the style proxy is dropped) keeps its
  // backing CSSComputedStyleDeclaration alive across GC and dead-entry sweeps.
  EXPECT_EQ("detached", Run(context, R"JS(
    globalThis.detachedIter =
        getComputedStyle(document.querySelector('#box'))[Symbol.iterator]();
    'detached';
  )JS"));
  CollectGarbage(isolate);
  EXPECT_EQ("true", Run(context, R"JS(
    (() => {
      const box = document.querySelector('#box');
      for (let i = 0; i < 300; ++i) {
        getComputedStyle(box);
      }
      const step = detachedIter.next();
      return String(!step.done && typeof step.value === 'string' &&
                    step.value.length > 0);
    })();
  )JS"));

  // Destroying the world makes retained style proxies, iterators, and
  // getComputedStyle throw the destroyed-world error.
  EXPECT_EQ("saved", Run(context, R"JS(
    globalThis.savedStyle = getComputedStyle(document.querySelector('#box'));
    globalThis.savedStyleIter = savedStyle[Symbol.iterator]();
    'saved';
  )JS"));
  NavigateTo(KURL("https://other.example/"));
  ASSERT_FALSE(sandbox_context->IsAlive());
  EXPECT_EQ("TypeError: The sandbox world is destroyed.",
            Run(context, "try { savedStyle.color; 'ok' } catch (e) { e }"));
  EXPECT_EQ(
      "TypeError: The sandbox world is destroyed.",
      Run(context, "try { savedStyleIter.next(); 'ok' } catch (e) { e }"));
  EXPECT_EQ(
      "TypeError: The sandbox world is destroyed.",
      Run(context, "try { getComputedStyle(null); 'ok' } catch (e) { e }"));
}

// Verifies that main-world URLSearchParams instances mirror as live read-only
// proxies (supporting reads, USVString surrogate normalization, lazy live
// iteration, own expandos, and live main-world updates while omitting mutators,
// rejecting writes, avoiding main-world traps/getters, hiding cross-realm
// instances, and throwing after world destruction).
TEST_F(SandboxWorldObjectMirrorTest, URLSearchParamsReadOnly) {
  v8::Isolate* isolate = GetFrame().DomWindow()->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> main_context =
      ToScriptStateForMainWorld(&GetFrame())->GetContext();

  EXPECT_EQ("setup", Run(main_context, R"JS(
    window.mainCalls = 0;
    window.params = new URLSearchParams(
        'a=1&a=2&b=hello+world&flag&empty=&\uD800=\uDC00');
    window.params.tag = 'custom';
    Object.defineProperty(window.params, 'trap', {
      get() { window.mainCalls++; return 'bad'; },
      enumerable: true,
    });
    window.params.get = () => { window.mainCalls++; return 'hijacked'; };
    window.freshParams = new URLSearchParams('k=v');
    window.holder = {nested: new URLSearchParams('x=1')};
    window.proxiedParams = new Proxy(new URLSearchParams('p=7'), {
      get(t, p, r) { window.mainCalls++; return Reflect.get(t, p, r); },
      has(t, p) { window.mainCalls++; return Reflect.has(t, p); },
      ownKeys(t) { window.mainCalls++; return Reflect.ownKeys(t); },
    });
    window.linkedUrl = new URL('https://example.test/?q=init');
    window.linkedSp = window.linkedUrl.searchParams;
    'setup';
  )JS"));

  // Attach a cross-realm URLSearchParams from a separate isolated world.
  {
    DOMWrapperWorld* other_world =
        DOMWrapperWorld::EnsureIsolatedWorld(isolate, 2);
    ASSERT_TRUE(other_world);
    v8::Local<v8::Context> other_context =
        ToScriptState(&GetFrame(), *other_world)->GetContext();
    v8::Local<v8::Value> other_params;
    {
      v8::Context::Scope other_scope(other_context);
      v8::MicrotasksScope other_microtasks(
          other_context, v8::MicrotasksScope::kRunMicrotasks);
      v8::Local<v8::Script> script;
      ASSERT_TRUE(
          v8::Script::Compile(other_context,
                              V8String(isolate, "new URLSearchParams('r=1')"))
              .ToLocal(&script));
      ASSERT_TRUE(script->Run(other_context).ToLocal(&other_params));
    }
    v8::Context::Scope main_scope(main_context);
    v8::MicrotasksScope microtasks_scope(
        main_context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    ASSERT_TRUE(main_context->Global()
                    ->Set(main_context,
                          V8AtomicString(isolate, "crossRealmParams"),
                          other_params)
                    .FromMaybe(false));
    v8::Local<v8::Value> holder_val;
    ASSERT_TRUE(main_context->Global()
                    ->Get(main_context, V8AtomicString(isolate, "holder"))
                    .ToLocal(&holder_val));
    ASSERT_TRUE(holder_val.As<v8::Object>()
                    ->Set(main_context, V8AtomicString(isolate, "crossRealm"),
                          other_params)
                    .FromMaybe(false));
  }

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
      const thisObj = {marker: 1};
      const visited = [];
      let allThisMatch = true;
      let allReceiverMatch = true;
      params.forEach(function(v, k, recv) {
        if (this !== thisObj) allThisMatch = false;
        if (recv !== params) allReceiverMatch = false;
        visited.push(k + '=' + v);
      }, thisObj);
      const freshIter = freshParams.entries();
      const iterProto = Object.getPrototypeOf(Object.getPrototypeOf([].keys()));
      const checks = [
        ['noGlobalCtor', typeof URLSearchParams === 'undefined'],
        ['tag',
         Object.prototype.toString.call(params) === '[object URLSearchParams]'],
        ['size', params.size === 6],
        ['get', params.get('a') === '1' &&
                params.get('b') === 'hello world' &&
                params.get('flag') === '' &&
                params.get('empty') === '' &&
                params.get('missing') === null],
        ['usvSurrogates', params.get('\uD800') === '\uFFFD' &&
                          params.getAll('\uD800').join(',') === '\uFFFD' &&
                          params.has('\uD800', '\uDC00') === true],
        ['getAll', params.getAll('a').join(',') === '1,2' &&
                   params.getAll('missing').length === 0],
        ['has', params.has('a') === true &&
                params.has('a', undefined) === true &&
                params.has('a', '2') === true &&
                params.has('a', '9') === false &&
                params.has('z') === false],
        ['toString', params.toString() ===
                     'a=1&a=2&b=hello+world&flag=&empty=&%EF%BF%BD=%EF%BF%BD'],
        ['entries', JSON.stringify([...freshParams]) === '[["k","v"]]' &&
                    freshParams.entries.name === 'entries' &&
                    JSON.stringify([...freshIter]) === '[["k","v"]]'],
        ['iteratorIdentity', params[Symbol.iterator] === params.entries &&
                             params.get === params.get &&
                             Object.getPrototypeOf(params.keys()) ===
                                 iterProto],
        ['keys', [...params.keys()].join(',') === 'a,a,b,flag,empty,\uFFFD'],
        ['values', [...params.values()].join(',') ===
                   '1,2,hello world,,,\uFFFD'],
        ['forEach', allThisMatch && allReceiverMatch &&
                    visited.join('&') ===
                    'a=1&a=2&b=hello world&flag=&empty=&\uFFFD=\uFFFD'],
        ['expandoAndKeys', params.tag === 'custom' &&
                           params.trap === undefined &&
                           Object.keys(params).includes('tag')],
        ['hasTrap', 'size' in params && 'get' in params &&
                    !('append' in params) && !('set' in params) &&
                    !('delete' in params) && !('sort' in params)],
        ['mutatorsAbsent',
         typeof params.append === 'undefined' &&
         typeof params.set === 'undefined' &&
         typeof params.delete === 'undefined' &&
         typeof params.sort === 'undefined'],
        ['writesRejected',
         throwsTypeError(() => { params.tag = 'x'; }) &&
         throwsTypeError(() => { delete params.tag; }) &&
         throwsTypeError(() => {
           Object.defineProperty(params, 'n', {value: 1});
         })],
        ['missingArgThrows', throwsTypeError(() => { params.get(); }) &&
                             throwsTypeError(() => { params.getAll(); }) &&
                             throwsTypeError(() => { params.has(); }) &&
                             throwsTypeError(() => { params.forEach(); }) &&
                             throwsTypeError(() => { params.forEach(123); })],
        ['nestedAndProxy', holder.nested.get('x') === '1' &&
                           proxiedParams.get('p') === '7' &&
                           [...proxiedParams.keys()].join(',') === 'p'],
        ['crossRealmHidden', typeof crossRealmParams === 'undefined' &&
                             typeof holder.crossRealm.get === 'undefined' &&
                             Object.keys(holder.crossRealm).length === 0],
        ['linkedSpInit', linkedSp.get('q') === 'init'],
      ];
      return checks.filter(([, ok]) => !ok).map(([name]) => name).join(',');
    })();
  )JS"));

  // Main-world traps/getters did not run and window.params is unmodified.
  EXPECT_EQ("0:custom:6", Run(main_context, R"JS(
    window.mainCalls + ':' + window.params.tag + ':' + window.params.size;
  )JS"));

  // Live updates in the main world (direct and via URL.search) are reflected.
  EXPECT_EQ("updated", Run(main_context, R"JS(
    window.params.append('c', '3');
    window.linkedUrl.search = '?q=updated';
    'updated';
  )JS"));
  EXPECT_EQ("7:3:updated", Run(context, R"JS(
    params.size + ':' + params.get('c') + ':' + linkedSp.get('q');
  )JS"));

  // Destroying the world makes retained proxies, detached methods, and
  // iterators throw.
  EXPECT_EQ("saved", Run(context, R"JS(
    globalThis.savedParams = params;
    globalThis.savedGet = params.get;
    globalThis.savedIter = params.entries();
    'saved';
  )JS"));
  NavigateTo(KURL("https://other.example/"));
  ASSERT_FALSE(sandbox_context->IsAlive());
  EXPECT_EQ("TypeError: The sandbox world is destroyed.",
            Run(context, "try { savedParams.get('a'); 'ok' } catch (e) { e }"));
  EXPECT_EQ("TypeError: The sandbox world is destroyed.",
            Run(context, "try { savedGet('a'); 'ok' } catch (e) { e }"));
  EXPECT_EQ("TypeError: The sandbox world is destroyed.",
            Run(context, "try { savedIter.next(); 'ok' } catch (e) { e }"));
}

}  // namespace blink
