// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/serialization/v8_script_value_deserializer.h"

#include <array>
#include <limits>
#include <optional>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/checked_math.h"
#include "base/rand_util.h"
#include "base/time/time.h"
#include "gin/public/isolate_holder.h"
#include "third_party/blink/public/common/fenced_frame/fenced_frame_utils.h"
#include "third_party/blink/public/platform/web_blob_info.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/serialization_tag.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/trailer_reader.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/unpacked_serialized_script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/v8_script_value_serializer.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_blob.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_matrix.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_matrix_read_only.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_point.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_point_init.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_point_read_only.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_quad.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_rect.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_rect_read_only.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_element_image.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_fenced_frame_config.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_file.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_file_list.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_bitmap.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_data.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_message_port.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_mojo_handle.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_offscreen_canvas.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_quota_exceeded_error.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_throw_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_execution_error.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_transform_stream.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_writable_stream.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/quota_exceeded_error.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/fileapi/blob.h"
#include "third_party/blink/renderer/core/fileapi/file.h"
#include "third_party/blink/renderer/core/fileapi/file_list.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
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
#include "third_party/blink/renderer/core/inspector/inspector_audits_issue.h"
#include "third_party/blink/renderer/core/messaging/message_port.h"
#include "third_party/blink/renderer/core/mojo/mojo_handle.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/script_tools/tool_execution_error.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/core/streams/readable_stream_transferring_optimizer.h"
#include "third_party/blink/renderer/core/streams/transform_stream.h"
#include "third_party/blink/renderer/core/streams/writable_stream.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_shared_array_buffer.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_per_isolate_data.h"
#include "third_party/blink/renderer/platform/file_metadata.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/layout_locale.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_to_number.h"

namespace blink {

namespace {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ScriptValueDeserializationEvent)
enum class ScriptValueDeserializationEvent {
  kAttempted = 0,
  kSucceeded = 1,
  kFailed = 2,
  kBlobLookupFailed = 3,
  kFileLookupFailed = 4,
  kBlobDeserializationSucceeded = 5,
  kFileDeserializationSucceeded = 6,
  kMaxValue = kFileDeserializationSucceeded,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/blink/enums.xml:ScriptValueDeserializationEvent)

void RecordDeserializationEvent(const String& histogram_variant,
                                ScriptValueDeserializationEvent event) {
  if (histogram_variant.IsNull()) {
    return;
  }
  CHECK(!histogram_variant.empty());
  base::UmaHistogramEnumeration(
      StrCat({"Blink.ScriptValueDeserialization.", histogram_variant}).Utf8(),
      event);
}

// The "Blink-side" serialization version, which defines how Blink will behave
// during the serialization process. The serialization format has two
// "envelopes": an outer one controlled by Blink and an inner one by V8.
//
// They are formatted as follows:
// [version tag] [Blink version] [version tag] [v8 version] ...
//
// Before version 16, there was only a single envelope and the version number
// for both parts was always equal.
//
// See also V8ScriptValueDeserializer.cpp.
const uint32_t kMinVersionForSeparateEnvelope = 16;

// Returns the number of bytes consumed reading the Blink version envelope, and
// sets |*version| to the version. If no Blink envelope was detected, zero is
// returned.
size_t ReadVersionEnvelope(SerializedScriptValue* serialized_script_value,
                           uint32_t* out_version) {
  auto data = serialized_script_value->GetWireData();
  if (data.empty() || data[0] != kVersionTag) {
    return 0;
  }

  // Read a 32-bit unsigned integer from varint encoding.
  uint32_t version = 0;
  size_t i = 1;
  unsigned shift = 0;
  bool has_another_byte;
  do {
    if (i >= data.size()) {
      return 0;
    }
    uint8_t byte = data[i];
    if (shift < 32) [[likely]] {
      version |= static_cast<uint32_t>(byte & 0x7f) << shift;
      shift += 7;
    }
    has_another_byte = byte & 0x80;
    i++;
  } while (has_another_byte);

  // If the version in the envelope is too low, this was not a Blink version
  // envelope.
  if (version < kMinVersionForSeparateEnvelope)
    return 0;

  // These versions expect a trailer offset in the envelope.
  if (version >= TrailerReader::kMinWireFormatVersion) {
    static constexpr size_t kTrailerOffsetDataSize =
        1 + sizeof(uint64_t) + sizeof(uint32_t);
    DCHECK_LT(i, std::numeric_limits<size_t>::max() - kTrailerOffsetDataSize);
    i += kTrailerOffsetDataSize;
    if (i >= data.size()) {
      return 0;
    }
  }

  // Otherwise, we did read the envelope. Hurray!
  *out_version = version;
  return i;
}

MessagePort* CreateEntangledPort(ScriptState* script_state,
                                 const MessagePortChannel& channel) {
  MessagePort* const port =
      MakeGarbageCollected<MessagePort>(*ExecutionContext::From(script_state));
  port->Entangle(channel);
  return port;
}

}  // namespace

V8ScriptValueDeserializer::V8ScriptValueDeserializer(
    ScriptState* script_state,
    UnpackedSerializedScriptValue* unpacked_value,
    const Options& options)
    : V8ScriptValueDeserializer(script_state,
                                unpacked_value,
                                unpacked_value->Value(),
                                options) {}

V8ScriptValueDeserializer::V8ScriptValueDeserializer(
    ScriptState* script_state,
    scoped_refptr<SerializedScriptValue> value,
    const Options& options)
    : V8ScriptValueDeserializer(script_state,
                                nullptr,
                                std::move(value),
                                options) {
  DCHECK(!serialized_script_value_->HasPackedContents())
      << "If the provided SerializedScriptValue could contain packed contents "
         "due to transfer, then it must be unpacked before deserialization. "
         "See SerializedScriptValue::Unpack.";
}

