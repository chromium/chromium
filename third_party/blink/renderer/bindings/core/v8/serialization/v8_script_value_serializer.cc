// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/serialization/v8_script_value_serializer.h"

#include "base/feature_list.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/public/platform/web_blob_info.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/serialization_tag.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_blob.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_matrix.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_matrix_read_only.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_point.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_point_read_only.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_quad.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_rect.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_rect_read_only.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_element_image.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_file.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_file_list.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_bitmap.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_data.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_message_port.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_mojo_handle.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_offscreen_canvas.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_throw_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_transform_stream.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_writable_stream.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/quota_exceeded_error.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/fileapi/blob.h"
#include "third_party/blink/renderer/core/fileapi/file.h"
#include "third_party/blink/renderer/core/fileapi/file_list.h"
#include "third_party/blink/renderer/core/geometry/dom_matrix.h"
#include "third_party/blink/renderer/core/geometry/dom_matrix_read_only.h"
#include "third_party/blink/renderer/core/geometry/dom_point.h"
#include "third_party/blink/renderer/core/geometry/dom_point_read_only.h"
#include "third_party/blink/renderer/core/geometry/dom_quad.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/geometry/dom_rect_read_only.h"
#include "third_party/blink/renderer/core/html/canvas/element_image.h"
#include "third_party/blink/renderer/core/html/canvas/image_data.h"
#include "third_party/blink/renderer/core/html/fenced_frame/fenced_frame_config.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/core/messaging/message_port.h"
#include "third_party/blink/renderer/core/mojo/mojo_handle.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/script_tools/tool_execution_error.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/core/streams/transform_stream.h"
#include "third_party/blink/renderer/core/streams/writable_stream.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer_base.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_dom_wrapper.h"
#include "third_party/blink/renderer/platform/file_metadata.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/layout_locale.h"
#include "third_party/blink/renderer/platform/wtf/allocator/partitions.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_utf8_adaptor.h"
#include "v8/include/v8-microtask-queue.h"

namespace blink {

namespace {

bool HasValidExecutionContext(const ScriptState* script_state) {
  if (!script_state || !script_state->ContextIsValid()) {
    return false;
  }
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  return execution_context && !execution_context->IsContextDestroyed();
}

}  // namespace

// The "Blink-side" serialization version, which defines how Blink will behave
// during the serialization process, is in
// SerializedScriptValue::wireFormatVersion. The serialization format has two
// "envelopes": an outer one controlled by Blink and an inner one by V8.
//
// They are formatted as follows:
// [version tag] [Blink version] [version tag] [v8 version] ...
//
// Before version 16, there was only a single envelope and the version number
// for both parts was always equal.
//
// See also V8ScriptValueDeserializer.cpp.
//
// This version number must be incremented whenever any incompatible changes are
// made to how Blink writes data. Purely V8-side changes do not require an
// adjustment to this value.

// static
bool V8ScriptValueSerializer::ExtractTransferable(
    v8::Isolate* isolate,
    v8::Local<v8::Value> object,
    wtf_size_t object_index,
    Transferables& transferables,
    ExceptionState& exception_state) {
  // Validation of Objects implementing an interface, per WebIDL spec 4.1.15.
  if (MessagePort* port = V8MessagePort::ToWrappable(isolate, object)) {
    // Check for duplicate MessagePorts.
    if (transferables.message_ports.Contains(port)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"Message port at index ", String::Number(object_index),
                  " is a duplicate of an earlier port."}));
      return false;
    }
    transferables.message_ports.push_back(port);
    return true;
  }
  if (MojoHandle* handle = V8MojoHandle::ToWrappable(isolate, object)) {
    // Check for duplicate MojoHandles.
    if (transferables.mojo_handles.Contains(handle)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"Mojo handle at index ", String::Number(object_index),
                  " is a duplicate of an earlier handle."}));
      return false;
    }
    transferables.mojo_handles.push_back(handle);
    return true;
  }
  if (object->IsArrayBuffer()) {
    DOMArrayBuffer* array_buffer =
        NativeValueTraits<IDLAllowResizable<DOMArrayBuffer>>::NativeValue(
            isolate, object, exception_state);
    if (exception_state.HadException())
      return false;
    if (transferables.array_buffers.Contains(array_buffer)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"ArrayBuffer at index ", String::Number(object_index),
                  " is a duplicate of an earlier ArrayBuffer."}));
      return false;
    }
    transferables.array_buffers.push_back(array_buffer);
    return true;
  }
  if (ElementImage* element_image =
          V8ElementImage::ToWrappable(isolate, object)) {
    if (transferables.element_images.Contains(element_image)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"ElementImage at index ", String::Number(object_index),
                  " is a duplicate of an earlier ElementImage."}));
      return false;
    }
    transferables.element_images.push_back(element_image);
    return true;
  }
  if (ImageBitmap* image_bitmap = V8ImageBitmap::ToWrappable(isolate, object)) {
    if (transferables.image_bitmaps.Contains(image_bitmap)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"ImageBitmap at index ", String::Number(object_index),
                  " is a duplicate of an earlier ImageBitmap."}));
      return false;
    }
    transferables.image_bitmaps.push_back(image_bitmap);
    return true;
  }
  if (OffscreenCanvas* offscreen_canvas =
          V8OffscreenCanvas::ToWrappable(isolate, object)) {
    if (transferables.offscreen_canvases.Contains(offscreen_canvas)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"OffscreenCanvas at index ", String::Number(object_index),
                  " is a duplicate of an earlier OffscreenCanvas."}));
      return false;
    }
    transferables.offscreen_canvases.push_back(offscreen_canvas);
    return true;
  }
  if (ReadableStream* stream = V8ReadableStream::ToWrappable(isolate, object)) {
    if (transferables.readable_streams.Contains(stream)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"ReadableStream at index ", String::Number(object_index),
                  " is a duplicate of an earlier ReadableStream."}));
      return false;
    }
    transferables.readable_streams.push_back(stream);
    return true;
  }
  if (WritableStream* stream = V8WritableStream::ToWrappable(isolate, object)) {
    if (transferables.writable_streams.Contains(stream)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"WritableStream at index ", String::Number(object_index),
                  " is a duplicate of an earlier WritableStream."}));
      return false;
    }
    transferables.writable_streams.push_back(stream);
    return true;
  }
  if (TransformStream* stream =
          V8TransformStream::ToWrappable(isolate, object)) {
    if (transferables.transform_streams.Contains(stream)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          StrCat({"TransformStream at index ", String::Number(object_index),
                  " is a duplicate of an earlier TransformStream."}));
      return false;
    }
    transferables.transform_streams.push_back(stream);
    return true;
  }
  return false;
}

