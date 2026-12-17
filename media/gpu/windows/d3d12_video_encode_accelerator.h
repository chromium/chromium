// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_GPU_WINDOWS_D3D12_VIDEO_ENCODE_ACCELERATOR_H_
#define MEDIA_GPU_WINDOWS_D3D12_VIDEO_ENCODE_ACCELERATOR_H_

#include "third_party/microsoft_dxheaders/src/include/directx/d3d12.h"
#include "third_party/microsoft_dxheaders/src/include/directx/d3d12video.h"
// Windows SDK headers should be included after DirectX headers.

#include <wrl.h>

#include <atomic>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/containers/lru_cache.h"
#include "base/containers/queue.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "gpu/command_buffer/service/sequence_id.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/ipc/service/command_buffer_stub.h"
#include "media/base/bitstream_buffer.h"
#include "media/base/encoder_status.h"
#include "media/base/media_log.h"
#include "media/base/video_frame.h"
#include "media/base/video_frame_converter.h"
#include "media/base/win/mf_helpers.h"
#include "media/gpu/media_gpu_export.h"
#include "media/gpu/windows/d3d12_copy_command_list_wrapper.h"
#include "media/gpu/windows/d3d12_video_encode_delegate.h"
#include "media/gpu/windows/packed_yuv_utils.h"
#include "media/video/video_encode_accelerator.h"

namespace gpu {
class Scheduler;
}  // namespace gpu