V8ScriptValueDeserializer::V8ScriptValueDeserializer(
    ScriptState* script_state,
    UnpackedSerializedScriptValue* unpacked_value,
    scoped_refptr<SerializedScriptValue> value,
    const Options& options)
    : script_state_(script_state),
      unpacked_value_(unpacked_value),
      serialized_script_value_(value),
      slow_mode_(options.slow_mode),
      deserializer_(script_state_->GetIsolate(),
                    serialized_script_value_->Data(),
                    serialized_script_value_->DataLengthInBytes(),
                    this),
      transferred_message_ports_(options.message_ports),
      blob_info_array_(options.blob_info),
      histogram_variant_(options.histogram_variant) {
  deserializer_.SetSupportsLegacyWireFormat(true);
  if (!serialized_script_value_->SharedImmutableArrayBuffersContents()
           .empty()) {
    auto* execution_context = ExecutionContext::From(script_state_);
    CHECK(execution_context->SharedArrayBufferTransferAllowed());
    deserializer_.SetSharedImmutableBackingStores(
        serialized_script_value_->ReleaseSharedImmutableBackingStores());
  }
}

v8::Local<v8::Value> V8ScriptValueDeserializer::Deserialize() {
#if DCHECK_IS_ON()
  DCHECK(!deserialize_invoked_);
  deserialize_invoked_ = true;
#endif

  v8::Isolate* isolate = script_state_->GetIsolate();
  v8::EscapableHandleScope scope(isolate);
  v8::TryCatch try_catch(isolate);
  v8::Local<v8::Context> context = script_state_->GetContext();

  RecordDeserializationEvent(histogram_variant_,
                             ScriptValueDeserializationEvent::kAttempted);

  size_t version_envelope_size =
      ReadVersionEnvelope(serialized_script_value_.get(), &version_);
  if (version_envelope_size) {
    const void* blink_envelope;
    bool read_envelope = ReadRawBytes(version_envelope_size, &blink_envelope);
    DCHECK(read_envelope);
    DCHECK_GE(version_, kMinVersionForSeparateEnvelope);
  } else {
    DCHECK_EQ(version_, 0u);
  }

  bool read_header;
  if (!deserializer_.ReadHeader(context).To(&read_header)) {
    has_error_ = true;
    RecordDeserializationEvent(histogram_variant_,
                               ScriptValueDeserializationEvent::kFailed);
    return v8::Null(isolate);
  }
  DCHECK(read_header);

  // If there was no Blink envelope earlier, Blink shares the wire format
  // version from the V8 header.
  if (!version_)
    version_ = deserializer_.GetWireFormatVersion();

  // Prepare to transfer the provided transferables.
  Transfer();

  v8::Local<v8::Value> value;
  if (!deserializer_.ReadValue(context).ToLocal(&value)) {
    has_error_ = true;
    RecordDeserializationEvent(histogram_variant_,
                               ScriptValueDeserializationEvent::kFailed);
    return v8::Null(isolate);
  }

  if (slow_mode_ && value->IsObject()) {
    // TODO(caseq): consider additionally gating this on payload size.
    MaskDeserializationTimings(value.As<v8::Object>());
  }
  RecordDeserializationEvent(histogram_variant_,
                             ScriptValueDeserializationEvent::kSucceeded);
  return scope.Escape(value);
}

namespace {

class DummyDeserializerDelegate final : public v8::ValueDeserializer::Delegate {
  STACK_ALLOCATED();

 public:
  explicit DummyDeserializerDelegate(SerializedScriptValue& value)
      : serialized_script_value_(value) {}

  ~DummyDeserializerDelegate() override = default;

 private:
  v8::MaybeLocal<v8::Object> ReadHostObject(v8::Isolate* isolate) override {
    return v8::Object::New(isolate);
  }

  // This and the one below are simplified version of implementations in the
  // 'production' delegate that remove dependencies on
  // ExecutionContext/ScriptState and assume additional invariants following
  // from the fact that the serialization is performed in the same process.
  v8::MaybeLocal<v8::WasmModuleObject> GetWasmModuleFromId(
      v8::Isolate* isolate,
      uint32_t id) override {
    if (id < serialized_script_value_.WasmModules().size()) {
      return v8::WasmModuleObject::FromCompiledModule(
          isolate, serialized_script_value_.WasmModules()[id]);
    }
    CHECK(serialized_script_value_.WasmModules().empty());
    return v8::MaybeLocal<v8::WasmModuleObject>();
  }

  v8::MaybeLocal<v8::SharedArrayBuffer> GetSharedArrayBufferFromId(
      v8::Isolate* isolate,
      uint32_t id) override {
    auto& shared_array_buffers_contents =
        serialized_script_value_.SharedArrayBuffersContents();
    CHECK_LT(id, shared_array_buffers_contents.size());
    ArrayBufferContents& contents = shared_array_buffers_contents.at(id);
    return v8::SharedArrayBuffer::New(isolate, contents.BackingStore());
  }

  const v8::SharedValueConveyor* GetSharedValueConveyor(
      v8::Isolate* isolate) override {
    return serialized_script_value_.MaybeGetSharedValueConveyor();
  }

  SerializedScriptValue& serialized_script_value_;
};

}  // namespace

