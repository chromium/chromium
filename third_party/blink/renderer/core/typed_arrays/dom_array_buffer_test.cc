// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/thread_pool.h"
#include "gin/array_buffer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_arraybuffer_arraybufferview.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_arraybuffer_arraybufferview_string.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_arraybuffer_string.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_arraybufferallowshared_arraybufferviewallowshared.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_boolean_string.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer_util.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_shared_array_buffer.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_typed_array.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "v8/include/v8.h"

namespace blink {

namespace {

template <typename T, SharedBufferPolicy policy = SharedBufferPolicy::kDisallow>
concept CanCallAsSpan = requires(T t) { AsSpan<policy>(t); };

static_assert(CanCallAsSpan<V8UnionArrayBufferOrArrayBufferView&>);
static_assert(CanCallAsSpan<const V8UnionArrayBufferOrArrayBufferView&>);
static_assert(CanCallAsSpan<V8UnionArrayBufferOrArrayBufferView&,
                            SharedBufferPolicy::kAllow>);
static_assert(
    std::same_as<decltype(AsSpan<SharedBufferPolicy::kDisallow>(
                     std::declval<V8UnionArrayBufferOrArrayBufferView&>())),
                 base::span<uint8_t>>);
static_assert(std::same_as<
              decltype(AsSpan<SharedBufferPolicy::kDisallow>(
                  std::declval<const V8UnionArrayBufferOrArrayBufferView&>())),
              base::span<const uint8_t>>);
static_assert(
    !CanCallAsSpan<V8UnionArrayBufferAllowSharedOrArrayBufferViewAllowShared&,
                   SharedBufferPolicy::kDisallow>);
static_assert(!CanCallAsSpan<
              const V8UnionArrayBufferAllowSharedOrArrayBufferViewAllowShared&,
              SharedBufferPolicy::kDisallow>);
static_assert(
    CanCallAsSpan<V8UnionArrayBufferAllowSharedOrArrayBufferViewAllowShared&,
                  SharedBufferPolicy::kAllow>);
static_assert(CanCallAsSpan<
              const V8UnionArrayBufferAllowSharedOrArrayBufferViewAllowShared&,
              SharedBufferPolicy::kAllow>);
static_assert(CanCallAsSpan<V8UnionArrayBufferOrArrayBufferViewOrString&>);
static_assert(CanCallAsSpan<V8UnionArrayBufferOrString&>);
static_assert(!CanCallAsSpan<V8UnionArrayBufferOrArrayBufferView*>);
static_assert(!CanCallAsSpan<V8UnionBooleanOrString&>);
static_assert(!CanCallAsSpan<const V8UnionBooleanOrString&>);
static_assert(
    !CanCallAsSpan<V8UnionBooleanOrString&, SharedBufferPolicy::kAllow>);
static_assert(!CanCallAsSpan<DOMArrayBuffer&>);

ScriptState* IsolatedWorldScriptState(V8TestingScope& v8_scope,
                                      int32_t world_id) {
  DOMWrapperWorld* world =
      DOMWrapperWorld::EnsureIsolatedWorld(v8_scope.GetIsolate(), world_id);
  v8_scope.GetFrame().GetWindowProxy(*world);
  return ToScriptState(&v8_scope.GetFrame(), *world);
}

v8::MaybeLocal<v8::Value> CallTransfer(ScriptState* script_state,
                                       v8::Local<v8::ArrayBuffer> buffer) {
  v8::Local<v8::Context> context = script_state->GetContext();
  v8::Local<v8::Value> transfer =
      buffer->Get(context, V8String(script_state->GetIsolate(), "transfer"))
          .ToLocalChecked();
  return transfer.As<v8::Function>()->Call(context, buffer, 0, nullptr);
}

}  // namespace

TEST(DOMArrayBufferTest, TransferredArrayBufferIsDetached) {
  test::TaskEnvironment task_environment;
  V8TestingScope v8_scope;
  ArrayBufferContents src(10, 4, ArrayBufferContents::kNotShared,
                          ArrayBufferContents::kZeroInitialize);
  void* original_data = src.Data();
  auto* buffer = DOMArrayBuffer::Create(std::move(src));
  ArrayBufferContents dst;
  ASSERT_TRUE(buffer->Transfer(v8_scope.GetIsolate(), dst,
                               v8_scope.GetExceptionState()));
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  ASSERT_EQ(true, buffer->IsDetached());
  EXPECT_EQ(nullptr, buffer->Data());
  EXPECT_EQ(0u, buffer->ByteLength());
  EXPECT_TRUE(dst.IsValid());
  EXPECT_EQ(original_data, dst.Data());
}

TEST(DOMArrayBufferTest, TransferredEmptyArrayBufferIsDetached) {
  test::TaskEnvironment task_environment;
  V8TestingScope v8_scope;
  auto* buffer = DOMArrayBuffer::Create(0, 1);
  ASSERT_FALSE(buffer->IsDetached());
  ArrayBufferContents dst;
  ASSERT_TRUE(buffer->Transfer(v8_scope.GetIsolate(), dst,
                               v8_scope.GetExceptionState()));
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  ASSERT_EQ(true, buffer->IsDetached());
  EXPECT_TRUE(dst.IsValid());
}

TEST(DOMArrayBufferTest, WrapDetached) {
  test::TaskEnvironment task_environment;
  V8TestingScope v8_scope;
  ArrayBufferContents src;
  auto* buffer = DOMArrayBuffer::Create(src);
  EXPECT_TRUE(buffer->IsDetached());
  v8::Local<v8::Value> wrapped = buffer->Wrap(v8_scope.GetScriptState());
  ASSERT_FALSE(wrapped.IsEmpty());
  EXPECT_TRUE(wrapped.As<v8::ArrayBuffer>()->WasDetached());
}

TEST(DOMArrayBufferTest, WrapEmpty) {
  test::TaskEnvironment task_environment;
  V8TestingScope v8_scope;
  auto* buffer = DOMArrayBuffer::Create(0, 1);
  EXPECT_FALSE(buffer->IsDetached());
  v8::Local<v8::Value> wrapped = buffer->Wrap(v8_scope.GetScriptState());
  ASSERT_FALSE(wrapped.IsEmpty());
  EXPECT_FALSE(wrapped.As<v8::ArrayBuffer>()->WasDetached());
}

TEST(DOMArrayBufferTest, TransferCopiesWhenBackingStoreHasMultipleRefs) {
  test::TaskEnvironment task_environment;
  V8TestingScope v8_scope;
  ArrayBufferContents src(4, 4, ArrayBufferContents::kNotShared,
                          ArrayBufferContents::kZeroInitialize);
  static_cast<uint32_t*>(src.Data())[0] = 0x12345678u;
  void* original_data = src.Data();
  // Keep `src` alive so `buffer` does not have unique ownership (use_count >
  // 1).
  auto* buffer = DOMArrayBuffer::Create(src);
  ArrayBufferContents dst;
  ASSERT_TRUE(buffer->Transfer(v8_scope.GetIsolate(), dst,
                               v8_scope.GetExceptionState()));
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  EXPECT_TRUE(buffer->IsDetached());
  EXPECT_EQ(nullptr, buffer->Data());
  EXPECT_EQ(0u, buffer->ByteLength());
  EXPECT_TRUE(dst.IsValid());
  EXPECT_NE(original_data, dst.Data());
  EXPECT_EQ(0x12345678u, static_cast<const uint32_t*>(dst.Data())[0]);
}

TEST(DOMArrayBufferTest, TransferAfterJSTransferCopiesContents) {
  test::TaskEnvironment task_environment;
  V8TestingScope v8_scope;
  v8::Isolate* isolate = v8_scope.GetIsolate();
  ScriptState* script_state = v8_scope.GetScriptState();

  auto* buffer_a = DOMArrayBuffer::Create(4, 4);
  static_cast<uint32_t*>(buffer_a->Data())[0] = 0x11111111u;
  void* original_data = buffer_a->Data();

  v8::Local<v8::ArrayBuffer> wrapper_a =
      ToV8Traits<DOMArrayBuffer>::ToV8(script_state, buffer_a)
          .As<v8::ArrayBuffer>();
  ASSERT_EQ(original_data, wrapper_a->Data());

  // Calling JS ArrayBuffer.prototype.transfer() detaches `wrapper_a` (and
  // `buffer_a` via OnArrayBufferDetached) and returns a new JS ArrayBuffer over
  // the same BackingStore.
  v8::Local<v8::Value> transferred_val;
  ASSERT_TRUE(CallTransfer(script_state, wrapper_a).ToLocal(&transferred_val));
  ASSERT_TRUE(wrapper_a->WasDetached());
  EXPECT_TRUE(buffer_a->IsDetached());
  EXPECT_EQ(nullptr, buffer_a->Data());
  v8::Local<v8::ArrayBuffer> wrapper_b = transferred_val.As<v8::ArrayBuffer>();
  ASSERT_EQ(original_data, wrapper_b->Data());

  // Materialize a new DOMArrayBuffer for `wrapper_b` and transfer it.
  DOMArrayBuffer* buffer_b = NativeValueTraits<DOMArrayBuffer>::NativeValue(
      isolate, wrapper_b, v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  ASSERT_TRUE(buffer_b);
  ASSERT_NE(buffer_a, buffer_b);

  ArrayBufferContents dst;
  ASSERT_TRUE(buffer_b->Transfer(isolate, dst, v8_scope.GetExceptionState()));
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  EXPECT_TRUE(buffer_b->IsDetached());
  EXPECT_TRUE(wrapper_b->WasDetached());
  EXPECT_EQ(nullptr, buffer_b->Data());
  EXPECT_EQ(0u, buffer_b->ByteLength());

  EXPECT_TRUE(dst.IsValid());
  EXPECT_EQ(original_data, dst.Data());
  EXPECT_EQ(0x11111111u, static_cast<const uint32_t*>(dst.Data())[0]);
}

TEST(DOMArrayBufferTest,
     TransferAfterJSTransferWithIsolatedWorldWrapperDetachesAll) {
  test::TaskEnvironment task_environment;
  V8TestingScope v8_scope;
  v8::Isolate* isolate = v8_scope.GetIsolate();
  ScriptState* main_state = v8_scope.GetScriptState();
  static const int kIsolatedWorldId = 1;
  ScriptState* isolated_state =
      IsolatedWorldScriptState(v8_scope, kIsolatedWorldId);
  ASSERT_TRUE(isolated_state);

  auto* buffer_a = DOMArrayBuffer::Create(4, 4);
  static_cast<uint32_t*>(buffer_a->Data())[0] = 0x11111111u;
  void* original_data = buffer_a->Data();

  v8::Local<v8::ArrayBuffer> main_wrapper =
      ToV8Traits<DOMArrayBuffer>::ToV8(main_state, buffer_a)
          .As<v8::ArrayBuffer>();
  v8::Local<v8::ArrayBuffer> isolated_wrapper;
  {
    v8::Context::Scope isolated_scope(isolated_state->GetContext());
    isolated_wrapper =
        ToV8Traits<DOMArrayBuffer>::ToV8(isolated_state, buffer_a)
            .As<v8::ArrayBuffer>();
  }
  ASSERT_EQ(original_data, main_wrapper->Data());
  ASSERT_EQ(original_data, isolated_wrapper->Data());

  // Step 1: JS ArrayBuffer.prototype.transfer() in the main world detaches
  // `main_wrapper`, `buffer_a`, and `isolated_wrapper`.
  v8::Local<v8::Value> transferred_val;
  ASSERT_TRUE(CallTransfer(main_state, main_wrapper).ToLocal(&transferred_val));
  ASSERT_TRUE(main_wrapper->WasDetached());
  EXPECT_TRUE(isolated_wrapper->WasDetached());
  EXPECT_NE(original_data, isolated_wrapper->Data());
  EXPECT_EQ(main_wrapper->Data(), isolated_wrapper->Data());
  EXPECT_EQ(0u, isolated_wrapper->ByteLength());
  EXPECT_TRUE(buffer_a->IsDetached());
  EXPECT_EQ(nullptr, buffer_a->Data());
  v8::Local<v8::ArrayBuffer> transferred_wrapper =
      transferred_val.As<v8::ArrayBuffer>();
  ASSERT_EQ(original_data, transferred_wrapper->Data());

  // Step 2: Materialize a new DOMArrayBuffer for `transferred_wrapper` (as
  // postMessage transfer does) and transfer it to `dst`.
  DOMArrayBuffer* buffer_b = NativeValueTraits<DOMArrayBuffer>::NativeValue(
      isolate, transferred_wrapper, v8_scope.GetExceptionState());
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  ASSERT_TRUE(buffer_b);

  ArrayBufferContents dst;
  ASSERT_TRUE(buffer_b->Transfer(isolate, dst, v8_scope.GetExceptionState()));
  ASSERT_FALSE(v8_scope.GetExceptionState().HadException());
  EXPECT_TRUE(buffer_b->IsDetached());
  EXPECT_TRUE(transferred_wrapper->WasDetached());

  ASSERT_TRUE(dst.IsValid());
  EXPECT_EQ(original_data, dst.Data());
  EXPECT_EQ(0x11111111u, static_cast<const uint32_t*>(dst.Data())[0]);
}

TEST(DOMArrayBufferTest, WrapInIsolatedWorldAfterMainWorldWrapperDetached) {
  test::TaskEnvironment task_environment;
  V8TestingScope v8_scope;
  ScriptState* main_state = v8_scope.GetScriptState();
  ScriptState* isolated_state = IsolatedWorldScriptState(v8_scope, 1);
  ASSERT_TRUE(isolated_state);

  auto* buffer = DOMArrayBuffer::Create(16, 1);

  v8::Local<v8::ArrayBuffer> main_wrapper =
      ToV8Traits<DOMArrayBuffer>::ToV8(main_state, buffer)
          .As<v8::ArrayBuffer>();
  ASSERT_FALSE(main_wrapper->WasDetached());

  v8::Local<v8::Value> result;
  ASSERT_TRUE(CallTransfer(main_state, main_wrapper).ToLocal(&result));
  ASSERT_TRUE(main_wrapper->WasDetached());
  EXPECT_TRUE(buffer->IsDetached());

  // Wrapping in another world after the existing wrapper was detached must
  // produce a wrapper that is also detached.
  v8::Local<v8::ArrayBuffer> isolated_wrapper;
  {
    v8::Context::Scope isolated_scope(isolated_state->GetContext());
    isolated_wrapper = ToV8Traits<DOMArrayBuffer>::ToV8(isolated_state, buffer)
                           .As<v8::ArrayBuffer>();
  }
  EXPECT_TRUE(isolated_wrapper->WasDetached());
  EXPECT_EQ(0u, isolated_wrapper->ByteLength());
  EXPECT_TRUE(buffer->IsDetached());
}

TEST(DOMArrayBufferTest, AsSpanBufferSource) {
  constexpr std::array<uint8_t, 8> kData = {1, 2, 3, 4, 5, 6, 7, 8};
  auto* buffer = DOMArrayBuffer::Create(kData);

  auto* buffer_union =
      MakeGarbageCollected<V8UnionArrayBufferOrArrayBufferView>(buffer);
  EXPECT_EQ(AsSpan<SharedBufferPolicy::kDisallow>(*buffer_union),
            buffer->ByteSpan());

  const auto* const_buffer_union = buffer_union;
  EXPECT_EQ(AsSpan<SharedBufferPolicy::kDisallow>(*const_buffer_union),
            buffer->ByteSpan());

  auto* view = DOMUint8Array::Create(buffer, /*byte_offset=*/2, /*length=*/4);
  auto* view_union = MakeGarbageCollected<V8UnionArrayBufferOrArrayBufferView>(
      NotShared<DOMArrayBufferView>(view));
  EXPECT_EQ(AsSpan<SharedBufferPolicy::kDisallow>(*view_union),
            buffer->ByteSpan().subspan(2u, 4u));
}

TEST(DOMArrayBufferTest, AsSpanAllowSharedBufferSource) {
  constexpr std::array<uint8_t, 8> kData = {10, 20, 30, 40, 50, 60, 70, 80};
  auto* shared_buffer = DOMSharedArrayBuffer::Create(kData);

  auto* shared_buffer_union = MakeGarbageCollected<
      V8UnionArrayBufferAllowSharedOrArrayBufferViewAllowShared>(shared_buffer);
  EXPECT_EQ(AsSpan<SharedBufferPolicy::kAllow>(*shared_buffer_union),
            shared_buffer->ByteSpanMaybeShared());

  auto* shared_view =
      DOMUint8Array::Create(shared_buffer, /*byte_offset=*/3, /*length=*/3);
  auto* shared_view_union = MakeGarbageCollected<
      V8UnionArrayBufferAllowSharedOrArrayBufferViewAllowShared>(
      MaybeShared<DOMArrayBufferView>(shared_view));
  EXPECT_EQ(AsSpan<SharedBufferPolicy::kAllow>(*shared_view_union),
            shared_buffer->ByteSpanMaybeShared().subspan(3u, 3u));
}

TEST(DOMArrayBufferTest, AsSpanMixedUnion) {
  constexpr std::array<uint8_t, 4> kData = {9, 8, 7, 6};
  auto* buffer = DOMArrayBuffer::Create(kData);

  auto* ab_or_str = MakeGarbageCollected<V8UnionArrayBufferOrString>(buffer);
  EXPECT_EQ(AsSpan<SharedBufferPolicy::kDisallow>(*ab_or_str),
            buffer->ByteSpan());

  auto* view = DOMUint8Array::Create(buffer, /*byte_offset=*/1, /*length=*/2);
  auto* ab_abv_or_str =
      MakeGarbageCollected<V8UnionArrayBufferOrArrayBufferViewOrString>(
          NotShared<DOMArrayBufferView>(view));
  EXPECT_EQ(AsSpan<SharedBufferPolicy::kDisallow>(*ab_abv_or_str),
            buffer->ByteSpan().subspan(1u, 2u));
}

using AllowSharedUnion =
    V8UnionArrayBufferAllowSharedOrArrayBufferViewAllowShared;

template <typename T>
concept CanCallCoerceToArrayBufferView =
    requires(const T& t) { CoerceToArrayBufferView(t); };

static_assert(CanCallCoerceToArrayBufferView<AllowSharedUnion>);
static_assert(
    !CanCallCoerceToArrayBufferView<V8UnionArrayBufferOrArrayBufferView>);
static_assert(!CanCallCoerceToArrayBufferView<V8UnionArrayBufferOrString>);
static_assert(!CanCallCoerceToArrayBufferView<DOMArrayBuffer>);

TEST(DOMArrayBufferTest, CoerceToArrayBufferViewReturnsExistingView) {
  constexpr std::array<uint8_t, 8> kData = {1, 2, 3, 4, 5, 6, 7, 8};
  auto* buffer = DOMArrayBuffer::Create(kData);
  auto* view = DOMUint8Array::Create(buffer, /*byte_offset=*/2, /*length=*/4);

  auto* view_union = MakeGarbageCollected<AllowSharedUnion>(
      MaybeShared<DOMArrayBufferView>(view));
  EXPECT_EQ(CoerceToArrayBufferView(*view_union), view);

  auto* shared_buffer = DOMSharedArrayBuffer::Create(kData);
  auto* shared_view =
      DOMUint8Array::Create(shared_buffer, /*byte_offset=*/1, /*length=*/3);
  auto* shared_view_union = MakeGarbageCollected<AllowSharedUnion>(
      MaybeShared<DOMArrayBufferView>(shared_view));
  EXPECT_EQ(CoerceToArrayBufferView(*shared_view_union), shared_view);
}

TEST(DOMArrayBufferTest, CoerceToArrayBufferViewWrapsWholeBuffer) {
  constexpr std::array<uint8_t, 8> kData = {1, 2, 3, 4, 5, 6, 7, 8};
  auto* buffer = DOMArrayBuffer::Create(kData);

  auto* buffer_union = MakeGarbageCollected<AllowSharedUnion>(buffer);
  DOMArrayBufferView* result = CoerceToArrayBufferView(*buffer_union);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->GetType(), DOMArrayBufferView::kTypeUint8);
  EXPECT_EQ(result->buffer(), buffer);
  EXPECT_EQ(result->byteOffset(), 0u);
  EXPECT_EQ(result->byteLength(), kData.size());
  EXPECT_EQ(result->ByteSpan(), buffer->ByteSpan());

  // Each coercion creates a distinct view over the same buffer.
  DOMArrayBufferView* again = CoerceToArrayBufferView(*buffer_union);
  EXPECT_NE(again, result);
  EXPECT_EQ(again->buffer(), buffer);
}

TEST(DOMArrayBufferTest, CoerceToArrayBufferViewWrapsSharedBuffer) {
  constexpr std::array<uint8_t, 6> kData = {10, 20, 30, 40, 50, 60};
  auto* shared_buffer = DOMSharedArrayBuffer::Create(kData);

  auto* shared_buffer_union =
      MakeGarbageCollected<AllowSharedUnion>(shared_buffer);
  DOMArrayBufferView* result = CoerceToArrayBufferView(*shared_buffer_union);
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->IsShared());
  EXPECT_EQ(result->BufferShared(), shared_buffer);
  EXPECT_EQ(result->byteOffset(), 0u);
  EXPECT_EQ(result->byteLength(), kData.size());
  EXPECT_EQ(result->ByteSpanMaybeShared(),
            shared_buffer->ByteSpanMaybeShared());
}

