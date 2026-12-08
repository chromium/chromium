// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "third_party/blink/renderer/modules/webcodecs/array_buffer_util.h"

#include <utility>

#include "base/containers/heap_array.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"

namespace blink {

ArrayBufferContents PinSharedArrayBufferContent(
    const AllowSharedBufferSource* buffer_union) {
  ArrayBufferContents result;
  switch (buffer_union->GetContentType()) {
    case AllowSharedBufferSource::ContentType::kArrayBufferAllowShared: {
      auto* buffer = buffer_union->GetAsArrayBufferAllowShared();
      if (buffer->IsShared()) {
        buffer->Content()->ShareWith(result);
      }
      break;
    }
    case AllowSharedBufferSource::ContentType::kArrayBufferViewAllowShared: {
      auto* view = buffer_union->GetAsArrayBufferViewAllowShared().Get();
      if (view->IsShared()) {
        view->BufferShared()->Content()->ShareWith(result);
      }
      break;
    }
  }
  return result;
}

std::pair<ArrayBufferContents, base::span<uint8_t>> TransferArrayBuffers(
    v8::Isolate* isolate,
    const HeapVector<Member<DOMArrayBuffer>>& transfer_list,
    DOMArrayBufferView* data,
    ExceptionState& exception_state) {
  // Before transferring anything, we check that all the arraybuffers in the
  // list are transferable and there are no duplicates.
  HeapHashSet<Member<DOMArrayBuffer>> seen_buffers;
  for (const Member<DOMArrayBuffer>& array_buffer : transfer_list) {
    if (!array_buffer->IsDetachable(isolate) || array_buffer->IsDetached()) {
      exception_state.ThrowDOMException(DOMExceptionCode::kDataCloneError,
                                        "Cannot detach ArrayBuffer");
      return {};
    }

    if (!seen_buffers.insert(array_buffer).is_new_entry) {
      // While inserting we found that the buffer has already been seen.
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "Duplicate ArrayBuffers in the transfer list");
      return {};
    }
  }

  // Transfer all arraybuffers. If one of them backs `data`, transfer it via the
  // view so the returned span tracks the (possibly copied) contents.
  std::pair<ArrayBufferContents, base::span<uint8_t>> result{
      {}, data->ByteSpanMaybeShared()};
  for (const Member<DOMArrayBuffer>& array_buffer : transfer_list) {
    if (array_buffer == data->buffer()) {
      CHECK(!data->IsShared());
      result = TransferArrayBufferView(isolate, data, exception_state);
    } else {
      ArrayBufferContents contents;
      array_buffer->Transfer(isolate, contents, exception_state);
    }
    if (exception_state.HadException()) {
      return {};
    }
  }
  return result;
}

// NOTE: Transferred `ArrayBufferContents` still live inside the V8 sandbox,
// which under the V8 sandbox threat model can be mutated concurrently even
// after JS detachment. Zero-copy use is only safe for unstructured,
// fixed-layout media data (pixels in `VideoFrame`, PCM samples in `AudioData`),
// where bounds and strides come from out-of-sandbox metadata and concurrent
// writes can only alter sample values. Encoded bitstreams (`EncodedAudioChunk`,
// `EncodedVideoChunk`, `ImageDecoder`) are parsed by native decoders that
// assume immutable input and can misbehave if bytes change mid-parse, so they
// must be copied out of the V8 sandbox.
scoped_refptr<media::DecoderBuffer> TransferAndCopyToDecoderBuffer(
    v8::Isolate* isolate,
    const HeapVector<Member<DOMArrayBuffer>>& transfer_list,
    DOMArrayBufferView* data,
    ExceptionState& exception_state) {
  // Keep any transferred backing store alive in `buffer_contents` until the
  // bytes are copied out of the V8 sandbox.
  auto [buffer_contents, array_span] =
      TransferArrayBuffers(isolate, transfer_list, data, exception_state);
  if (exception_state.HadException()) {
    return nullptr;
  }
  if (array_span.empty()) {
    return base::MakeRefCounted<media::DecoderBuffer>(0);
  }
  auto heap_array = base::HeapArray<uint8_t>::Uninit(array_span.size());
  MemcpyFromUntrustedSharedMemory(heap_array, array_span);
  return media::DecoderBuffer::FromArray(std::move(heap_array));
}

}  // namespace blink