void V8ScriptValueDeserializer::MaskDeserializationTimings(
    v8::Local<v8::Object> value) {
  UseCounter::Count(ExecutionContext::From(script_state_),
                    WebFeature::kSlowDeserialization);
  V8ScriptValueSerializer::Options options;
  // Re-serialize the message while omitting script wrapped objects, so
  // that we don't have to deal wrapped objects while deserializing,
  // as our current wire format would require the delegate to explicitly
  // support many different types of objects, while not allowing us to
  // reuse production delegate, since it requires an ExecutionContext
  // which we do not have.

  options.script_wrappable_policy =
      V8ScriptValueSerializer::Options::kOmitWrappedObjects;
  options.wasm_policy = V8ScriptValueSerializer::Options::kTransfer;
  V8ScriptValueSerializer serializer(script_state_, options);
  ExceptionState exception_state(script_state_->GetIsolate());
  scoped_refptr<SerializedScriptValue> serialized =
      serializer.Serialize(value, exception_state);
  CHECK(!exception_state.HadException());

  auto task_runner = ExecutionContext::From(script_state_)
                         ->GetTaskRunner(TaskType::kPostedMessage);

  std::unique_ptr<v8::Isolate::CreateParams> params =
      gin::IsolateHolder::getDefaultIsolateParams();
  auto isolate_holder = std::make_unique<gin::IsolateHolder>(
      task_runner, gin::IsolateHolder::kSingleThread,
      gin::IsolateHolder::IsolateType::kUtility, std::move(params));
  v8::Isolate* isolate = isolate_holder->isolate();
  DummyDeserializerDelegate delegate(*serialized);
  v8::Isolate::Scope isolate_scope(isolate);
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = v8::Context::New(isolate);

  // Deserialize the message in an empty isolate a random number of times
  // to mask whether the time of the original deserialization in the
  // target isolate.
  int iterations = base::RandIntInclusive(4, 8);

  while (iterations--) {
    v8::ValueDeserializer deserializer(isolate, serialized->Data(),
                                       serialized->DataLengthInBytes(),
                                       &delegate);
    if (!serialized->SharedImmutableArrayBuffersContents().empty()) {
      deserializer.SetSharedImmutableBackingStores(
          serialized->ReleaseSharedImmutableBackingStores());
    }

    uint32_t version;
    size_t version_envelope_size =
        ReadVersionEnvelope(serialized.get(), &version);
    CHECK(version_envelope_size);
    const void* blink_envelope;
    CHECK(deserializer.ReadRawBytes(version_envelope_size, &blink_envelope));
    CHECK(deserializer.ReadHeader(context).FromMaybe(false));
    CHECK(!deserializer.ReadValue(context).IsEmpty());
  }
}

void V8ScriptValueDeserializer::Transfer() {
  // TODO(ricea): Make ExtendableMessageEvent store an
  // UnpackedSerializedScriptValue like MessageEvent does, and then this
  // special case won't be necessary.
  streams_ = std::move(serialized_script_value_->GetStreams());

  // There's nothing else to transfer if the deserializer was not given an
  // unpacked value.
  if (!unpacked_value_)
    return;

  // Transfer array buffers.
  const auto& array_buffers = unpacked_value_->ArrayBuffers();
  for (unsigned i = 0; i < array_buffers.size(); i++) {
    DOMArrayBufferBase* array_buffer = array_buffers.at(i);
    v8::Local<v8::Value> wrapper =
        ToV8Traits<DOMArrayBufferBase>::ToV8(script_state_, array_buffer);
    if (array_buffer->IsShared()) {
      // Crash if we are receiving a SharedArrayBuffer and this isn't allowed.
      auto* execution_context = ExecutionContext::From(script_state_);
      CHECK(execution_context->SharedArrayBufferTransferAllowed());

      DCHECK(wrapper->IsSharedArrayBuffer());
      deserializer_.TransferSharedArrayBuffer(
          i, v8::Local<v8::SharedArrayBuffer>::Cast(wrapper));
    } else {
      DCHECK(wrapper->IsArrayBuffer());
      deserializer_.TransferArrayBuffer(
          i, v8::Local<v8::ArrayBuffer>::Cast(wrapper));
    }
  }
}

bool V8ScriptValueDeserializer::ReadUnguessableToken(
    base::UnguessableToken* token_out) {
  uint64_t high;
  uint64_t low;
  if (!ReadUint64(&high) || !ReadUint64(&low))
    return false;
  std::optional<base::UnguessableToken> token =
      base::UnguessableToken::Deserialize(high, low);
  if (!token.has_value()) {
    return false;
  }
  *token_out = token.value();
  return true;
}

bool V8ScriptValueDeserializer::ReadUTF8String(String* string) {
  uint32_t utf8_length = 0;
  base::span<const uint8_t> utf8_data;
  if (!ReadUint32(&utf8_length) ||
      !ReadRawBytesToSpan(utf8_length, &utf8_data)) {
    return false;
  }
  *string = String::FromUtf8(utf8_data);

  // Decoding must have failed; this encoding does not distinguish between null
  // and empty strings.
  return !string->IsNull();
}