TEST(DOMArrayBufferTest, CoerceToArrayBufferViewDetachedBuffer) {
  auto* buffer = DOMArrayBuffer::Create(8, 1);
  buffer->DetachForTesting();
  ASSERT_TRUE(buffer->IsDetached());

  // Wrapping a detached buffer must not crash (the sub-range check passes with
  // a zero length) and yields a view that itself reports as detached/empty.
  auto* buffer_union = MakeGarbageCollected<AllowSharedUnion>(buffer);
  DOMArrayBufferView* result = CoerceToArrayBufferView(*buffer_union);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->GetType(), DOMArrayBufferView::kTypeUint8);
  EXPECT_EQ(result->buffer(), buffer);
  EXPECT_TRUE(result->IsDetached());
  EXPECT_EQ(result->byteOffset(), 0u);
  EXPECT_EQ(result->byteLength(), 0u);
  EXPECT_TRUE(result->ByteSpan().empty());
}

TEST(DOMArrayBufferTest, CoerceToArrayBufferViewDetachedView) {
  auto* buffer = DOMArrayBuffer::Create(8, 1);
  auto* view = DOMUint8Array::Create(buffer, /*byte_offset=*/2, /*length=*/4);
  buffer->DetachForTesting();
  ASSERT_TRUE(view->IsDetached());

  // An existing view is returned as-is even when its buffer is detached.
  auto* view_union = MakeGarbageCollected<AllowSharedUnion>(
      MaybeShared<DOMArrayBufferView>(view));
  DOMArrayBufferView* result = CoerceToArrayBufferView(*view_union);
  EXPECT_EQ(result, view);
  EXPECT_TRUE(result->IsDetached());
  EXPECT_EQ(result->byteOffset(), 0u);
  EXPECT_EQ(result->byteLength(), 0u);
  EXPECT_TRUE(result->ByteSpan().empty());
}