V8ScriptValueSerializer::V8ScriptValueSerializer(ScriptState* script_state,
                                                 const Options& options)
    : script_state_(script_state),
      serialized_script_value_(SerializedScriptValue::Create()),
      serializer_(
          script_state_->GetIsolate(),
          this,
          (options.for_storage == SerializedScriptValue::kForStorage ||
           !HasValidExecutionContext(script_state_) ||
           !ExecutionContext::From(script_state_)
                ->SharedArrayBufferTransferAllowed())
              ? v8::ValueSerializer::SharedImmutableArrayBufferMode::kDisabled
              : v8::ValueSerializer::SharedImmutableArrayBufferMode::kEnabled),
      transferables_(options.transferables),
      blob_info_array_(options.blob_info),
      wasm_policy_(options.wasm_policy),
      for_storage_(options.for_storage == SerializedScriptValue::kForStorage),
      skip_wrapped_objects_(options.script_wrappable_policy ==
                            Options::kOmitWrappedObjects) {}

scoped_refptr<SerializedScriptValue> V8ScriptValueSerializer::Serialize(
    v8::Local<v8::Value> value,
    ExceptionState& exception_state) {
#if DCHECK_IS_ON()
  DCHECK(!serialize_invoked_);
  serialize_invoked_ = true;
#endif
  DCHECK(serialized_script_value_);

  // Prepare to transfer the provided transferables.
  PrepareTransfer(exception_state);
  if (exception_state.HadException())
    return nullptr;

  // Write out the file header.
  static_assert(
      SerializedScriptValue::kWireFormatVersion < 0x80,
      "the following calculation depends on the encoded length of the version");
  static_assert(SerializedScriptValue::kWireFormatVersion == 21,
                "Only version 21 is supported.");
  static constexpr size_t kTrailerOffsetPosition =
      1 /* version tag */ + 1 /* version */ + 1 /* trailer offset tag */;
  static constexpr uint8_t kZeroOffset[sizeof(uint64_t) + sizeof(uint32_t)] =
      {};
  WriteTag(kVersionTag);
  WriteUint32(SerializedScriptValue::kWireFormatVersion);
  WriteTag(kTrailerOffsetTag);
  WriteRawBytes(kZeroOffset, sizeof(kZeroOffset));
  serializer_.WriteHeader();

  // Serialize the value and handle errors.
  v8::Isolate* isolate = script_state_->GetIsolate();
  v8::Local<v8::Context> context = script_state_->GetContext();
  TryRethrowScope rethrow_scope(isolate, exception_state);
  v8::MicrotasksScope microtasks_scope(
      isolate, context->GetMicrotaskQueue(),
      v8::MicrotasksScope::kDoNotRunMicrotasks);
  bool wrote_value;
  if (!serializer_.WriteValue(context, value).To(&wrote_value)) {
    DCHECK(rethrow_scope.HasCaught());
    return nullptr;
  }
  DCHECK(wrote_value);

  // Finalize the transfer (e.g. detaching array buffers).
  FinalizeTransfer(exception_state);
  if (exception_state.HadException())
    return nullptr;

  if (shared_array_buffers_.size()) {
    auto* execution_context = ExecutionContext::From(script_state_);
    if (!HasValidExecutionContext(script_state_) ||
        !execution_context->CheckSharedArrayBufferTransferAllowedAndReport()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "SharedArrayBuffer transfer requires self.crossOriginIsolated.");
      return nullptr;
    }
  }

  serialized_script_value_->CloneSharedArrayBuffers(shared_array_buffers_);

  // Append the trailer, if applicable.
  Vector<uint8_t> trailer;
  trailer = trailer_writer_.MakeTrailerData();
  if (!trailer.empty()) {
    WriteRawBytes(trailer.data(), trailer.size());
  }

  // Finalize the results.
  serialized_script_value_->MoveSharedImmutableBackingStores(
      serializer_.ReleaseSharedImmutableBackingStores());
  auto [buffer_ptr, buffer_size] = serializer_.Release();
  auto buffer =
      // SAFETY: The size from Release() is promised to be the size of the
      // allocation for the returned pointer. The pointer is allocated by the
      // serializer_ delegate which is `this` and `ReallocateBufferMemory`
      // allocates memory such that it can be deleted by the DataBufferPtr's
      // Deleter.
      UNSAFE_BUFFERS(SerializedScriptValue::DataBufferPtr::FromOwningPointer(
          buffer_ptr, buffer_size));
  if (!trailer.empty()) {
    buffer.as_span()
        .subspan<kTrailerOffsetPosition, sizeof(uint64_t)>()
        .copy_from(base::U64ToBigEndian(buffer.size() - trailer.size()));
    buffer.as_span()
        .subspan<kTrailerOffsetPosition + sizeof(uint64_t), sizeof(uint32_t)>()
        .copy_from(base::U32ToBigEndian(trailer.size()));
  }
  serialized_script_value_->SetData(std::move(buffer));
  return std::move(serialized_script_value_);
}