ScriptWrappable* V8ScriptValueDeserializer::ReadDOMObject(
    SerializationTag tag,
    ExceptionState& exception_state) {
  if (!ExecutionContextExposesInterface(
          ExecutionContext::From(GetScriptState()), tag)) {
    return nullptr;
  }
  switch (tag) {
    case kBlobTag: {
      if (Version() < 3)
        return nullptr;
      String blob_index_string, type;
      uint64_t size;
      if (!ReadUTF8String(&blob_index_string) || !ReadUTF8String(&type) ||
          !ReadUint64(&size)) {
        return nullptr;
      }
      auto blob_handle = GetBlobDataHandle(blob_index_string);
      if (!blob_handle) {
        RecordDeserializationEvent(
            histogram_variant_,
            ScriptValueDeserializationEvent::kBlobLookupFailed);
        return nullptr;
      }
      if (!recorded_blob_deserialization_success_) {
        recorded_blob_deserialization_success_ = true;
        RecordDeserializationEvent(
            histogram_variant_,
            ScriptValueDeserializationEvent::kBlobDeserializationSucceeded);
      }
      return MakeGarbageCollected<Blob>(std::move(blob_handle));
    }
    case kBlobIndexTag: {
      if (Version() < 6 || !blob_info_array_)
        return nullptr;
      uint32_t index = 0;
      if (!ReadUint32(&index) || index >= blob_info_array_->size())
        return nullptr;
      const WebBlobInfo& info = (*blob_info_array_)[index];
      auto blob_handle = info.GetBlobHandle();
      if (!blob_handle)
        return nullptr;
      return MakeGarbageCollected<Blob>(std::move(blob_handle));
    }
    case kFileTag:
      return ReadFile();
    case kFileIndexTag:
      return ReadFileIndex();
    case kFileListTag:
    case kFileListIndexTag: {
      // This does not presently deduplicate a File object and its entry in a
      // FileList, which is non-standard behavior.
      uint32_t length;
      if (!ReadUint32(&length))
        return nullptr;
      auto* file_list = MakeGarbageCollected<FileList>();
      for (uint32_t i = 0; i < length; i++) {
        if (File* file = (tag == kFileListTag ? ReadFile() : ReadFileIndex())) {
          file_list->Append(file);
        } else {
          return nullptr;
        }
      }
      return file_list;
    }
    case kImageBitmapTag: {
      SerializedPredefinedColorSpace predefined_color_space =
          SerializedPredefinedColorSpace::kSRGB;
      Vector<double> sk_color_space;
      SerializedPixelFormat canvas_pixel_format =
          SerializedPixelFormat::kNative8_LegacyObsolete;
      SerializedOpacityMode canvas_opacity_mode =
          SerializedOpacityMode::kOpaque;
      SerializedImageOrientation image_orientation =
          SerializedImageOrientation::kTopLeft;
      uint32_t origin_clean = 0, is_premultiplied = 0, width = 0, height = 0,
               byte_length = 0;
      const void* pixels = nullptr;
      if (Version() >= 18) {
        // read the list of key pair values for color settings, etc.
        bool is_done = false;
        do {
          ImageSerializationTag image_tag;
          if (!ReadUint32Enum<ImageSerializationTag>(&image_tag))
            return nullptr;
          switch (image_tag) {
            case ImageSerializationTag::kEndTag:
              is_done = true;
              break;
            case ImageSerializationTag::kPredefinedColorSpaceTag:
              if (!ReadUint32Enum<SerializedPredefinedColorSpace>(
                      &predefined_color_space)) {
                return nullptr;
              }
              break;
            case ImageSerializationTag::kParametricColorSpaceTag:
              sk_color_space.resize(kSerializedParametricColorSpaceLength);
              for (double& value : sk_color_space) {
                if (!ReadDouble(&value))
                  return nullptr;
              }
              break;
            case ImageSerializationTag::kCanvasPixelFormatTag:
              if (!ReadUint32Enum<SerializedPixelFormat>(&canvas_pixel_format))
                return nullptr;
              break;
            case ImageSerializationTag::kCanvasOpacityModeTag:
              if (!ReadUint32Enum<SerializedOpacityMode>(&canvas_opacity_mode))
                return nullptr;
              break;
            case ImageSerializationTag::kOriginCleanTag:
              if (!ReadUint32(&origin_clean) || origin_clean > 1)
                return nullptr;
              break;
            case ImageSerializationTag::kIsPremultipliedTag:
              if (!ReadUint32(&is_premultiplied) || is_premultiplied > 1)
                return nullptr;
              break;
            case ImageSerializationTag::kImageOrientationTag:
              if (!ReadUint32Enum<SerializedImageOrientation>(
                      &image_orientation))
                return nullptr;
              break;
            case ImageSerializationTag::kImageDataPixelFormatTag:
              // Does not apply to ImageBitmap.
              return nullptr;
          }
        } while (!is_done);
      } else if (!ReadUint32(&origin_clean) || origin_clean > 1 ||
                 !ReadUint32(&is_premultiplied) || is_premultiplied > 1) {
        return nullptr;
      }
      if (!ReadUint32(&width) || !ReadUint32(&height) ||
          !ReadUint32(&byte_length) || !ReadRawBytes(byte_length, &pixels))
        return nullptr;
      SerializedImageBitmapSettings settings(
          predefined_color_space, sk_color_space, canvas_pixel_format,
          canvas_opacity_mode, is_premultiplied, image_orientation);
      SkImageInfo info = settings.GetSkImageInfo(width, height);
      base::CheckedNumeric<uint32_t> computed_byte_length =
          info.computeMinByteSize();
      if (!computed_byte_length.IsValid() ||
          computed_byte_length.ValueOrDie() != byte_length)
        return nullptr;
      if (!origin_clean) {
        // Non-origin-clean ImageBitmap serialization/deserialization have
        // been deprecated.
        return nullptr;
      }
      SkPixmap pixmap(info, pixels, info.minRowBytes());
      return MakeGarbageCollected<ImageBitmap>(pixmap, origin_clean,
                                               settings.GetImageOrientation());
    }
    case kImageBitmapTransferTag: {
      uint32_t index = 0;
      if (!unpacked_value_)
        return nullptr;
      const auto& transferred_image_bitmaps = unpacked_value_->ImageBitmaps();
      if (!ReadUint32(&index) || index >= transferred_image_bitmaps.size())
        return nullptr;
      return transferred_image_bitmaps[index].Get();
    }
    case kElementImageTransferTag: {
      uint32_t index = 0;
      if (!unpacked_value_) {
        return nullptr;
      }
      const auto& transferred_element_images = unpacked_value_->ElementImages();
      if (!ReadUint32(&index) || index >= transferred_element_images.size()) {
        return nullptr;
      }
      return transferred_element_images[index].Get();
    }
    case kImageDataTag: {
      SerializedPredefinedColorSpace predefined_color_space =
          SerializedPredefinedColorSpace::kSRGB;
      SerializedImageDataPixelFormat image_data_pixel_format =
          SerializedImageDataPixelFormat::kRgbaUnorm8;
      if (Version() >= 18) {
        bool is_done = false;
        do {
          ImageSerializationTag image_tag;
          if (!ReadUint32Enum<ImageSerializationTag>(&image_tag))
            return nullptr;
          switch (image_tag) {
            case ImageSerializationTag::kEndTag:
              is_done = true;
              break;
            case ImageSerializationTag::kPredefinedColorSpaceTag:
              if (!ReadUint32Enum<SerializedPredefinedColorSpace>(
                      &predefined_color_space)) {
                return nullptr;
              }
              break;
            case ImageSerializationTag::kImageDataPixelFormatTag:
              if (!ReadUint32Enum<SerializedImageDataPixelFormat>(
                      &image_data_pixel_format)) {
                return nullptr;
              }
              break;
            case ImageSerializationTag::kCanvasPixelFormatTag:
            case ImageSerializationTag::kOriginCleanTag:
            case ImageSerializationTag::kIsPremultipliedTag:
            case ImageSerializationTag::kCanvasOpacityModeTag:
            case ImageSerializationTag::kParametricColorSpaceTag:
            case ImageSerializationTag::kImageOrientationTag:
              // Does not apply to ImageData.
              return nullptr;
          }
        } while (!is_done);
      }

      uint32_t width = 0, height = 0;
      if (!ReadUint32(&width) || !ReadUint32(&height)) {
        return nullptr;
      }

      uint64_t byte_length_64 = 0;
      size_t byte_length = 0;
      base::span<const uint8_t> pixel_data;
      if (!ReadUint64(&byte_length_64) ||
          !base::CheckedNumeric(byte_length_64).AssignIfValid(&byte_length) ||
          !ReadRawBytesToSpan(byte_length, &pixel_data)) {
        return nullptr;
      }

      SerializedImageDataSettings settings(predefined_color_space,
                                           image_data_pixel_format);
      ImageData* image_data = ImageData::ValidateAndCreate(
          width, height, std::nullopt, settings.GetImageDataSettings(),
          ImageData::ValidateAndCreateParams(), exception_state);
      if (!image_data) {
        return nullptr;
      }
      base::span<uint8_t> image_data_bytes = image_data->RawByteSpan();
      if (image_data_bytes.size() != pixel_data.size()) {
        return nullptr;
      }
      image_data_bytes.copy_from(pixel_data);
      return image_data;
    }
    case kDOMPointTag: {
      double x = 0, y = 0, z = 0, w = 1;
      if (!ReadDouble(&x) || !ReadDouble(&y) || !ReadDouble(&z) ||
          !ReadDouble(&w))
        return nullptr;
      return DOMPoint::Create(x, y, z, w);
    }
    case kDOMPointReadOnlyTag: {
      double x = 0, y = 0, z = 0, w = 1;
      if (!ReadDouble(&x) || !ReadDouble(&y) || !ReadDouble(&z) ||
          !ReadDouble(&w))
        return nullptr;
      return DOMPointReadOnly::Create(x, y, z, w);
    }
    case kDOMRectTag: {
      double x = 0, y = 0, width = 0, height = 0;
      if (!ReadDouble(&x) || !ReadDouble(&y) || !ReadDouble(&width) ||
          !ReadDouble(&height))
        return nullptr;
      return DOMRect::Create(x, y, width, height);
    }
    case kDOMRectReadOnlyTag: {
      return ReadDOMRectReadOnly();
    }
    case kDOMQuadTag: {
      std::array<DOMPointInit*, 4> point_inits;
      for (int i = 0; i < 4; ++i) {
        auto* init = DOMPointInit::Create();
        double x = 0, y = 0, z = 0, w = 0;
        if (!ReadDouble(&x) || !ReadDouble(&y) || !ReadDouble(&z) ||
            !ReadDouble(&w))
          return nullptr;
        init->setX(x);
        init->setY(y);
        init->setZ(z);
        init->setW(w);
        point_inits[i] = init;
      }
      return DOMQuad::Create(point_inits[0], point_inits[1], point_inits[2],
                             point_inits[3]);
    }
    case kDOMMatrix2DTag: {
      double values[6];
      for (double& d : values) {
        if (!ReadDouble(&d))
          return nullptr;
      }
      return DOMMatrix::CreateForSerialization(values);
    }
    case kDOMMatrix2DReadOnlyTag: {
      double values[6];
      for (double& d : values) {
        if (!ReadDouble(&d))
          return nullptr;
      }
      return DOMMatrixReadOnly::CreateForSerialization(values);
    }
    case kDOMMatrixTag: {
      double values[16];
      for (double& d : values) {
        if (!ReadDouble(&d))
          return nullptr;
      }
      return DOMMatrix::CreateForSerialization(values);
    }
    case kDOMMatrixReadOnlyTag: {
      double values[16];
      for (double& d : values) {
        if (!ReadDouble(&d))
          return nullptr;
      }
      return DOMMatrixReadOnly::CreateForSerialization(values);
    }
    case kMessagePortTag: {
      uint32_t index = 0;
      if (!ReadUint32(&index) || !transferred_message_ports_ ||
          index >= transferred_message_ports_->size())
        return nullptr;
      return (*transferred_message_ports_)[index].Get();
    }
    case kMojoHandleTag: {
      uint32_t index = 0;
      if (!RuntimeEnabledFeatures::MojoJSEnabled() || !ReadUint32(&index) ||
          index >= serialized_script_value_->MojoHandles().size()) {
        return nullptr;
      }
      return MakeGarbageCollected<MojoHandle>(
          std::move(serialized_script_value_->MojoHandles()[index]));
    }
    case kOffscreenCanvasTransferTag: {
      uint32_t width = 0, height = 0, has_placeholder = 0;
      SerializedTextDirection serialized_direction =
          SerializedTextDirection::kLtr;
      String locale_string;
      if (!ReadUint32(&width) || !ReadUint32(&height) ||
          !ReadUTF8String(&locale_string) ||
          !ReadUint32Enum<SerializedTextDirection>(&serialized_direction) ||
          !ReadUint32(&has_placeholder)) {
        return nullptr;
      }
      SerializedScriptValue::OffscreenCanvasPlaceholderIds placeholder_ids;
      if (has_placeholder) {
        uint32_t index = 0;
        if (has_placeholder != 1 || !ReadUint32(&index) ||
            index >= serialized_script_value_->OffscreenCanvasPlaceholders()
                         .size()) {
          return nullptr;
        }
        placeholder_ids =
            serialized_script_value_->OffscreenCanvasPlaceholders()[index];
      }
      OffscreenCanvas* canvas = OffscreenCanvas::Create(
          GetScriptState(), width, height, placeholder_ids.client_id,
          placeholder_ids.sink_id, placeholder_ids.canvas_id);
      canvas->SetLocale(LayoutLocale::Get(AtomicString(locale_string)));
      SerializedTextDirectionSettings direction_setting(serialized_direction);
      canvas->SetTextDirection(direction_setting.GetTextDirection());
      return canvas;
    }
    case kReadableStreamTransferTag: {
      uint32_t index = 0;
      if (!ReadUint32(&index) || index >= streams_.size()) {
        return nullptr;
      }
      return ReadableStream::Deserialize(
          script_state_,
          CreateEntangledPort(GetScriptState(), streams_[index].channel),
          std::move(streams_[index].readable_optimizer), exception_state);
    }
    case kWritableStreamTransferTag: {
      uint32_t index = 0;
      if (!ReadUint32(&index) || index >= streams_.size()) {
        return nullptr;
      }
      return WritableStream::Deserialize(
          script_state_,
          CreateEntangledPort(GetScriptState(), streams_[index].channel),
          std::move(streams_[index].writable_optimizer), exception_state);
    }
    case kTransformStreamTransferTag: {
      uint32_t index = 0;
      if (!ReadUint32(&index) ||
          index == std::numeric_limits<decltype(index)>::max() ||
          index + 1 >= streams_.size()) {
        return nullptr;
      }
      MessagePort* const port_for_readable =
          CreateEntangledPort(GetScriptState(), streams_[index].channel);
      MessagePort* const port_for_writable =
          CreateEntangledPort(GetScriptState(), streams_[index + 1].channel);

      // https://streams.spec.whatwg.org/#ts-transfer
      // 1. Let readableRecord be !
      //    StructuredDeserializeWithTransfer(dataHolder.[[readable]], the
      //    current Realm).
      ReadableStream* readable =
          ReadableStream::Deserialize(script_state_, port_for_readable,
                                      /*optimizer=*/nullptr, exception_state);
      if (!readable)
        return nullptr;

      // 2. Let writableRecord be !
      //    StructuredDeserializeWithTransfer(dataHolder.[[writable]], the
      //    current Realm).
      WritableStream* writable =
          WritableStream::Deserialize(script_state_, port_for_writable,
                                      /*optimizer=*/nullptr, exception_state);
      if (!writable)
        return nullptr;

      // 3. Set value.[[readable]] to readableRecord.[[Deserialized]].
      // 4. Set value.[[writable]] to writableRecord.[[Deserialized]].
      // 5. Set value.[[backpressure]], value.[[backpressureChangePromise]], and
      //    value.[[controller]] to undefined.
      return MakeGarbageCollected<TransformStream>(readable, writable);
    }
    case kDOMExceptionTag: {
      // See the serialization side for |stack_unused|.
      String name, message, stack_unused;
      if (!ReadUTF8String(&name) || !ReadUTF8String(&message) ||
          !ReadUTF8String(&stack_unused)) {
        return nullptr;
      }
      // DOMException::Create takes its arguments in the opposite order.
      return DOMException::Create(message, name);
    }
    case kQuotaExceededErrorTag: {
      // See the serialization side for |stack_unused|.
      String message, stack_unused;
      uint32_t has_quota, has_requested;
      double quota, requested;
      if (!ReadUTF8String(&message) || !ReadUTF8String(&stack_unused) ||
          !ReadUint32(&has_quota) || !ReadDouble(&quota) ||
          !ReadUint32(&has_requested) || !ReadDouble(&requested)) {
        return nullptr;
      }
      return QuotaExceededError::Create(
          message, has_quota ? std::make_optional(quota) : std::nullopt,
          has_requested ? std::make_optional(requested) : std::nullopt);
    }
    case kToolExecutionErrorTag: {
      // See the serialization side for |stack_unused|.
      String message, stack_unused;
      if (!ReadUTF8String(&message) || !ReadUTF8String(&stack_unused)) {
        return nullptr;
      }
      // The serialization side serialized `cause` as part of the same
      // serialization (https://html.spec.whatwg.org/C#sub-deserialization).
      // Unlike the spec's memory map, V8 only lets references resolve to this
      // object once it's returned, so a `cause` that refers back to this error
      // (e.g., after `error.cause.self = error`) fails to deserialize.
      v8::Isolate* isolate = script_state_->GetIsolate();
      v8::TryCatch try_catch(isolate);
      v8::Local<v8::Value> cause;
      if (!deserializer_.ReadValue(script_state_->GetContext())
               .ToLocal(&cause)) {
        if (try_catch.HasCaught()) {
          exception_state.RethrowV8Exception(try_catch);
        }
        return nullptr;
      }
      return ToolExecutionError::CreateForDeserialization(
          message, ScriptValue(isolate, cause));
    }
    case kFencedFrameConfigTag: {
      String url_string, urn_uuid_string;
      uint32_t has_container_size, container_width, container_height,
          has_content_size, content_width, content_height, freeze_initial_size;
      KURL url;
      std::optional<KURL> urn_uuid;
      FencedFrameConfig::AttributeVisibility url_visibility;
      std::optional<gfx::Size> container_size, content_size;

      if (!ReadUTF8String(&url_string) ||
          !ReadUint32Enum<FencedFrameConfig::AttributeVisibility>(
              &url_visibility) ||
          !ReadUint32(&freeze_initial_size) ||
          !ReadUTF8String(&urn_uuid_string)) {
        return nullptr;
      }

      if (!ReadUint32(&has_container_size)) {
        return nullptr;
      }
      if (has_container_size) {
        if (!ReadUint32(&container_width) || !ReadUint32(&container_height)) {
          return nullptr;
        }
        container_size = gfx::Size(container_width, container_height);
      }

      if (!ReadUint32(&has_content_size)) {
        return nullptr;
      }
      if (has_content_size) {
        if (!ReadUint32(&content_width) || !ReadUint32(&content_height)) {
          return nullptr;
        }
        content_size = gfx::Size(content_width, content_height);
      }

      // Validate the URL and URN values.
      url = KURL(url_string);
      if (!url.IsEmpty() && !url.IsValid()) {
        return nullptr;
      }
      if (blink::IsValidUrnUuidURL(GURL(urn_uuid_string.Utf8()))) {
        urn_uuid = KURL(urn_uuid_string);
      } else if (!urn_uuid_string.empty()) {
        return nullptr;
      }

      return FencedFrameConfig::Create(url, urn_uuid, container_size,
                                       content_size, url_visibility,
                                       freeze_initial_size);
    }
    default:
      break;
  }
  return nullptr;
}

