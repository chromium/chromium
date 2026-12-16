// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_WIN_MF_HELPERS_H_
#define MEDIA_BASE_WIN_MF_HELPERS_H_

#include <mfapi.h>
#include <mfidl.h>
#include <stdint.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "gpu/command_buffer/service/sequence_id.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/channel_layout.h"
#include "media/base/decoder_buffer.h"
#include "media/base/media_export.h"
#include "media/base/subsample_entry.h"
#include "media/base/video_codecs.h"
#include "media/base/video_color_space.h"
#include "media/base/video_frame.h"
#include "media/base/video_types.h"
#include "media/base/win/dxgi_device_manager.h"
#include "media/media_buildflags.h"

struct ID3D11DeviceChild;
struct ID3D11Device;
class IMFMediaType;

namespace gpu {
class MemoryTypeTracker;
class Scheduler;
class SharedContextState;
}  // namespace gpu

namespace media {

// Helper function to print HRESULT to std::string.
inline std::string PrintHr(logging::SystemErrorCode error_code) {
  return logging::SystemErrorCodeToString(error_code);
}

// Helper macro for DVLOG with function name and this pointer.
#define DVLOG_FUNC(level) DVLOG(level) << __func__ << ": (" << this << ") "

// Macros that contain return statements can make code harder to read. Only use
// these when necessary, e.g. in places where we deal with a lot of Windows API
// calls, for each of which we have to check the returned HRESULT.
// See discussion thread at:
// https://groups.google.com/a/chromium.org/d/msg/cxx/zw5Xmcs--S4/r7Fwb-TsCAAJ

#define RETURN_IF_FAILED(expr)                                         \
  do {                                                                 \
    HRESULT hresult = (expr);                                          \
    if (FAILED(hresult)) {                                             \
      LOG(ERROR) << __func__ << ": failed with \"" << PrintHr(hresult) \
                 << "\"";                                              \
      return hresult;                                                  \
    }                                                                  \
  } while (0)

#define RETURN_ON_FAILURE(success, log, ret) \
  do {                                       \
    if (!(success)) {                        \
      LOG(ERROR) << log;                     \
      return ret;                            \
    }                                        \
  } while (0)

#define RETURN_ON_HR_FAILURE(expr, log, ret)         \
  do {                                               \
    HRESULT hresult = (expr);                        \
    if (FAILED(hresult)) {                           \
      LOG(ERROR) << log << ", " << PrintHr(hresult); \
      return ret;                                    \
    }                                                \
  } while (0)

// Creates a Media Foundation sample with one buffer of length |buffer_length|
// on a |align|-byte boundary. Alignment must be a perfect power of 2 or 0.
MEDIA_EXPORT Microsoft::WRL::ComPtr<IMFSample> CreateEmptySampleWithBuffer(
    uint32_t buffer_length,
    int align);

// Provides scoped access to the underlying buffer in an IMFMediaBuffer
// instance.
class MEDIA_EXPORT MediaBufferScopedPointer {
 public:
  explicit MediaBufferScopedPointer(IMFMediaBuffer* media_buffer);

  MediaBufferScopedPointer(const MediaBufferScopedPointer&) = delete;
  MediaBufferScopedPointer& operator=(const MediaBufferScopedPointer&) = delete;

  ~MediaBufferScopedPointer();

  base::span<uint8_t> as_span() { return data_; }