void V8ScriptValueSerializer::PrepareTransfer(ExceptionState& exception_state) {
  if (!transferables_)
    return;

  // Transfer array buffers.
  for (uint32_t i = 0; i < transferables_->array_buffers.size(); i++) {
    v8::Local<v8::Value> wrapper = ToV8Traits<DOMArrayBuffer>::ToV8(
        script_state_, transferables_->array_buffers[i].Get());
    serializer_.TransferArrayBuffer(i,
                                    v8::Local<v8::ArrayBuffer>::Cast(wrapper));
  }
}

void V8ScriptValueSerializer::FinalizeTransfer(
    ExceptionState& exception_state) {
  // TODO(jbroman): Strictly speaking, this is not correct; transfer should
  // occur in the order of the transfer list.
  // https://html.spec.whatwg.org/C/#structuredclonewithtransfer

  v8::Isolate* isolate = script_state_->GetIsolate();

  if (!transferables_) {
    return;
  }

  serialized_script_value_->TransferArrayBuffers(
      isolate, transferables_->array_buffers, exception_state);
  if (exception_state.HadException()) {
    return;
  }

  serialized_script_value_->TransferElementImages(
      isolate, transferables_->element_images, exception_state);
  if (exception_state.HadException()) {
    return;
  }

  serialized_script_value_->TransferImageBitmaps(
      isolate, transferables_->image_bitmaps, exception_state);
  if (exception_state.HadException()) {
    return;
  }

  serialized_script_value_->TransferOffscreenCanvas(
      isolate, transferables_->offscreen_canvases, exception_state);
  if (exception_state.HadException()) {
    return;
  }

  // Order matters here, because the order in which streams are added to the
  // |stream_ports_| array must match the indexes which are calculated in
  // WriteDOMObject().
  serialized_script_value_->TransferReadableStreams(
      script_state_, transferables_->readable_streams, exception_state);
  if (exception_state.HadException()) {
    return;
  }
  serialized_script_value_->TransferWritableStreams(
      script_state_, transferables_->writable_streams, exception_state);
  if (exception_state.HadException()) {
    return;
  }
  serialized_script_value_->TransferTransformStreams(
      script_state_, transferables_->transform_streams, exception_state);
  if (exception_state.HadException()) {
    return;
  }

  for (auto& transfer_list : transferables_->transfer_lists.Values()) {
    transfer_list->FinalizeTransfer(exception_state);
    if (exception_state.HadException()) {
      return;
    }
  }
}

void V8ScriptValueSerializer::WriteUnguessableToken(
    const base::UnguessableToken& token) {
  WriteUint64(token.GetHighForSerialization());
  WriteUint64(token.GetLowForSerialization());
}

void V8ScriptValueSerializer::WriteUTF8String(const StringView& string) {
  StringUtf8Adaptor utf8(string);
  WriteUint32(base::checked_cast<uint32_t>(utf8.size()));
  WriteRawBytes(utf8.data(), utf8.size());
}

