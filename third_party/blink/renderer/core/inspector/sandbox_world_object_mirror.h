// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_H_

#include <cstdint>

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror_util.h"
#include "third_party/blink/renderer/platform/bindings/scoped_persistent.h"
#include "third_party/blink/renderer/platform/bindings/trace_wrapper_v8_reference.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "v8/include/v8-forward.h"

namespace blink {

class CSSComputedStyleDeclaration;
class Element;
class Node;
class SandboxWorldContext;
class ScriptValue;

// Single centralized C++ sink that mediates all cross-world reads between a
// sandbox world and the main world. Every unresolved global lookup (`foo`,
// `window.foo`, `globalThis.foo`), DOM node expando lookup
// (`el.__reactFiber$1`), computed style read (`getComputedStyle(el)`), and
// nested object/array/Map/Set/built-in property access flows through this
// class.
//
// Invariants enforced at the sink:
// - Never executes main-world JavaScript, JS getters (AccessorPair), native
//   C++ callbacks (AccessorInfo), Proxy traps, or lookup interceptors.
// - Never exposes callable main-world functions or non-Node Blink wrappers.
// - Filters out Blink WebIDL globals (fetch, XMLHttpRequest, Node, CSS,
//   WebAssembly, etc.) while keeping `window === self === globalThis`.
// - Uses sandbox-local shadow-on-write on `globalThis` (so sloppy-mode writes
//   and top-level `var` create local sandbox properties without modifying the
//   main world), while nested mirrored objects reject all writes.
// - Unwraps main-world JS Proxy objects via non-executing v8::Proxy::GetTarget
//   (loop-bounded and creation-context checked) so reactive stores (Vue 3,
//   Pinia, SolidJS) are readable with zero trap execution. By design, a
//   main-world Proxy and its raw target map to the same sandbox mirror
//   identity (e.g. `proxiedObj === obj` and `proxiedDoc === document`).
// - Uses phantom weak references so unreferenced proxies and stale main-world
//   graphs can be garbage-collected, while preserving identity for live graphs
//   and clearing all target references when the owning world is destroyed.
class CORE_EXPORT SandboxWorldObjectMirror final
    : public GarbageCollected<SandboxWorldObjectMirror> {
 public:
  explicit SandboxWorldObjectMirror(SandboxWorldContext* context);

  // Builds the global ObjectTemplate with a kNonMasking named property
  // interceptor backed by this sink (shadow-on-write on sandbox globalThis).
  static v8::Local<v8::ObjectTemplate> CreateGlobalTemplate(
      v8::Isolate* isolate);

  // Creates a read-only Proxy exposing computed CSS style properties for
  // `element` (and optional `pseudo_element`) without creating a Blink
  // CSSStyleDeclaration V8 wrapper.
  v8::MaybeLocal<v8::Proxy> CreateComputedStyleProxy(
      Element* element,
      const StringView& pseudo_element);

  // Returns the cached CSSComputedStyleDeclaration for a computed-style proxy's
  // cell target, or nullptr if the world was invalidated or the key is invalid.
  CSSComputedStyleDeclaration* GetComputedStyleDeclaration(
      v8::Local<v8::Context> ctx,
      v8::Local<v8::Object> cell_target);

  // Global-level sink operations backing the kNonMasking global interceptor.
  //
  // Returns true if the main-world global has an allowed own data property for
  // `key`. Populates `out_attrs` (if non-null) only when returning true,
  // defaulting to `v8::None` if attribute lookup fails. Sets
  // `*out_had_exception` to true (if non-null) when a fatal or stack-overflow
  // exception is rethrown into `isolate`.
  bool HasGlobalProperty(v8::Isolate* isolate,
                         v8::Local<v8::String> key,
                         v8::PropertyAttribute* out_attrs = nullptr,
                         bool* out_had_exception = nullptr) const;

  // Returns the mirrored value of an allowed own data property on the
  // main-world global, or an empty MaybeLocal if the main-world context is
  // uninitialized, the property is absent/filtered, or reading/mirroring
  // throws. Sets `*out_had_exception` to true (if non-null) when an exception
  // is pending in `isolate`.
  v8::MaybeLocal<v8::Value> GetGlobalProperty(
      v8::Isolate* isolate,
      v8::Local<v8::String> key,
      bool* out_had_exception = nullptr);

  // Appends the names of allowed own data properties on the main-world global
  // to `out_names` without clearing it. Returns true on completion (including
  // when the main-world context is uninitialized), and returns false only if a
  // fatal or stack-overflow exception is rethrown into `isolate`.
  bool EnumerateGlobalPropertyNames(v8::Isolate* isolate,
                                    Vector<String>& out_names) const;

  // DOM-node expando sink operations (called by SandboxWorldNode named getter).
  // `node` may be null (treated as having no expandos); none of these retain
  // `node`.
  //
  // Returns true if `node`'s existing main-world wrapper has an own data
  // property named `name`.
  bool HasNodeExpandoProperty(const Node* node, const StringView& name) const;

  // Returns the mirrored value of an own data property named `name` on `node`'s
  // existing main-world wrapper, or an empty ScriptValue if absent or if the
  // world is destroyed.
  ScriptValue GetNodeExpandoProperty(const Node* node, const StringView& name);

  // Appends the names of own data properties on `node`'s existing main-world
  // wrapper to `out_names` without clearing it.
  void EnumerateNodeExpandoNames(const Node* node,
                                 Vector<String>& out_names) const;

  // Mirrors any raw main-world v8::Value into the sandbox world.
  v8::MaybeLocal<v8::Value> MirrorValue(v8::Local<v8::Context> main_context,
                                        v8::Local<v8::Value> raw_value);

  // Maps a sandbox-world lookup key back to its main-world value in O(1)
  // without allocating or running JS. Returns an empty handle if the key
  // cannot exist in a main-world Map or Set, including opaque proxies returned
  // by CreateOpaqueProxy() (so opaque Map keys always read back as undefined).
  v8::Local<v8::Value> UnwrapSandboxKey(v8::Isolate* isolate,
                                        v8::Local<v8::Value> sandbox_key);

  // Non-executing single-sink property helpers used by Proxy traps as well.
  // If `out_had_exception` is non-null, it is set to true when execution
  // termination or a stack overflow RangeError was rethrown into `isolate`.
  static bool TryReadOwnDataProperty(v8::Isolate* isolate,
                                     v8::Local<v8::Context> main_context,
                                     v8::Local<v8::Object> target,
                                     v8::Local<v8::String> key,
                                     v8::Local<v8::Value>& out_value,
                                     bool* out_had_exception = nullptr);
  static bool EnumerateOwnDataPropertyNames(v8::Isolate* isolate,
                                            v8::Local<v8::Context> main_context,
                                            v8::Local<v8::Object> target,
                                            Vector<String>& out_names);

  SandboxWorldContext* Context() { return context_.Get(); }

  // Looks up the internal cell attached via a non-forgeable v8::Private symbol
  // on a Proxy target so a single shared handler serves all mirrored objects.
  v8::Local<v8::Value> GetCellFromProxyTarget(
      v8::Isolate* isolate,
      v8::Local<v8::Context> ctx,
      v8::Local<v8::Object> proxy_target) const;

  // Creates and tracks an iterator state cell for a lazy collection or
  // TypedArray iterator so Invalidate() clears its main-world reference on
  // teardown.
  v8::MaybeLocal<v8::Object> CreateIteratorStateCell(
      v8::Isolate* isolate,
      v8::Local<v8::Context> sandbox_context,
      v8::Local<v8::Object> raw_items);

  // Releases all cached main-world object references on world teardown.
  void Invalidate(v8::Isolate* isolate);

  void Trace(Visitor*) const;

 private:
  using TargetKind = blink::sandbox_world_object_mirror_internal::TargetKind;

  struct ObjectBucket;
  struct IteratorStateEntry;
  struct ComputedStyleEntry;

  // Reads an allowed own data property from the main-world global `global`.
  // Returns true and writes the raw main-world value to `out_value` when
  // `key` is an allowed own data property; returns false (leaving `out_value`
  // unmodified) when `key` is absent, filtered, or failed. Sets
  // `*out_had_exception` to true (if non-null) when a fatal or stack-overflow
  // exception is rethrown into `isolate`.
  bool TryReadGlobalDataProperty(v8::Isolate* isolate,
                                 v8::Local<v8::Context> main_context,
                                 v8::Local<v8::Object> global,
                                 v8::Local<v8::String> key,
                                 v8::Local<v8::Value>& out_value,
                                 bool* out_had_exception = nullptr) const;
  void SweepDeadEntries();
  v8::Local<v8::ObjectTemplate> GetOrCreateCellTemplate(v8::Isolate* isolate);
  v8::Local<v8::Private> GetOrCreateCellPrivateKey(v8::Isolate* isolate);
  v8::MaybeLocal<v8::Object> GetOrCreateSharedHandler();

  // Looks up an existing main-world wrapper for `node` without allocating one.
  // `node` may be null (returns an empty handle). Writes the owning main-world
  // context to `out_main_context` when initialized.
  v8::Local<v8::Object> GetExistingNodeMainWorldWrapper(
      v8::Isolate* isolate,
      const Node* node,
      v8::Local<v8::Context>& out_main_context) const;
  v8::MaybeLocal<v8::Proxy> WrapObjectAsProxy(
      v8::Local<v8::Context> main_context,
      v8::Local<v8::Object> target);
  v8::MaybeLocal<v8::Proxy> CreateOpaqueProxy();
  v8::MaybeLocal<v8::Proxy> CreateProxyForTarget(
      v8::Local<v8::Object> target,
      TargetKind kind,
      v8::Local<v8::Object>& out_cell);

  Member<SandboxWorldContext> context_;
  HeapHashMap<uint32_t, Member<ObjectBucket>> object_buckets_;
  HeapVector<Member<IteratorStateEntry>> iterator_states_;
  HeapHashMap<uint32_t, Member<ComputedStyleEntry>> style_id_to_computed_style_;
  // Monotonic key allocator for `style_id_to_computed_style_`; `0` and
  // `std::numeric_limits<uint32_t>::max()` are reserved as WTF::HashMap empty
  // and deleted sentinels and are always skipped.
  uint32_t next_computed_style_id_ = 1;
  uint32_t inserts_since_sweep_ = 0;
  ScopedPersistent<v8::ObjectTemplate> cell_template_;
  ScopedPersistent<v8::Private> cell_private_key_;
  TraceWrapperV8Reference<v8::Object> shared_handler_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_H_