namespace media {

class CommandBufferHelper;
class ScopedD3D12PersistentResourceMap;
class VEAEncodingLatencyMetricsHelper;

// The upload buffer layout for the bi-planar path, computed in bytes: the
// rows of each plane are placed at pitches aligned to the placed-footprint
// requirement of CopyTextureRegion(), and the same pitches are used as the
// wrapped frame strides and the copy's row pitches.
struct BiPlanarUploadLayout {
  size_t y_pitch;
  size_t uv_pitch;
  size_t uv_offset;
  size_t buffer_size;
};

// Computes |BiPlanarUploadLayout| for |format| (NV12 or P010LE) at |size|.
// Row counts and row bytes come from VideoFrame::Rows() and
// VideoFrame::RowBytes(), which return bytes, so 10-bit formats are sized
// correctly.
MEDIA_GPU_EXPORT BiPlanarUploadLayout
GetBiPlanarUploadLayout(VideoPixelFormat format, const gfx::Size& size);

typedef base::OnceCallback<void(
    scoped_refptr<VideoFrame> frame,
    base::win::ScopedHandle shared_handle,
    Microsoft::WRL::ComPtr<SharedImageReadLock> scoped_read_access,
    uint64_t source_texture_fence_value,
    HRESULT hr)>
    FrameAvailableCB;

class MEDIA_GPU_EXPORT D3D12VideoEncodeAccelerator
    : public VideoEncodeAccelerator {
 public:
  class VideoEncodeDelegateFactoryInterface {
   public:
    virtual ~VideoEncodeDelegateFactoryInterface() = default;
    virtual std::unique_ptr<D3D12VideoEncodeDelegate> CreateVideoEncodeDelegate(
        ID3D12VideoDevice3* video_device,
        VideoCodecProfile profile) = 0;
    virtual SupportedProfiles GetSupportedProfiles(
        ID3D12VideoDevice3* video_device,
        const std::vector<D3D12_VIDEO_ENCODER_CODEC>& codecs) = 0;
  };

  using GetCommandBufferStubCB =
      base::RepeatingCallback<gpu::CommandBufferStub*()>;
  explicit D3D12VideoEncodeAccelerator(
      Microsoft::WRL::ComPtr<ID3D12Device> device,
      const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
      gpu::Scheduler* gpu_scheduler = nullptr);
  ~D3D12VideoEncodeAccelerator() override;

  void SetEncoderFactoryForTesting(
      std::unique_ptr<VideoEncodeDelegateFactoryInterface> encoder_factory);

  SupportedProfiles GetSupportedProfiles() override;
  EncoderStatus Initialize(const Config& config,
                           Client* client,
                           std::unique_ptr<MediaLog> media_log) override;
  void Encode(scoped_refptr<VideoFrame> frame, bool force_keyframe) override;
  void Encode(scoped_refptr<VideoFrame> frame,
              const VideoEncoder::EncodeOptions& options) override;
  void UseOutputBitstreamBuffer(BitstreamBuffer buffer) override;
  void RequestEncodingParametersChange(
      const Bitrate& bitrate,
      uint32_t framerate,
      const std::optional<gfx::Size>& size) override;
  void RequestEncodingParametersChange(
      const VideoBitrateAllocation& bitrate_allocation,
      uint32_t framerate,
      const std::optional<gfx::Size>& size) override;
  void Destroy() override;
  void Flush(FlushCallback flush_callback) override;
  bool IsFlushSupported() override;
  void SetCommandBufferHelperCB(
      base::RepeatingCallback<scoped_refptr<CommandBufferHelper>()>
          command_buffer_helper_cb,
      scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner) override;

  struct GetCommandBufferHelperResult {
    GetCommandBufferHelperResult();
    GetCommandBufferHelperResult(GetCommandBufferHelperResult&& other);
    GetCommandBufferHelperResult& operator=(
        GetCommandBufferHelperResult&& other);
    ~GetCommandBufferHelperResult();
    scoped_refptr<CommandBufferHelper> command_buffer_helper;
    std::unique_ptr<D3D11To12Fence> source_texture_fence;
  };

  base::SingleThreadTaskRunner* GetEncoderTaskRunnerForTesting() const;
  size_t GetInputFramesQueueSizeForTesting() const;
  size_t GetBitstreamBuffersSizeForTesting() const;
  size_t GetSharedHandleCacheSizeForTesting() const;

 private:
  struct InputFrameRef;

  void InitializeTask(const Config& config, const SupportedProfiles& profile);

  void UseOutputBitstreamBufferTask(BitstreamBuffer buffer);

  void RequestEncodingParametersChangeTask(
      const VideoBitrateAllocation& bitrate_allocation,
      uint32_t framerate,
      const std::optional<gfx::Size>& size);

  D3D12PictureBuffer CreateResourceForDXGIHandleBackedVideoFrame(
      const VideoFrame& frame);

  // Returns the input texture filled from a shared memory frame, whose resource
  // is null on failure, and the color space of its content, which differs from
  // the frame's when an RGB frame is converted to YUV.
  std::pair<D3D12PictureBuffer, gfx::ColorSpace>
  CreateResourceForSharedMemoryVideoFrame(const VideoFrame& frame);

  // Create |input_texture_|/|upload_buffer_| unless the cached one can already
  // hold the frame. Return false if allocation failed.
  bool EnsureInputTexture(DXGI_FORMAT format);
  bool EnsureUploadBuffer(uint64_t size);

  // Fill |input_texture_| from |frame| and queue the upload on
  // |copy_command_queue_|, without executing it. |dxgi_format| is the encoder
  // input format; the bi-planar overload takes the VideoPixelFormat it
  // corresponds to, the packed one the format the frame is converted to before
  // being interleaved. Return the color space of the uploaded content, or
  // nullopt if an error was encountered.
  std::optional<gfx::ColorSpace> UploadBiPlanarVideoFrame(
      const VideoFrame& frame,
      DXGI_FORMAT dxgi_format,
      VideoPixelFormat pixel_format);
  std::optional<gfx::ColorSpace> UploadPackedVideoFrame(
      const VideoFrame& frame,
      DXGI_FORMAT dxgi_format,
      VideoPixelFormat source_format);

  void EncodeTask(scoped_refptr<VideoFrame> frame,
                  const VideoEncoder::EncodeOptions& options);

  // Returns false if an error was encountered.
  bool DoEncodeTask(InputFrameRef& input_frame,
                    const BitstreamBuffer& bitstream_buffer);

  void TryEncodeFrames();

  void ResolveSharedImageFrame(scoped_refptr<VideoFrame> frame);

  void ResolveQueuedSharedImages();

  void DestroyTask();

  void FlushTask();

  void NotifyFlushDone(bool succeed);

  void NotifyError(EncoderStatus status);

  void NotifyErrorOnChildSequence(EncoderStatus status);

  // Invoked when the CommandBufferHelper is available.
  void OnCommandBufferHelperAvailable(GetCommandBufferHelperResult result);

  // Invoked when a shared image backed VideoFrame is resolved.
  void OnSharedImageResolved(
      scoped_refptr<VideoFrame> frame,
      base::win::ScopedHandle shared_handle,
      Microsoft::WRL::ComPtr<SharedImageReadLock> scoped_read_access,
      uint64_t source_texture_fence_value,
      HRESULT hr);

  std::vector<D3D12_VIDEO_ENCODER_CODEC> codecs_;

  Microsoft::WRL::ComPtr<ID3D12Device> device_;
  Microsoft::WRL::ComPtr<ID3D12VideoDevice3> video_device_;

  // Task runner for interacting with the client, and its checker.
  const scoped_refptr<base::SequencedTaskRunner> child_task_runner_;
  SEQUENCE_CHECKER(child_sequence_checker_);

  // Encoder sequence and its checker. All tasks are executed on it.
  const scoped_refptr<base::SingleThreadTaskRunner> encoder_task_runner_;
  SEQUENCE_CHECKER(encoder_sequence_checker_);

  // Used to post tasks to the gpu thread for shared image access
  scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner_;

  // Helper for accessing shared textures.
  scoped_refptr<CommandBufferHelper> command_buffer_helper_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);
  const raw_ptr<gpu::Scheduler> gpu_scheduler_;
  gpu::SequenceId wait_sequence_id_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  VideoEncoderInfo encoder_info_;