bool V8ScriptValueSerializer::WriteDOMObject(ScriptWrappable* wrappable,
                                             ExceptionState& exception_state) {
  ScriptWrappable::TypeDispatcher dispatcher(wrappable);
  if (auto* blob = dispatcher.ToMostDerived<Blob>()) {
    if (blob_info_array_) {
      size_t index = blob_info_array_->size();
      DCHECK_LE(index, std::numeric_limits<uint32_t>::max());
      blob_info_array_->emplace_back(blob->GetBlobDataHandle());
      WriteAndRequireInterfaceTag(kBlobIndexTag);
      WriteUint32(static_cast<uint32_t>(index));
    } else {
      WriteAndRequireInterfaceTag(kBlobTag);
      WriteUTF8String(AttachBlob(blob->GetBlobDataHandle()));
      WriteUTF8String(blob->type());
      WriteUint64(blob->size());
    }
    return true;
  }
  if (auto* file = dispatcher.ToMostDerived<File>()) {
    WriteAndRequireInterfaceTag(blob_info_array_ ? kFileIndexTag : kFileTag);
    return WriteFile(file, exception_state);
  }
  if (auto* file_list = dispatcher.ToMostDerived<FileList>()) {
    // This does not presently deduplicate a File object and its entry in a
    // FileList, which is non-standard behavior.
    unsigned length = file_list->length();
    WriteAndRequireInterfaceTag(blob_info_array_ ? kFileListIndexTag
                                                 : kFileListTag);
    WriteUint32(length);
    for (unsigned i = 0; i < length; i++) {
      if (!WriteFile(file_list->item(i), exception_state))
        return false;
    }
    return true;
  }
  if (auto* element_image = dispatcher.ToMostDerived<ElementImage>()) {
    if (!element_image->PaintRecord()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "An ElementImage is closed and could not be cloned.");
      return false;
    }

    size_t index = kNotFound;
    if (transferables_) {
      index = transferables_->element_images.Find(element_image);
    }
    if (index != kNotFound) {
      DCHECK_LE(index, std::numeric_limits<uint32_t>::max());
      WriteAndRequireInterfaceTag(kElementImageTransferTag);
      WriteUint32(static_cast<uint32_t>(index));
      return true;
    }

    exception_state.ThrowDOMException(DOMExceptionCode::kDataCloneError,
                                      "An ElementImage could not be cloned.");
    return false;
  }
  if (auto* image_bitmap = dispatcher.ToMostDerived<ImageBitmap>()) {
    if (image_bitmap->IsNeutered()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "An ImageBitmap is detached and could not be cloned.");
      return false;
    }

    auto* execution_context = ExecutionContext::From(script_state_);
    // If this ImageBitmap was transferred, it can be serialized by index.
    size_t index = kNotFound;
    if (transferables_)
      index = transferables_->image_bitmaps.Find(image_bitmap);
    if (index != kNotFound) {
      if (image_bitmap->OriginClean()) {
        UseCounter::Count(
            execution_context,
            mojom::blink::WebFeature::kOriginCleanImageBitmapTransfer);
      } else {
        exception_state.ThrowDOMException(
            DOMExceptionCode::kDataCloneError,
            "Non-origin-clean ImageBitmap cannot be transferred.");
        return false;
      }

      DCHECK_LE(index, std::numeric_limits<uint32_t>::max());
      WriteAndRequireInterfaceTag(kImageBitmapTransferTag);
      WriteUint32(static_cast<uint32_t>(index));
      return true;
    }

    // Otherwise, it must be fully serialized.
    if (image_bitmap->OriginClean()) {
      UseCounter::Count(
          execution_context,
          mojom::blink::WebFeature::kOriginCleanImageBitmapSerialization);
    } else {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "Non-origin-clean ImageBitmap cannot be cloned.");
      return false;
    }
    WriteAndRequireInterfaceTag(kImageBitmapTag);
    SkImageInfo info = image_bitmap->GetBitmapSkImageInfo();
    SerializedImageBitmapSettings bitmap_settings(
        info, image_bitmap->ImageOrientation());
    WriteUint32Enum(ImageSerializationTag::kParametricColorSpaceTag);
    DCHECK_EQ(bitmap_settings.GetSerializedSkColorSpace().size(),
              kSerializedParametricColorSpaceLength);
    for (const auto& value : bitmap_settings.GetSerializedSkColorSpace())
      WriteDouble(value);
    WriteUint32Enum(ImageSerializationTag::kCanvasPixelFormatTag);
    WriteUint32Enum(bitmap_settings.GetSerializedPixelFormat());
    WriteUint32Enum(ImageSerializationTag::kCanvasOpacityModeTag);
    WriteUint32Enum(bitmap_settings.GetSerializedOpacityMode());
    WriteUint32Enum(ImageSerializationTag::kOriginCleanTag);
    WriteUint32(image_bitmap->OriginClean());
    WriteUint32Enum(ImageSerializationTag::kIsPremultipliedTag);
    WriteUint32(bitmap_settings.IsPremultiplied());
    WriteUint32Enum(ImageSerializationTag::kImageOrientationTag);
    WriteUint32Enum(bitmap_settings.GetSerializedImageOrientation());
    WriteUint32Enum(ImageSerializationTag::kEndTag);
    // Obtain size disregarding image orientation since the image orientation
    // will be applied at deserialization time.
    Image::SizeConfig size_config;
    size_config.apply_orientation = false;
    gfx::Size bitmap_size =
        image_bitmap->BitmapImage()->SizeWithConfig(size_config);
    WriteUint32(bitmap_size.width());
    WriteUint32(bitmap_size.height());
    Vector<uint8_t> pixels =
        image_bitmap->CopyBitmapData(info, /*apply_orientation=*/false);
    // Check if we succeeded to copy the bitmap data.
    if (!bitmap_size.IsEmpty() && pixels.size() == 0) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "An ImageBitmap could not be read successfully.");
      return false;
    }
    WriteUint32(pixels.size());
    WriteRawBytes(pixels.data(), pixels.size());
    return true;
  }
  if (auto* image_data = dispatcher.ToMostDerived<ImageData>()) {
    WriteAndRequireInterfaceTag(kImageDataTag);
    SerializedImageDataSettings settings(image_data->GetPredefinedColorSpace(),
                                         image_data->pixelFormat());
    WriteUint32Enum(ImageSerializationTag::kPredefinedColorSpaceTag);
    WriteUint32Enum(settings.GetSerializedPredefinedColorSpace());
    WriteUint32Enum(ImageSerializationTag::kImageDataPixelFormatTag);
    WriteUint32Enum(settings.GetSerializedImageDataPixelFormat());
    WriteUint32Enum(ImageSerializationTag::kEndTag);
    WriteUint32(image_data->width());
    WriteUint32(image_data->height());
    if (image_data->IsBufferBaseDetached()) {
      WriteUint64(0u);
    } else {
      base::span<const uint8_t> image_data_bytes = image_data->RawByteSpan();
      WriteUint64(base::strict_cast<uint64_t>(image_data_bytes.size()));
      WriteRawBytes(image_data_bytes.data(), image_data_bytes.size());
    }
    return true;
  }
  if (auto* point = dispatcher.ToMostDerived<DOMPoint>()) {
    WriteAndRequireInterfaceTag(kDOMPointTag);
    WriteDouble(point->x());
    WriteDouble(point->y());
    WriteDouble(point->z());
    WriteDouble(point->w());
    return true;
  }
  if (auto* point = dispatcher.ToMostDerived<DOMPointReadOnly>()) {
    WriteAndRequireInterfaceTag(kDOMPointReadOnlyTag);
    WriteDouble(point->x());
    WriteDouble(point->y());
    WriteDouble(point->z());
    WriteDouble(point->w());
    return true;
  }
  if (auto* rect = dispatcher.ToMostDerived<DOMRect>()) {
    WriteAndRequireInterfaceTag(kDOMRectTag);
    WriteDouble(rect->x());
    WriteDouble(rect->y());
    WriteDouble(rect->width());
    WriteDouble(rect->height());
    return true;
  }
  if (auto* rect = dispatcher.ToMostDerived<DOMRectReadOnly>()) {
    WriteAndRequireInterfaceTag(kDOMRectReadOnlyTag);
    WriteDouble(rect->x());
    WriteDouble(rect->y());
    WriteDouble(rect->width());
    WriteDouble(rect->height());
    return true;
  }
  if (auto* quad = dispatcher.ToMostDerived<DOMQuad>()) {
    WriteAndRequireInterfaceTag(kDOMQuadTag);
    for (const DOMPoint* point :
         {quad->p1(), quad->p2(), quad->p3(), quad->p4()}) {
      WriteDouble(point->x());
      WriteDouble(point->y());
      WriteDouble(point->z());
      WriteDouble(point->w());
    }
    return true;
  }
  if (auto* matrix = dispatcher.ToMostDerived<DOMMatrix>()) {
    if (matrix->is2D()) {
      WriteAndRequireInterfaceTag(kDOMMatrix2DTag);
      WriteDouble(matrix->a());
      WriteDouble(matrix->b());
      WriteDouble(matrix->c());
      WriteDouble(matrix->d());
      WriteDouble(matrix->e());
      WriteDouble(matrix->f());
    } else {
      WriteAndRequireInterfaceTag(kDOMMatrixTag);
      WriteDouble(matrix->m11());
      WriteDouble(matrix->m12());
      WriteDouble(matrix->m13());
      WriteDouble(matrix->m14());
      WriteDouble(matrix->m21());
      WriteDouble(matrix->m22());
      WriteDouble(matrix->m23());
      WriteDouble(matrix->m24());
      WriteDouble(matrix->m31());
      WriteDouble(matrix->m32());
      WriteDouble(matrix->m33());
      WriteDouble(matrix->m34());
      WriteDouble(matrix->m41());
      WriteDouble(matrix->m42());
      WriteDouble(matrix->m43());
      WriteDouble(matrix->m44());
    }
    return true;
  }
  if (auto* matrix = dispatcher.ToMostDerived<DOMMatrixReadOnly>()) {
    if (matrix->is2D()) {
      WriteAndRequireInterfaceTag(kDOMMatrix2DReadOnlyTag);
      WriteDouble(matrix->a());
      WriteDouble(matrix->b());
      WriteDouble(matrix->c());
      WriteDouble(matrix->d());
      WriteDouble(matrix->e());
      WriteDouble(matrix->f());
    } else {
      WriteAndRequireInterfaceTag(kDOMMatrixReadOnlyTag);
      WriteDouble(matrix->m11());
      WriteDouble(matrix->m12());
      WriteDouble(matrix->m13());
      WriteDouble(matrix->m14());
      WriteDouble(matrix->m21());
      WriteDouble(matrix->m22());
      WriteDouble(matrix->m23());
      WriteDouble(matrix->m24());
      WriteDouble(matrix->m31());
      WriteDouble(matrix->m32());
      WriteDouble(matrix->m33());
      WriteDouble(matrix->m34());
      WriteDouble(matrix->m41());
      WriteDouble(matrix->m42());
      WriteDouble(matrix->m43());
      WriteDouble(matrix->m44());
    }
    return true;
  }
  if (auto* message_port = dispatcher.ToMostDerived<MessagePort>()) {
    size_t index = kNotFound;
    if (transferables_)
      index = transferables_->message_ports.Find(message_port);
    if (index == kNotFound) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "A MessagePort could not be cloned because it was not transferred.");
      return false;
    }
    DCHECK_LE(index, std::numeric_limits<uint32_t>::max());
    WriteAndRequireInterfaceTag(kMessagePortTag);
    WriteUint32(static_cast<uint32_t>(index));
    return true;
  }
  if (auto* mojo_handle = dispatcher.ToMostDerived<MojoHandle>()) {
    if (!RuntimeEnabledFeatures::MojoJSEnabled())
      return false;
    size_t index = kNotFound;
    if (transferables_)
      index = transferables_->mojo_handles.Find(mojo_handle);
    if (index == kNotFound) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "A MojoHandle could not be cloned because it was not transferred.");
      return false;
    }
    DCHECK_LE(index, std::numeric_limits<uint32_t>::max());
    serialized_script_value_->MojoHandles().push_back(
        mojo_handle->TakeHandle());
    index = serialized_script_value_->MojoHandles().size() - 1;
    WriteAndRequireInterfaceTag(kMojoHandleTag);
    WriteUint32(static_cast<uint32_t>(index));
    return true;
  }
  if (auto* canvas = dispatcher.ToMostDerived<OffscreenCanvas>()) {
    size_t index = kNotFound;
    if (transferables_)
      index = transferables_->offscreen_canvases.Find(canvas);
    if (index == kNotFound) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "An OffscreenCanvas could not be cloned "
          "because it was not transferred.");
      return false;
    }
    if (canvas->IsNeutered()) {
      exception_state.ThrowDOMException(DOMExceptionCode::kDataCloneError,
                                        "An OffscreenCanvas could not be "
                                        "transferred because it was detached.");
      return false;
    }
    if (canvas->RenderingContext()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kInvalidStateError,
          "An OffscreenCanvas could not be transferred "
          "because it had a rendering context.");
      return false;
    }
    SerializedTextDirectionSettings serialized_direction(
        canvas->GetTextDirection(nullptr));
    WriteAndRequireInterfaceTag(kOffscreenCanvasTransferTag);
    WriteUint32(canvas->width());
    WriteUint32(canvas->height());
    WriteUTF8String(canvas->GetLocale()->LocaleString());
    WriteUint32Enum(serialized_direction.GetSerializedTextDirection());
    const bool has_placeholder = canvas->HasPlaceholderCanvas();
    WriteUint32(has_placeholder ? 1 : 0);
    if (has_placeholder) {
      WriteUint32(base::checked_cast<uint32_t>(
          serialized_script_value_->offscreen_canvas_placeholders_.size()));
      serialized_script_value_->offscreen_canvas_placeholders_.push_back(
          SerializedScriptValue::OffscreenCanvasPlaceholderIds{
              .canvas_id = canvas->PlaceholderCanvasId(),
              .client_id = canvas->ClientId(),
              .sink_id = canvas->SinkId(),
          });
    }
    return true;
  }
  if (auto* stream = dispatcher.ToMostDerived<ReadableStream>()) {
    return WriteReadableStream(stream, exception_state);
  }
  if (auto* stream = dispatcher.ToMostDerived<WritableStream>()) {
    return WriteWritableStream(stream, exception_state);
  }
  if (auto* stream = dispatcher.ToMostDerived<TransformStream>()) {
    size_t index = kNotFound;
    if (transferables_)
      index = transferables_->transform_streams.Find(stream);
    if (index == kNotFound) {
      exception_state.ThrowDOMException(DOMExceptionCode::kDataCloneError,
                                        "A TransformStream could not be cloned "
                                        "because it was not transferred.");
      return false;
    }
    // https://streams.spec.whatwg.org/#ts-transfer
    // 3. If ! IsReadableStreamLocked(readable) is true, throw a
    //    "DataCloneError" DOMException.
    // 4. If ! IsWritableStreamLocked(writable) is true, throw a
    //    "DataCloneError" DOMException.
    if (stream->Readable()->locked() || stream->Writable()->locked()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "A TransformStream could not be cloned because it was locked");
      return false;
    }
    WriteAndRequireInterfaceTag(kTransformStreamTransferTag);
    DCHECK(transferables_);
    // TransformStreams use two ports each. The stored index is the index of the
    // first one. The first TransformStream is stored in the array after all the
    // ReadableStreams and WritableStreams.
    WriteUint32(static_cast<uint32_t>(index * 2 +
                                      transferables_->readable_streams.size() +
                                      transferables_->writable_streams.size()));
    return true;
  }
  if (auto* exception = dispatcher.ToMostDerived<DOMException>()) {
    WriteAndRequireInterfaceTag(kDOMExceptionTag);
    WriteUTF8String(exception->name());
    WriteUTF8String(exception->message());
    // We may serialize the stack property in the future, so we store a null
    // string in order to avoid future scheme changes.
    String stack_unused;
    WriteUTF8String(stack_unused);
    return true;
  }
  if (auto* quota_exceeded_error =
          dispatcher.ToMostDerived<QuotaExceededError>()) {
    WriteAndRequireInterfaceTag(kQuotaExceededErrorTag);
    WriteUTF8String(quota_exceeded_error->message());
    // We may serialize the stack property in the future, so we store a null
    // string in order to avoid future scheme changes.
    String stack_unused;
    WriteUTF8String(stack_unused);
    WriteUint32(quota_exceeded_error->quota().has_value() ? 1 : 0);
    WriteDouble(quota_exceeded_error->quota().value_or(0.0));
    WriteUint32(quota_exceeded_error->requested().has_value() ? 1 : 0);
    WriteDouble(quota_exceeded_error->requested().value_or(0.0));
    return true;
  }
  if (auto* tool_execution_error =
          dispatcher.ToMostDerived<ToolExecutionError>()) {
    WriteAndRequireInterfaceTag(kToolExecutionErrorTag);
    WriteUTF8String(tool_execution_error->message());
    // Like every DOMException format above, this reserves a slot for the stack,
    // which isn't serialized, so that serializing it later doesn't change the
    // format. (Stored serializations, e.g. in IndexedDB, outlive the code.)
    String stack_unused;
    WriteUTF8String(stack_unused);
    // `cause` is an arbitrary JavaScript value, so serialize it as part of this
    // serialization (https://html.spec.whatwg.org/C#sub-serialization), which
    // also handles references between it and the rest of the value.
    //
    // The tool's Errors lost their stacks before `cause` reached this realm
    // (see `SerializeToolRejectionReason()`), so this doesn't strip stacks
    // again: any Error in `cause` that has one was given it, or added, by
    // script in this realm, which may send its own stacks, as with any Error.
    v8::TryCatch try_catch(script_state_->GetIsolate());
    if (serializer_
            .WriteValue(script_state_->GetContext(),
                        tool_execution_error->cause(script_state_).V8Value())
            .IsNothing()) {
      exception_state.RethrowV8Exception(try_catch);
      return false;
    }
    return true;
  }
  if (auto* config = dispatcher.ToMostDerived<FencedFrameConfig>()) {
    if (for_storage_) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kDataCloneError,
          "A FencedFrameConfig cannot be serialized for storage.");
      return false;
    }

    WriteAndRequireInterfaceTag(kFencedFrameConfigTag);

    WriteUTF8String(
        config->GetValueIgnoringVisibility<FencedFrameConfig::Attribute::kURL>()
            .GetString());
    WriteUint32(static_cast<uint32_t>(
        config->GetAttributeVisibility<FencedFrameConfig::Attribute::kURL>(
            PassKey())));
    WriteUint32(config->deprecated_should_freeze_initial_size(PassKey()));
    std::optional<KURL> urn_uuid = config->urn_uuid(PassKey());
    WriteUTF8String(urn_uuid ? urn_uuid->GetString() : g_empty_string);

    std::optional<gfx::Size> container_size = config->container_size(PassKey());
    WriteUint32(container_size.has_value());
    if (container_size.has_value()) {
      WriteUint32(container_size ? container_size->width() : 0);
      WriteUint32(container_size ? container_size->height() : 0);
    }

    std::optional<gfx::Size> content_size = config->content_size(PassKey());
    WriteUint32(content_size.has_value());
    if (content_size.has_value()) {
      WriteUint32(content_size ? content_size->width() : 0);
      WriteUint32(content_size ? content_size->height() : 0);
    }

    return true;
  }
  return false;
}