TEST(DOMArrayBufferTest, TransferViewMovesUniquelyOwnedBuffer) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  constexpr std::array<uint8_t, 8> kData = {1, 2, 3, 4, 5, 6, 7, 8};
  auto* buffer = DOMArrayBuffer::Create(kData);
  const uint8_t* original_data = buffer->ByteSpan().data();
  auto* view = DOMUint8Array::Create(buffer, /*byte_offset=*/2, /*length=*/4);

  auto [contents, span] = TransferArrayBufferView(scope.GetIsolate(), view,
                                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  ASSERT_TRUE(contents.IsValid());
  EXPECT_TRUE(buffer->IsDetached());
  EXPECT_TRUE(view->IsDetached());

  // Single owner: the backing store is moved, not copied.
  EXPECT_EQ(contents.ByteSpan().data(), original_data);
  EXPECT_EQ(span, contents.ByteSpan().subspan(2u, 4u));
  EXPECT_EQ(span, base::span(kData).subspan(2u, 4u));
}

TEST(DOMArrayBufferTest, TransferViewCopiesSharedlyOwnedBuffer) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  constexpr std::array<uint8_t, 8> kData = {1, 2, 3, 4, 5, 6, 7, 8};

  // `extra_owner` keeps a second reference to the backing store, forcing
  // `DOMArrayBuffer::Transfer()` to copy it.
  ArrayBufferContents extra_owner(kData.size(), 1,
                                  ArrayBufferContents::kNotShared,
                                  ArrayBufferContents::kDontInitialize);
  extra_owner.ByteSpan().copy_from(kData);
  auto* buffer = DOMArrayBuffer::Create(extra_owner);
  auto* view = DOMUint8Array::Create(buffer, /*byte_offset=*/2, /*length=*/4);

  auto [contents, span] = TransferArrayBufferView(scope.GetIsolate(), view,
                                                  scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  ASSERT_TRUE(contents.IsValid());
  EXPECT_TRUE(buffer->IsDetached());

  // The span points into the copy, at the view's original offset.
  EXPECT_NE(contents.ByteSpan().data(), extra_owner.ByteSpan().data());
  EXPECT_EQ(span, contents.ByteSpan().subspan(2u, 4u));
  EXPECT_EQ(span, base::span(kData).subspan(2u, 4u));
  EXPECT_EQ(extra_owner.ByteSpan(), base::span(kData));
}

