// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_H_

#include <cstdint>

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror_builtins.h"
#include "third_party/blink/renderer/platform/bindings/scoped_persistent.h"
#include "third_party/blink/renderer/platform/bindings/trace_wrapper_v8_reference.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8-forward.h"

namespace blink {

class SandboxWorldContext;
class ScriptState;

// Single centralized C++ sink that mediates cross-world reads between a
// sandbox world and the main world.
//
// Invariants enforced at the sink:
// - Never executes main-world JavaScript, JS getters (AccessorPair), native
//   C++ callbacks (AccessorInfo), Proxy traps, or lookup interceptors.
// - Never exposes callable main-world functions or non-Node Blink wrappers.
// - Uses phantom weak references so unreferenced proxies and stale main-world
//   graphs can be garbage-collected, while preserving identity for live graphs
//   and clearing all target references when the owning world is destroyed.
class CORE_EXPORT SandboxWorldObjectMirror final
    : public GarbageCollected<SandboxWorldObjectMirror> {
 public:
  explicit SandboxWorldObjectMirror(SandboxWorldContext* context);

  // Mirrors any raw main-world v8::Value into the sandbox world.
  v8::MaybeLocal<v8::Value> MirrorValue(ScriptState* sandbox_state,
                                        v8::Local<v8::Context> main_context,
                                        v8::Local<v8::Value> raw_value);

  // Non-executing single-sink property helpers used by Proxy traps as well.
  // If `out_had_exception` is non-null, it is set to true when execution
  // termination or a stack overflow RangeError was rethrown into `isolate`.
  bool TryReadOwnDataProperty(v8::Isolate* isolate,
                              v8::Local<v8::Context> main_context,
                              v8::Local<v8::Object> target,
                              v8::Local<v8::String> key,
                              v8::Local<v8::Value>& out_value,
                              bool* out_had_exception = nullptr) const;
  bool EnumerateOwnDataPropertyNames(v8::Isolate* isolate,
                                     v8::Local<v8::Context> main_context,
                                     v8::Local<v8::Object> target,
                                     Vector<String>& out_names) const;

  SandboxWorldContext* Context() const { return context_.Get(); }

  // Looks up the internal cell attached via a non-forgeable v8::Private symbol
  // on a Proxy target so a single shared handler serves all mirrored objects.
  v8::Local<v8::Value> GetCellFromProxyTarget(
      v8::Isolate* isolate,
      v8::Local<v8::Context> ctx,
      v8::Local<v8::Object> proxy_target);

  // Releases all cached main-world object references on world teardown.
  void Invalidate(v8::Isolate* isolate);

  void Trace(Visitor*) const;

 private:
  using TargetKind = blink::sandbox_world_object_mirror_internal::TargetKind;

  struct MirrorEntry final : public GarbageCollected<MirrorEntry> {
    ScopedPersistent<v8::Object> target;
    ScopedPersistent<v8::Object> cell;
    ScopedPersistent<v8::Proxy> proxy;
    void ClearHandles();
    void Trace(Visitor* visitor) const;
  };

  struct ObjectBucket final : public GarbageCollected<ObjectBucket> {
    HeapVector<Member<MirrorEntry>> entries;
    void Trace(Visitor* visitor) const;
  };

  void SweepDeadEntries();
  v8::Local<v8::ObjectTemplate> GetOrCreateCellTemplate(v8::Isolate* isolate);
  v8::Local<v8::Private> GetOrCreateCellPrivateKey(v8::Isolate* isolate);
  v8::MaybeLocal<v8::Object> GetOrCreateSharedHandler(
      ScriptState* sandbox_state);
  v8::MaybeLocal<v8::Proxy> WrapObjectAsProxy(
      ScriptState* sandbox_state,
      v8::Local<v8::Context> main_context,
      v8::Local<v8::Object> target);
  v8::MaybeLocal<v8::Proxy> CreateOpaqueProxy(ScriptState* sandbox_state);
  v8::MaybeLocal<v8::Proxy> CreateProxyForTarget(
      ScriptState* sandbox_state,
      v8::Local<v8::Object> target,
      TargetKind kind,
      v8::Local<v8::Object>& out_cell);

  Member<SandboxWorldContext> context_;
  HeapHashMap<uint32_t, Member<ObjectBucket>> object_buckets_;
  uint32_t inserts_since_sweep_ = 0;
  ScopedPersistent<v8::ObjectTemplate> cell_template_;
  ScopedPersistent<v8::Private> cell_private_key_;
  TraceWrapperV8Reference<v8::Object> shared_handler_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_H_