bool V8ScriptValueSerializer::WriteReadableStream(
    ReadableStream* stream,
    ExceptionState& exception_state) {
  size_t index = kNotFound;
  if (transferables_) {
    index = transferables_->readable_streams.Find(stream);
  }
  if (index == kNotFound) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kDataCloneError,
        "A ReadableStream could not be cloned because it was not transferred.");
    return false;
  }
  if (stream->IsLocked()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kDataCloneError,
        "A ReadableStream could not be cloned because it was locked");
    return false;
  }
  WriteAndRequireInterfaceTag(kReadableStreamTransferTag);
  WriteUint32(static_cast<uint32_t>(index));
  return true;
}

bool V8ScriptValueSerializer::WriteWritableStream(
    WritableStream* stream,
    ExceptionState& exception_state) {
  size_t index = kNotFound;
  if (transferables_) {
    index = transferables_->writable_streams.Find(stream);
  }
  if (index == kNotFound) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kDataCloneError,
        "A WritableStream could not be cloned because it was not transferred.");
    return false;
  }
  if (stream->locked()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kDataCloneError,
        "A WritableStream could not be cloned because it was locked");
    return false;
  }
  WriteAndRequireInterfaceTag(kWritableStreamTransferTag);
  DCHECK(transferables_);
  // The index calculation depends on the order that TransferReadableStreams
  // and TransferWritableStreams are called in
  // V8ScriptValueSerializer::FinalizeTransfer.
  WriteUint32(
      static_cast<uint32_t>(index + transferables_->readable_streams.size()));
  return true;
}