TEST(DOMArrayBufferTest, TransferViewSpanningWholeBuffer) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  constexpr std::array<uint8_t, 4> kData = {9, 8, 7, 6};
  auto* buffer = DOMArrayBuffer::Create(kData);
  auto* buffer_union = MakeGarbageCollected<AllowSharedUnion>(buffer);

  auto [contents, span] = TransferArrayBufferView(
      scope.GetIsolate(), CoerceToArrayBufferView(*buffer_union),
      scope.GetExceptionState());
  ASSERT_FALSE(scope.GetExceptionState().HadException());
  ASSERT_TRUE(contents.IsValid());
  EXPECT_TRUE(buffer->IsDetached());
  EXPECT_EQ(span, contents.ByteSpan());
  EXPECT_EQ(span, base::span(kData));
}

TEST(DOMArrayBufferTest, TransferViewOfDetachedBufferThrows) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  auto* buffer = DOMArrayBuffer::Create(8, 1);
  auto* view = DOMUint8Array::Create(buffer, /*byte_offset=*/0, /*length=*/8);
  buffer->DetachForTesting();

  auto [contents, span] = TransferArrayBufferView(scope.GetIsolate(), view,
                                                  scope.GetExceptionState());
  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_FALSE(contents.IsValid());
  EXPECT_TRUE(span.empty());
}