  std::unique_ptr<VEAEncodingLatencyMetricsHelper> metrics_helper_;
  bool encoded_at_least_one_frame_ = false;

  Config config_;
  size_t bitstream_buffer_size_ = 0;

  // To expose client callbacks from VideoEncodeAccelerator.
  // NOTE: all calls to these objects *MUST* be executed on
  // child_task_runner_.
  std::unique_ptr<base::WeakPtrFactory<Client>> client_ptr_factory_;
  base::WeakPtr<Client> client_;
  std::unique_ptr<MediaLog> media_log_;

  // Whether an encoding error has occurred.
  std::atomic<bool> error_occurred_ = false;

  // True if Destroy() has been called.
  bool destroy_requested_ GUARDED_BY_CONTEXT(child_sequence_checker_) = false;

  // True if a flush request is pending.
  bool flush_requested_ GUARDED_BY_CONTEXT(encoder_sequence_checker_) = false;

  // The accelerator has acquired the command buffer helper that
  // would be used for accessing incoming shared images.
  bool acquired_command_buffer_ GUARDED_BY_CONTEXT(encoder_sequence_checker_) =
      false;

  std::unique_ptr<D3D12CopyCommandQueueWrapper> copy_command_queue_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  std::unique_ptr<VideoEncodeDelegateFactoryInterface> encoder_factory_;
  bool encoder_factory_overridden_for_testing_ = false;
  std::unique_ptr<D3D12VideoEncodeDelegate> encoder_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  size_t num_frames_in_flight_ = 0;

  // Used for frame format conversion.
  VideoFrameConverter frame_converter_;

  // Helper that holds a shared D3D11/D3D12 fence used for D3D11 -> D3D12
  // interop synchronization.
  std::unique_ptr<D3D11To12Fence> source_texture_fence_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  // Invoked once flush is completed.
  FlushCallback flush_callback_;

  base::circular_deque<InputFrameRef> input_frames_queue_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  base::queue<BitstreamBuffer> bitstream_buffers_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  // Persistent D3D12 resources for if the input frame needs to be copied from
  // shared memory.
  Microsoft::WRL::ComPtr<ID3D12Resource> upload_buffer_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);
  // Keeps |upload_buffer_| mapped until it is replaced or destroyed, when the
  // d3d12_persistent_upload_buffer_map workaround is enabled. Otherwise the
  // upload functions map it per frame.
  std::unique_ptr<ScopedD3D12PersistentResourceMap> upload_buffer_map_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);
  const bool use_persistent_upload_buffer_map_;
  Microsoft::WRL::ComPtr<ID3D12Resource> input_texture_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  // Staging frame the input is converted into before being interleaved into a
  // packed encoder input format. Unused for bi-planar input formats, which are
  // converted straight into |upload_buffer_|.
  scoped_refptr<VideoFrame> packing_source_frame_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  // Packs |packing_source_frame_| into the packed encoder input formats. Owns
  // the scratch space the interleaves need, so packing does not allocate per
  // frame.
  DXGIFramePacker packed_dxgi_packer_
      GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  // Cache for shared handle to D3D12Resource mapping when caching is enabled.
  // LRU cache that maps DXGIHandleToken to the corresponding ID3D12Resource.
  base::LRUCache<gfx::DXGIHandleToken, Microsoft::WRL::ComPtr<ID3D12Resource>>
      shared_handle_cache_ GUARDED_BY_CONTEXT(encoder_sequence_checker_);

  // WeakPtr of this, bound to |child_task_runner_|.
  base::WeakPtr<D3D12VideoEncodeAccelerator> child_weak_this_;
  // WeakPtr of this, bound to |encoder_task_runner_|.
  base::WeakPtr<D3D12VideoEncodeAccelerator> encoder_weak_this_;
  base::WeakPtrFactory<D3D12VideoEncodeAccelerator> child_weak_this_factory_{
      this};
  base::WeakPtrFactory<D3D12VideoEncodeAccelerator> encoder_weak_this_factory_{
      this};
};

}  // namespace media

#endif  // MEDIA_GPU_WINDOWS_D3D12_VIDEO_ENCODE_ACCELERATOR_H_