bool V8ScriptValueSerializer::WriteFile(File* file,
                                        ExceptionState& exception_state) {
  if (blob_info_array_) {
    size_t index = blob_info_array_->size();
    DCHECK_LE(index, std::numeric_limits<uint32_t>::max());
    blob_info_array_->emplace_back(
        file->GetBlobDataHandle(), file->name(), file->type(),
        file->LastModifiedTimeForSerialization(), file->size());
    WriteUint32(static_cast<uint32_t>(index));
  } else {
    WriteUTF8String(file->HasBackingFile() ? file->GetPath() : g_empty_string);
    WriteUTF8String(file->name());
    WriteUTF8String(file->webkitRelativePath());
    WriteUTF8String(AttachBlob(file->GetBlobDataHandle()));
    WriteUTF8String(file->type());
    // Historically we sometimes wouldn't write metadata. This next integer was
    // 1 or 0 to indicate if metadata is present. Now we always write metadata,
    // hence always have this hardcoded 1.
    WriteUint32(1);
    WriteUint64(file->size());
    std::optional<base::Time> last_modified =
        file->LastModifiedTimeForSerialization();
    WriteDouble(last_modified
                    ? last_modified->InMillisecondsFSinceUnixEpochIgnoringNull()
                    : std::numeric_limits<double>::quiet_NaN());
    WriteUint32(file->GetUserVisibility() == File::kIsUserVisible ? 1 : 0);
  }
  return true;
}