TEST(DOMArrayBufferTest, MemcpyFromUntrustedSharedMemory) {
  test::TaskEnvironment task_environment;
  std::array<uint8_t, 64> source_pattern;
  for (size_t i = 0; i < source_pattern.size(); ++i) {
    source_pattern[i] = static_cast<uint8_t>((i * 37u + 11u) & 0xFFu);
  }
  Persistent<DOMSharedArrayBuffer> shared_buffer =
      DOMSharedArrayBuffer::Create(source_pattern);
  base::span<const uint8_t> shared_span = shared_buffer->ByteSpanMaybeShared();

  for (size_t src_offset = 0; src_offset < 16; ++src_offset) {
    for (size_t dst_offset = 0; dst_offset < 8; ++dst_offset) {
      for (size_t len = 0; len <= 33; ++len) {
        alignas(16) std::array<uint8_t, 48> dst_storage;
        dst_storage.fill(0xCCu);
        base::span<uint8_t> dst =
            base::span(dst_storage).subspan(dst_offset, len);
        base::span<const uint8_t> src = shared_span.subspan(src_offset, len);

        MemcpyFromUntrustedSharedMemory(dst, src);

        EXPECT_EQ(dst, base::span(source_pattern).subspan(src_offset, len));
        EXPECT_TRUE(
            std::ranges::all_of(base::span(dst_storage).first(dst_offset),
                                [](uint8_t b) { return b == 0xCCu; }));
        EXPECT_TRUE(std::ranges::all_of(
            base::span(dst_storage).subspan(dst_offset + len),
            [](uint8_t b) { return b == 0xCCu; }));
      }
    }
  }

  // Exercise concurrent relaxed atomic stores on a background worker while
  // copying an unaligned subspan.
  base::span<uint8_t> mutable_shared = shared_buffer->ByteSpanMaybeShared();
  std::atomic<bool> stop_writer{false};
  base::WaitableEvent writer_started;
  base::WaitableEvent writer_finished;
  base::ThreadPool::PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::span<uint8_t> target, std::atomic<bool>* stop,
             base::WaitableEvent* started, base::WaitableEvent* finished) {
            started->Signal();
            uint8_t value = 0x11u;
            while (!stop->load(std::memory_order_relaxed)) {
              value ^= 0x33u;
              for (uint8_t& byte : target) {
                std::atomic_ref<uint8_t>(byte).store(value,
                                                     std::memory_order_relaxed);
              }
            }
            finished->Signal();
          },
          mutable_shared, base::Unretained(&stop_writer),
          base::Unretained(&writer_started),
          base::Unretained(&writer_finished)));
  writer_started.Wait();

  std::array<uint8_t, 29> snapshot;
  for (int i = 0; i < 64; ++i) {
    MemcpyFromUntrustedSharedMemory(snapshot, mutable_shared.subspan(3u, 29u));
    for (size_t j = 0; j < snapshot.size(); ++j) {
      const uint8_t b = snapshot[j];
      EXPECT_TRUE(b == 0x11u || b == 0x22u || b == source_pattern[3u + j]);
    }
  }

  stop_writer.store(true, std::memory_order_relaxed);
  writer_finished.Wait();
}

}  // namespace blink