 private:
  Microsoft::WRL::ComPtr<IMFMediaBuffer> media_buffer_;
  base::raw_span<uint8_t> data_;
};

// Copies null-terminated `in_string` to `out_string`
// that is allocated with CoTaskMemAlloc().
MEDIA_EXPORT HRESULT CopyCoTaskMemWideString(LPCWSTR in_string,
                                             LPWSTR* out_string);

// Set the debug name of a D3D11 resource for use with ETW debugging tools.
// D3D11 retains the string passed to this function.
MEDIA_EXPORT HRESULT SetDebugName(ID3D11DeviceChild* d3d11_device_child,
                                  const char* debug_string);
MEDIA_EXPORT HRESULT SetDebugName(ID3D11Device* d3d11_device,
                                  const char* debug_string);

// Represents audio channel configuration constants as understood by Windows.
// E.g. KSAUDIO_SPEAKER_MONO.  For a list of possible values see:
// http://msdn.microsoft.com/en-us/library/windows/hardware/ff537083(v=vs.85).aspx
using ChannelConfig = uint32_t;

// Converts Microsoft's channel configuration to ChannelLayout.
// This mapping is not perfect but the best we can do given the current
// ChannelLayout enumerator and the Windows-specific speaker configurations
// defined in ksmedia.h.
MEDIA_EXPORT ChannelLayout ChannelConfigToChannelLayout(ChannelConfig config);

// Converts a GUID (little endian) to a bytes array (big endian).
MEDIA_EXPORT std::vector<uint8_t> ByteArrayFromGUID(REFGUID guid);

// Returns a GUID from a binary serialization of a GUID string in network byte
// order format.
MEDIA_EXPORT GUID GetGUIDFromString(const std::string& guid_string);

// Returns a binary serialization of a GUID string in network byte order format.
MEDIA_EXPORT std::string GetStringFromGUID(REFGUID guid);

// Given an AudioDecoderConfig, get its corresponding IMFMediaType format.
// Note:
// IMFMediaType is derived from IMFAttributes and hence all the of information
// in a media type is store as attributes.
// https://docs.microsoft.com/en-us/windows/win32/medfound/media-type-attributes
// has a list of media type attributes.
MEDIA_EXPORT HRESULT
GetDefaultAudioType(const AudioDecoderConfig decoder_config,
                    IMFMediaType** media_type_out);

#if BUILDFLAG(USE_PROPRIETARY_CODECS)
// Given an AudioDecoderConfig which represents AAC audio, get its
// corresponding IMFMediaType format (by calling GetDefaultAudioType)
// and copy the extra_data from the decoder_config into the
// returned IMFMediaType.
MEDIA_EXPORT HRESULT GetAacAudioType(const AudioDecoderConfig& decoder_config,
                                     IMFMediaType** media_type_out);
#endif  // BUILDFLAG(USE_PROPRIETARY_CODECS)

#if BUILDFLAG(ENABLE_PLATFORM_AC4_AUDIO)
// Given an AudioDecoderConfig which represents AC4 audio, get its
// corresponding IMFMediaType format (by calling GetDefaultAudioType)
// and populate the AC4 extra_data in the decoder_config into the
// returned IMFMediaType.
MEDIA_EXPORT HRESULT GetAC4AudioType(const AudioDecoderConfig& decoder_config,
                                     IMFMediaType** media_type_out);
#endif  // BUILDFLAG(ENABLE_PLATFORM_AC4_AUDIO)

// A wrapper of SubsampleEntry for MediaFoundation. The data blob associated
// with MFSampleExtension_Encryption_SubSample_Mapping attribute should contain
// an array of byte ranges as DWORDs where every two DWORDs make a set.
// SubsampleEntry has a set of uint32_t that needs to be converted to DWORDs.
struct MediaFoundationSubsampleEntry {
  explicit MediaFoundationSubsampleEntry(SubsampleEntry entry)
      : clear_bytes(entry.clear_bytes), cipher_bytes(entry.cypher_bytes) {}
  MediaFoundationSubsampleEntry() = default;
  DWORD clear_bytes = 0;
  DWORD cipher_bytes = 0;
};

// Converts between MFTIME and TimeDelta. MFTIME defines units of 100
// nanoseconds. See
// https://learn.microsoft.com/en-us/windows/win32/medfound/mftime
MEDIA_EXPORT MFTIME TimeDeltaToMfTime(base::TimeDelta time);
MEDIA_EXPORT base::TimeDelta MfTimeToTimeDelta(MFTIME mf_time);

// Converts `codec` into a MediaFoundation subtype. `profile` must be provided
// when converting VideoCodec::kDolbyVision.
MEDIA_EXPORT GUID
VideoCodecToMFSubtype(VideoCodec codec,
                      VideoCodecProfile profile = VIDEO_CODEC_PROFILE_UNKNOWN);

// Converts `video_pixel_format` into a MediaFoundation subtype.
MEDIA_EXPORT GUID
VideoPixelFormatToMFSubtype(VideoPixelFormat video_pixel_format);

// Converts `primaries` into an MFVideoPrimaries value
MEDIA_EXPORT MFVideoPrimaries
VideoPrimariesToMFVideoPrimaries(gfx::ColorSpace::PrimaryID primaries);

// Callback to transform a Media Foundation sample when converting from the
// DecoderBuffer if needed.
using TransformSampleCB =
    base::OnceCallback<HRESULT(Microsoft::WRL::ComPtr<IMFSample>& sample)>;

// Converts the DecoderBuffer back to a Media Foundation sample.
// `TransformSampleCB` is to allow derived classes to transform the Media
// Foundation sample if needed.
MEDIA_EXPORT HRESULT
GenerateSampleFromDecoderBuffer(const scoped_refptr<DecoderBuffer>& buffer,
                                IMFSample** sample_out,
                                GUID* last_key_id,
                                TransformSampleCB transform_sample_cb);

// Creates a DecryptConfig from a Media Foundation sample.
MEDIA_EXPORT HRESULT
CreateDecryptConfigFromSample(IMFSample* mf_sample,
                              const GUID& key_id,
                              std::unique_ptr<DecryptConfig>* decrypt_config);

// Create a MF sample on provided d3d11 texture.
MEDIA_EXPORT Microsoft::WRL::ComPtr<IMFSample> CreateSampleFromTexture(
    Microsoft::WRL::ComPtr<ID3D11Device> device,
    scoped_refptr<VideoFrame> frame,
    Microsoft::WRL::ComPtr<ID3D11Texture2D> input_texture,
    bool need_perform_copy);

// Converts `frame` into an IMFSample, using an underlying D3D texture
// or copying the frame contents as necessary.
MEDIA_EXPORT HRESULT GenerateSampleFromVideoFrame(
    const media::VideoFrame* frame,
    DXGIDeviceManager* dxgi_device_manager,
    DWORD buffer_alignment,
    IMFSample** sample_out);

class CommandBufferHelper;

// Manages the lifetime of a VideoImageRepresentation and its ScopedReadAccess.
// Since these objects are not thread-safe and must be destroyed on the GPU
// main thread, this COM class encapsulates them and uses
// base::OnTaskRunnerDeleter to ensure they are safely destroyed on the
// original task runner, even if the SharedImageReadLock is passed to and
// destroyed by a background OS thread (e.g., inside an IMFSample).
// It also guarantees destruction order (ScopedReadAccess before
// VideoImageRepresentation).
class MEDIA_EXPORT SharedImageReadLock
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IUnknown> {
 public:
  // Custom GUID used to attach the SharedImageReadLock to an IMFSample.
  // This is a randomly generated GUID and has no special meaning.
  static constexpr GUID kSampleExtensionGUID = {
      0xb30e9cc8,
      0xd05a,
      0x482a,
      {0xba, 0x28, 0x0e, 0x21, 0xc0, 0xe3, 0x95, 0xa9}};

  SharedImageReadLock(
      std::unique_ptr<gpu::VideoImageRepresentation> representation,
      std::unique_ptr<gpu::VideoImageRepresentation::ScopedReadAccess>
          scoped_read_access,
      scoped_refptr<VideoFrame> frame,
      scoped_refptr<gpu::SharedContextState> context_state,
      std::unique_ptr<gpu::MemoryTypeTracker> tracker);

  gpu::VideoImageRepresentation::ScopedReadAccess* access() const {
    return scoped_read_access_.get();
  }

 private:
  ~SharedImageReadLock() override;

  std::unique_ptr<gpu::VideoImageRepresentation> representation_;
  std::unique_ptr<gpu::VideoImageRepresentation::ScopedReadAccess>
      scoped_read_access_;
  scoped_refptr<VideoFrame> frame_;
  scoped_refptr<gpu::SharedContextState> context_state_;
  std::unique_ptr<gpu::MemoryTypeTracker> tracker_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
};

// Parameters:
//   frame: The original video frame.
//   sample: The generated IMFSample, or nullptr if a shared handle is needed.
//   texture_handle: Optional shared texture handle for cross-device scenarios.
//                   When the texture producer and consumer are on different
//                   devices, a shared texture handle is created to enable
//                   texture sharing across devices. If both are on the same
//                   device, this will be std::nullopt and the IMFSample is
//                   used directly instead.
//   texture_has_been_copied: Optional boolean indicating whether the texture
//                            has already been copied and the texture can be fed
//                            to the encoder directly.
//   hr: Indicating success or failure of the resource generation.
using ResourceAvailableCB = base::OnceCallback<void(
    scoped_refptr<VideoFrame> frame,
    Microsoft::WRL::ComPtr<IMFSample> sample,
    std::optional<base::win::ScopedHandle> texture_handle,
    Microsoft::WRL::ComPtr<SharedImageReadLock> scoped_read_access,
    std::optional<bool> texture_has_been_copied,
    HRESULT hr)>;

// Generates a resource (IMFSample or shared texture handle) from a shared
// image backed video frame. Schedules the GPU work on `gpu_scheduler` using
// `wait_sequence_id` once the frame's acquire SyncTokens are released.
//
// Parameters:
//   frame: The original video frame.
//   encoder_device: The D3D11 device used by the encoder. When it matches the
//                   SharedImage's D3D11 device, generates an IMFSample
//                   directly; otherwise creates a shared handle for
//                   cross-device sharing.
//   command_buffer_helper: Helper for accessing shared images.
//   gpu_scheduler: Scheduler used to wait on the frame's SyncTokens.
//   wait_sequence_id: Sequence on `gpu_scheduler` (bound to the GPU main
//                     thread) on which to schedule resource generation.
//   sample_available_cb: Callback invoked when the resource is ready. See
//                        ResourceAvailableCB for detailed reference.
MEDIA_EXPORT void GenerateResourceFromSharedImageVideoFrame(
    scoped_refptr<VideoFrame> frame,
    Microsoft::WRL::ComPtr<ID3D11Device> encoder_device,
    scoped_refptr<CommandBufferHelper> command_buffer_helper,
    gpu::Scheduler* gpu_scheduler,
    gpu::SequenceId wait_sequence_id,
    ResourceAvailableCB sample_available_cb);

}  // namespace media

#endif  // MEDIA_BASE_WIN_MF_HELPERS_H_