void V8ScriptValueSerializer::ThrowDataCloneError(
    v8::Local<v8::String> v8_message) {
  V8ThrowDOMException::Throw(
      script_state_->GetIsolate(), DOMExceptionCode::kDataCloneError,
      ToBlinkString<String>(script_state_->GetIsolate(), v8_message,
                            kDoNotExternalize));
}

v8::Maybe<bool> V8ScriptValueSerializer::IsHostObject(
    v8::Isolate* isolate,
    v8::Local<v8::Object> object) {
  // TODO(328117814): upstream this check to v8 so we don't need to call
  // delegate for this.
  return v8::Just(object->IsApiWrapper());
}

v8::Maybe<bool> V8ScriptValueSerializer::WriteHostObject(
    v8::Isolate* isolate,
    v8::Local<v8::Object> object) {
  DCHECK_EQ(isolate, script_state_->GetIsolate());

  if (skip_wrapped_objects_) {
    return v8::Just(true);
  }
  ExceptionState exception_state(isolate);

  if (!V8DOMWrapper::IsWrapper(isolate, object)) {
    exception_state.ThrowDOMException(DOMExceptionCode::kDataCloneError,
                                      "An object could not be cloned.");
    return v8::Nothing<bool>();
  }
  ScriptWrappable* wrappable = ToAnyScriptWrappable(isolate, object);
  // TODO(crbug.com/1353299): Remove this CHECK after an investigation.
  CHECK(wrappable);
  bool wrote_dom_object = WriteDOMObject(wrappable, exception_state);
  if (wrote_dom_object) {
    DCHECK(!exception_state.HadException());
    return v8::Just(true);
  }
  if (!exception_state.HadException()) {
    StringView interface = ToWrapperTypeInfo(wrappable)->interface_name;
    exception_state.ThrowDOMException(
        DOMExceptionCode::kDataCloneError,
        StrCat({interface, " object could not be cloned."}));
  }
  return v8::Nothing<bool>();
}

namespace {

DOMSharedArrayBuffer* ToSharedArrayBuffer(v8::Isolate* isolate,
                                          v8::Local<v8::Value> value,
                                          ExceptionState& exception_state) {
  if (!value->IsSharedArrayBuffer()) [[unlikely]] {
    exception_state.ThrowTypeError(
        ExceptionMessages::FailedToConvertJSValue("SharedArrayBuffer"));
    return nullptr;
  }

  v8::Local<v8::SharedArrayBuffer> v8_shared_array_buffer =
      value.As<v8::SharedArrayBuffer>();
  if (auto* shared_array_buffer = ToScriptWrappable<DOMSharedArrayBuffer>(
          isolate, v8_shared_array_buffer)) {
    return shared_array_buffer;
  }

  // Transfer the ownership of the allocated memory to a DOMArrayBuffer without
  // copying.
  ArrayBufferContents contents(v8_shared_array_buffer->GetBackingStore());
  DOMSharedArrayBuffer* shared_array_buffer =
      DOMSharedArrayBuffer::Create(contents);
  v8::Local<v8::Object> wrapper = shared_array_buffer->AssociateWithWrapper(
      isolate, shared_array_buffer->GetWrapperTypeInfo(),
      v8_shared_array_buffer);
  DCHECK(wrapper == v8_shared_array_buffer);
  return shared_array_buffer;
}

}  // namespace