File* V8ScriptValueDeserializer::ReadFile() {
  if (Version() < 3)
    return nullptr;
  String path, name, relative_path, blob_index_string, type;
  uint32_t has_snapshot = 0;
  uint64_t size = 0;
  std::optional<base::Time> last_modified;
  if (!ReadUTF8String(&path) || (Version() >= 4 && !ReadUTF8String(&name)) ||
      (Version() >= 4 && !ReadUTF8String(&relative_path)) ||
      !ReadUTF8String(&blob_index_string) || !ReadUTF8String(&type) ||
      (Version() >= 4 && !ReadUint32(&has_snapshot))) {
    return nullptr;
  }
  if (has_snapshot) {
    double last_modified_ms = 0;
    if (!ReadUint64(&size) || !ReadDouble(&last_modified_ms))
      return nullptr;
    if (Version() < 8)
      last_modified_ms *= base::Time::kMillisecondsPerSecond;
    if (std::isfinite(last_modified_ms)) {
      last_modified =
          base::Time::FromMillisecondsSinceUnixEpoch(last_modified_ms);
    }
  }
  uint32_t is_user_visible = 1;
  if (Version() >= 7 && !ReadUint32(&is_user_visible))
    return nullptr;
  const File::UserVisibility user_visibility =
      is_user_visible ? File::kIsUserVisible : File::kIsNotUserVisible;
  auto blob_handle = GetBlobDataHandle(blob_index_string);
  if (!blob_handle) {
    RecordDeserializationEvent(
        histogram_variant_, ScriptValueDeserializationEvent::kFileLookupFailed);
    return nullptr;
  }
  if (!recorded_file_deserialization_success_) {
    recorded_file_deserialization_success_ = true;
    RecordDeserializationEvent(
        histogram_variant_,
        ScriptValueDeserializationEvent::kFileDeserializationSucceeded);
  }
  return File::CreateFromSerialization(path, name, relative_path,
                                       user_visibility, has_snapshot, size,
                                       last_modified, std::move(blob_handle));
}

