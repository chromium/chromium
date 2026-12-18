// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_factories.h"

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_bitmap_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_blob_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_imagedata_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/fileapi/blob.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_data_view.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {

namespace {

class ImageBitmapFactoriesTest : public testing::Test {
 protected:
  test::TaskEnvironment task_environment_;
};

// Tests that `CreateImageBitmap` for a `Blob` returns an empty promise and does
// not start loading when the `ExecutionContext` is already destroyed while its
// `ScriptState` is still valid.
TEST_F(ImageBitmapFactoriesTest,
       CreateImageBitmapFromBlobWithDestroyedContext) {
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();
  ScriptState* script_state = scope.GetScriptState();
  context->NotifyContextDestroyed();
  ASSERT_TRUE(script_state->ContextIsValid());

  auto* blob = Blob::Create(base::byte_span_from_cstring("png"), "image/png");
  auto* source = MakeGarbageCollected<V8ImageBitmapSource>(blob);
  ScriptPromise<ImageBitmap> promise = ImageBitmapFactories::CreateImageBitmap(
      script_state, source, ImageBitmapOptions::Create(), ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(promise.IsEmpty());
  EXPECT_EQ(Supplement<ExecutionContext>::From<ImageBitmapFactories>(*context),
            nullptr);
}

// Tests that `CreateImageBitmap` for a `DOMDataView` returns an empty promise
// and does not start decoding when the `ExecutionContext` is already destroyed
// while its `ScriptState` is still valid.
TEST_F(ImageBitmapFactoriesTest,
       CreateImageBitmapFromDataViewWithDestroyedContext) {
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();
  ScriptState* script_state = scope.GetScriptState();
  context->NotifyContextDestroyed();
  ASSERT_TRUE(script_state->ContextIsValid());

  auto* buffer = DOMArrayBuffer::Create(base::byte_span_from_cstring("png"));
  auto* data_view = DOMDataView::Create(buffer, 0, buffer->ByteLength());
  ScriptPromise<ImageBitmap> promise = ImageBitmapFactories::CreateImageBitmap(
      script_state, data_view, ImageBitmapOptions::Create(),
      ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(promise.IsEmpty());
  EXPECT_EQ(Supplement<ExecutionContext>::From<ImageBitmapFactories>(*context),
            nullptr);
}

}  // namespace

}  // namespace blink