v8::Maybe<uint32_t> V8ScriptValueSerializer::GetSharedArrayBufferId(
    v8::Isolate* isolate,
    v8::Local<v8::SharedArrayBuffer> v8_shared_array_buffer) {
  DCHECK_EQ(isolate, script_state_->GetIsolate());

  ExceptionState exception_state(isolate);

  if (!HasValidExecutionContext(script_state_)) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kDataCloneError,
        "A SharedArrayBuffer cannot be cloned in a detached context.");
    return v8::Nothing<uint32_t>();
  }

  if (for_storage_) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kDataCloneError,
        "A SharedArrayBuffer can not be serialized for storage.");
    return v8::Nothing<uint32_t>();
  }

  // The SharedArrayBuffer here may be a WebAssembly memory and can therefore be
  // bigger than the 2GB limit of JavaScript SharedArrayBuffers that gets
  // checked in NativeValueTraits<DOMSharedArrayBuffer>::NativeValue(). The
  // code here can handle bigger SharedArrayBuffers, because the ByteLength
  // field of the Shared ArrayBuffer does not get accessed. However, it is not
  // possible to reuse NativeValueTraits<DOMSharedArrayBuffer>::NativeValue().
  // TODO(1201109): Use NativeValueTraits<DOMSharedArrayBuffer>::NativeValue()
  // again once the bounds check there got removed.
  DOMSharedArrayBuffer* shared_array_buffer =
      ToSharedArrayBuffer(isolate, v8_shared_array_buffer, exception_state);
  if (exception_state.HadException())
    return v8::Nothing<uint32_t>();

  // The index returned from this function will be serialized into the data
  // stream. When deserializing, this will be used to index into the
  // sharedArrayBufferContents array of the SerializedScriptValue.
  uint32_t index = shared_array_buffers_.Find(shared_array_buffer);
  if (index == kNotFound) {
    shared_array_buffers_.push_back(shared_array_buffer);
    index = shared_array_buffers_.size() - 1;
  }
  return v8::Just<uint32_t>(index);
}

v8::Maybe<uint32_t> V8ScriptValueSerializer::GetWasmModuleTransferId(
    v8::Isolate* isolate,
    v8::Local<v8::WasmModuleObject> module) {
  if (for_storage_) {
    V8ThrowDOMException::Throw(
        isolate, DOMExceptionCode::kDataCloneError,
        "A WebAssembly.Module can not be serialized for storage.");
    return v8::Nothing<uint32_t>();
  }

  switch (wasm_policy_) {
    case Options::kSerialize:
      return v8::Nothing<uint32_t>();

    case Options::kBlockedInNonSecureContext: {
      // This happens, currently, when we try to serialize to IndexedDB
      // in an non-secure context.
      V8ThrowDOMException::Throw(isolate, DOMExceptionCode::kDataCloneError,
                                 "Serializing WebAssembly modules in "
                                 "non-secure contexts is not allowed.");
      return v8::Nothing<uint32_t>();
    }

    case Options::kTransfer: {
      // We don't expect scenarios with numerous wasm modules being transferred
      // around. Most likely, we'll have one module. The vector approach is
      // simple and should perform sufficiently well under these expectations.
      serialized_script_value_->WasmModules().push_back(
          module->GetCompiledModule());
      uint32_t size =
          static_cast<uint32_t>(serialized_script_value_->WasmModules().size());
      DCHECK_GE(size, 1u);
      return v8::Just(size - 1);
    }

    case Options::kUnspecified:
      NOTREACHED();
  }
  return v8::Nothing<uint32_t>();
}

void* V8ScriptValueSerializer::ReallocateBufferMemory(void* old_buffer,
                                                      size_t size,
                                                      size_t* actual_size) {
  *actual_size = Partitions::BufferPotentialCapacity(size);
  return Partitions::BufferTryRealloc(old_buffer, *actual_size,
                                      "SerializedScriptValue buffer");
}

void V8ScriptValueSerializer::FreeBufferMemory(void* buffer) {
  return Partitions::BufferFree(buffer);
}

bool V8ScriptValueSerializer::AdoptSharedValueConveyor(
    v8::Isolate* isolate,
    v8::SharedValueConveyor&& conveyor) {
  auto* execution_context = ExecutionContext::From(script_state_);
  if (for_storage_ || !HasValidExecutionContext(script_state_) ||
      !execution_context->SharedArrayBufferTransferAllowed()) {
    V8ThrowDOMException::Throw(
        isolate, DOMExceptionCode::kDataCloneError,
        for_storage_
            ? "A shared JS value cannot be serialized for storage."
            : "Shared JS value conveyance requires self.crossOriginIsolated.");
    return false;
  }
  serialized_script_value_->shared_value_conveyor_.emplace(std::move(conveyor));
  return true;
}

String V8ScriptValueSerializer::AttachBlob(
    scoped_refptr<BlobDataHandle> blob_data) {
  // The blob used to be keyed on its UUID from the BlobRegistry/
  // BlobStorageContext, however there was no actual connection to that
  // system here. Now the blob "key" is simply an index into an array. This
  // is not backwards-compatible, however the only feature that actually
  // stores blobs to disk and successfully reads them back is IndexedDB,
  // which uses `blob_info_array_` (above). The features that use
  // `BlobDataHandles()` code path for disk [de]serialization never
  // succeeded with blobs because there was no code that re-created
  // `BlobDataHandles()` before deserialization. (This does work for
  // in-memory serialization/deserialization, such as broadcast channels.)
  //
  // To avoid complicated updates to serialization/deserialization code and
  // SerializedScriptValue::kWireFormatVersion, we keep storing the key as a
  // string.
  BlobDataHandleArray& handles = serialized_script_value_->BlobDataHandles();
  String blob_key = String::Number(handles.size());
  handles.push_back(std::move(blob_data));
  return blob_key;
}

}  // namespace blink