File* V8ScriptValueDeserializer::ReadFileIndex() {
  if (Version() < 6 || !blob_info_array_)
    return nullptr;
  uint32_t index;
  if (!ReadUint32(&index) || index >= blob_info_array_->size())
    return nullptr;
  const WebBlobInfo& info = (*blob_info_array_)[index];
  auto blob_handle = info.GetBlobHandle();
  if (!blob_handle)
    return nullptr;
  return File::CreateFromIndexedSerialization(info.FileName(), info.size(),
                                              info.LastModified(), blob_handle);
}

DOMRectReadOnly* V8ScriptValueDeserializer::ReadDOMRectReadOnly() {
  double x = 0, y = 0, width = 0, height = 0;
  if (!ReadDouble(&x) || !ReadDouble(&y) || !ReadDouble(&width) ||
      !ReadDouble(&height))
    return nullptr;
  return DOMRectReadOnly::Create(x, y, width, height);
}

scoped_refptr<BlobDataHandle> V8ScriptValueDeserializer::GetBlobDataHandle(
    const String& blob_index_string) {
  // The key used to be a UUID, now it is an index. We don't have to worry about
  // deserialization failing for UUIDs that were previously stored to disk
  // because UUID lookup always failed in disk storage contexts anyway.
  const BlobDataHandleArray& handles =
      serialized_script_value_->BlobDataHandles();
  std::optional<uint32_t> blob_index =
      StringToUint(blob_index_string, NumberParsingOptions());
  if (!blob_index || *blob_index >= handles.size()) {
    return nullptr;
  }
  return handles[static_cast<wtf_size_t>(*blob_index)];
}

v8::MaybeLocal<v8::Object> V8ScriptValueDeserializer::ReadHostObject(
    v8::Isolate* isolate) {
  DCHECK_EQ(isolate, script_state_->GetIsolate());
  ExceptionState exception_state(isolate);
  ScriptWrappable* wrappable = nullptr;
  SerializationTag tag = kVersionTag;
  if (ReadTag(&tag)) {
    wrappable = ReadDOMObject(tag, exception_state);
    if (exception_state.HadException())
      return v8::MaybeLocal<v8::Object>();
  }
  if (!wrappable) {
    exception_state.ThrowDOMException(DOMExceptionCode::kDataCloneError,
                                      "Unable to deserialize cloned data.");
    return v8::MaybeLocal<v8::Object>();
  }
  v8::Local<v8::Value> wrapper =
      ToV8Traits<ScriptWrappable>::ToV8(script_state_, wrappable);
  DCHECK(wrapper->IsObject());
  return wrapper.As<v8::Object>();
}

v8::MaybeLocal<v8::WasmModuleObject>
V8ScriptValueDeserializer::GetWasmModuleFromId(v8::Isolate* isolate,
                                               uint32_t id) {
  if (id < serialized_script_value_->WasmModules().size()) {
    return v8::WasmModuleObject::FromCompiledModule(
        isolate, serialized_script_value_->WasmModules()[id]);
  }
  CHECK(serialized_script_value_->WasmModules().empty());
  return v8::MaybeLocal<v8::WasmModuleObject>();
}

v8::MaybeLocal<v8::SharedArrayBuffer>
V8ScriptValueDeserializer::GetSharedArrayBufferFromId(v8::Isolate* isolate,
                                                      uint32_t id) {
  auto& shared_array_buffers_contents =
      serialized_script_value_->SharedArrayBuffersContents();
  if (id < shared_array_buffers_contents.size()) {
    ArrayBufferContents& contents = shared_array_buffers_contents.at(id);
    DOMSharedArrayBuffer* shared_array_buffer =
        DOMSharedArrayBuffer::Create(contents);
    v8::Local<v8::Value> wrapper = ToV8Traits<DOMSharedArrayBuffer>::ToV8(
        script_state_, shared_array_buffer);
    DCHECK(wrapper->IsSharedArrayBuffer());
    return v8::Local<v8::SharedArrayBuffer>::Cast(wrapper);
  }
  V8ThrowDOMException::Throw(isolate, DOMExceptionCode::kDataCloneError,
                             "Unable to deserialize SharedArrayBuffer.");
  // If the id does not map to a valid index, it is expected that the
  // SerializedScriptValue emptied its shared ArrayBufferContents when crossing
  // a process boundary.
  CHECK(shared_array_buffers_contents.empty());
  return v8::MaybeLocal<v8::SharedArrayBuffer>();
}

const v8::SharedValueConveyor*
V8ScriptValueDeserializer::GetSharedValueConveyor(v8::Isolate* isolate) {
  if (auto* conveyor =
          serialized_script_value_->MaybeGetSharedValueConveyor()) {
    return conveyor;
  }
  V8ThrowDOMException::Throw(isolate, DOMExceptionCode::kDataCloneError,
                             "Unable to deserialize shared JS value.");
  return nullptr;
}

// static
bool V8ScriptValueDeserializer::ExecutionContextExposesInterface(
    ExecutionContext* execution_context,
    SerializationTag interface_tag) {
  // If you're updating this, consider whether you should also update
  // V8ScriptValueSerializer to call TrailerWriter::RequireExposedInterface
  // (generally via WriteAndRequireInterfaceTag). Any interface which might
  // potentially not be exposed on all realms, even if not currently (i.e., most
  // or all) should probably be listed here.
  switch (interface_tag) {
    case kBlobTag:
    case kBlobIndexTag:
      return V8Blob::IsExposed(execution_context);
    case kFileTag:
    case kFileIndexTag:
      return V8File::IsExposed(execution_context);
    case kFileListTag:
    case kFileListIndexTag: {
      const bool is_exposed = V8FileList::IsExposed(execution_context);
      if (is_exposed)
        DCHECK(V8File::IsExposed(execution_context));
      return is_exposed;
    }
    case kImageBitmapTag:
    case kImageBitmapTransferTag:
      return V8ImageBitmap::IsExposed(execution_context);
    case kElementImageTransferTag:
      return V8ElementImage::IsExposed(execution_context);
    case kImageDataTag:
      return V8ImageData::IsExposed(execution_context);
    case kDOMPointTag:
      return V8DOMPoint::IsExposed(execution_context);
    case kDOMPointReadOnlyTag:
      return V8DOMPointReadOnly::IsExposed(execution_context);
    case kDOMRectTag:
      return V8DOMRect::IsExposed(execution_context);
    case kDOMRectReadOnlyTag:
      return V8DOMRectReadOnly::IsExposed(execution_context);
    case kDOMQuadTag:
      return V8DOMQuad::IsExposed(execution_context);
    case kDOMMatrix2DTag:
    case kDOMMatrixTag:
      return V8DOMMatrix::IsExposed(execution_context);
    case kDOMMatrix2DReadOnlyTag:
    case kDOMMatrixReadOnlyTag:
      return V8DOMMatrixReadOnly::IsExposed(execution_context);
    case kMessagePortTag:
      return V8MessagePort::IsExposed(execution_context);
    case kMojoHandleTag:
      // This would ideally be V8MojoHandle::IsExposed, but WebUSB tests
      // currently rely on being able to send handles to frames and workers
      // which don't otherwise have MojoJS exposed.
      return (execution_context->IsWindow() ||
              execution_context->IsWorkerGlobalScope()) &&
             RuntimeEnabledFeatures::MojoJSEnabled();
    case kOffscreenCanvasTransferTag:
      return V8OffscreenCanvas::IsExposed(execution_context);
    case kReadableStreamTransferTag:
      return V8ReadableStream::IsExposed(execution_context);
    case kWritableStreamTransferTag:
      return V8WritableStream::IsExposed(execution_context);
    case kTransformStreamTransferTag: {
      const bool is_exposed = V8TransformStream::IsExposed(execution_context);
      if (is_exposed) {
        DCHECK(V8ReadableStream::IsExposed(execution_context));
        DCHECK(V8WritableStream::IsExposed(execution_context));
      }
      return is_exposed;
    }
    case kDOMExceptionTag:
      return V8DOMException::IsExposed(execution_context);
    case kQuotaExceededErrorTag:
      return V8QuotaExceededError::IsExposed(execution_context);
    case kToolExecutionErrorTag:
      return V8ToolExecutionError::IsExposed(execution_context);
    case kFencedFrameConfigTag:
      return V8FencedFrameConfig::IsExposed(execution_context);
    default:
      return false;
  }
}

}  // namespace blink
