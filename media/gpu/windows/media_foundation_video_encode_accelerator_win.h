// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_GPU_WINDOWS_MEDIA_FOUNDATION_VIDEO_ENCODE_ACCELERATOR_WIN_H_
#define MEDIA_GPU_WINDOWS_MEDIA_FOUNDATION_VIDEO_ENCODE_ACCELERATOR_WIN_H_

#include <mfapi.h>
#include <mfidl.h>
#include <stdint.h>
#include <wrl/client.h>

#include <memory>
#include <optional>

#include "base/atomic_ref_count.h"
#include "base/containers/circular_deque.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/thread.h"
#include "base/win/shlwapi.h"
#include "base/win/windows_types.h"
#include "gpu/command_buffer/service/sequence_id.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/config/gpu_preferences.h"
#include "gpu/ipc/service/command_buffer_stub.h"
#include "media/base/bitrate.h"
#include "media/base/encoder_status.h"
#include "media/base/video_codecs.h"
#include "media/base/video_encoder.h"
#include "media/base/video_frame_converter.h"
#include "media/base/win/dxgi_device_manager.h"
#include "media/base/win/mf_helpers.h"
#include "media/gpu/command_buffer_helper.h"
#include "media/gpu/media_gpu_export.h"
#include "media/gpu/windows/d3d_com_defs.h"
#include "media/gpu/windows/mf_video_encoder_util.h"
#include "media/gpu/windows/mf_video_processor_accelerator.h"
#include "media/video/video_encode_accelerator.h"
#include "ui/gfx/color_space.h"

namespace gpu {
class Scheduler;
}  // namespace gpu

namespace media {

class VideoRateControlWrapper;
class TemporalScalabilityIdExtractor;
class VEAEncodingLatencyMetricsHelper;
class MFAsyncCallbackProxy;

// Media Foundation implementation of the VideoEncodeAccelerator interface for
// Windows.
// This class saves the task runner on which it is constructed and runs client
// callbacks using that same task runner.
// This class has DCHECKs to makes sure that methods are called in the
// correct task runners. It starts an internal encoder thread on which
// VideoEncodeAccelerator implementation tasks are posted.
class MEDIA_GPU_EXPORT MediaFoundationVideoEncodeAccelerator
    : public VideoEncodeAccelerator {
 public:
  friend class MFAsyncCallbackProxy;

  using GetCommandBufferStubCB =
      base::RepeatingCallback<gpu::CommandBufferStub*()>;
  explicit MediaFoundationVideoEncodeAccelerator(
      const gpu::GpuPreferences& gpu_preferences,
      const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
      CHROME_LUID luid,
      gpu::Scheduler* gpu_scheduler = nullptr);

  MediaFoundationVideoEncodeAccelerator(
      const MediaFoundationVideoEncodeAccelerator&) = delete;
  MediaFoundationVideoEncodeAccelerator& operator=(
      const MediaFoundationVideoEncodeAccelerator&) = delete;

  // VideoEncodeAccelerator implementation.
  using EncodeOptions = VideoEncoder::EncodeOptions;
  VideoEncodeAccelerator::SupportedProfiles GetSupportedProfiles() override;
  EncoderStatus Initialize(const Config& config,
                           Client* client,
                           std::unique_ptr<MediaLog> media_log) override;
  void Encode(scoped_refptr<VideoFrame> frame, bool force_keyframe) override;
  void Encode(scoped_refptr<VideoFrame> frame,
              const EncodeOptions& options) override;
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
  bool IsGpuFrameResizeSupported() override;
  void SetCommandBufferHelperCB(
      base::RepeatingCallback<scoped_refptr<CommandBufferHelper>()>
          get_command_buffer_helper_cb,
      scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner) override;

  struct GetCommandBufferHelperResult {
    GetCommandBufferHelperResult();
    GetCommandBufferHelperResult(const GetCommandBufferHelperResult& other);
    ~GetCommandBufferHelperResult();
    scoped_refptr<CommandBufferHelper> command_buffer_helper;
    ComD3D11Device shared_d3d_device;
  };

 protected:
  ~MediaFoundationVideoEncodeAccelerator() override;

  void InitializeForTesting(
      Client* client,
      std::unique_ptr<MediaLog> media_log,
      const gfx::Size& input_visible_size,
      scoped_refptr<DXGIDeviceManager> dxgi_device_manager);

  void SetDxgiResourceMappingRequiredForTesting(bool required) {
    dxgi_resource_mapping_required_ = required;
  }

  void SetEncoderForTesting(ComMFTransform encoder,
                            ComMFMediaEventGenerator event_generator,
                            ComMFMediaType input_media_type,
                            ComMFMediaType output_media_type,
                            DriverVendor vendor = DriverVendor::kOther,
                            int num_temporal_layers = 1,
                            VideoCodecProfile profile = H264PROFILE_BASELINE);

  bool ConfigureEncoderModesAndParametersForTesting(
      const Bitrate& bitrate,
      uint32_t framerate,
      VideoCodecProfile output_profile = H264PROFILE_BASELINE,
      bool is_constrained_h264 = false);

  void TriggerMediaEventForTesting(MediaEventType event_type,
                                   HRESULT status = S_OK);

  void set_gop_length_for_testing(uint32_t gop_length) {
    gop_length_ = gop_length;
  }

 private:
  // Holds output buffers coming from the client ready to be filled.
  struct BitstreamBufferRef;

  // A helper for parsing bitstream buffer after encoding.
  class BitstreamParserHelper;

  // Holds output buffers coming from the encoder.
  class EncodeOutput;

  // Pending encode input.
  struct PendingInput;

  // Metadata whose meaning should be carried over from input to output.
  struct OutOfBandMetadata {
    gfx::ColorSpace color_space;
    bool discard_output = false;
    bool dropped_frame = false;
    std::optional<int> qp;
    uint32_t frame_id;
    base::TimeDelta timestamp;
    base::TimeTicks frame_encode_start_time;
    bool keyframe_request = false;
    bool implicit_first_frame = false;
  };

  // Encoder state.
  enum State {
    kUninitialized,
    kAcquiringCommandBuffer,
    kInitializing,
    kInitializingWithCommandBuffer,
    kWaitingForCommandBuffer,
    kEncoding,
    // We wait to feed all pending frames from `pending_input_queue_`
    // before telling MF encoder to drain.
    kPreFlushing,
    // We issued a drain message to the MF encoder want wait for the drain
    // to complete.
    kFlushing,
    // We issued a drain message to the MF encoder before updating its input and
    // output color space media types.
    kDrainingForColorSpaceChange,
    // We wait to return all encoded outputs from `encoder_output_queue_`
    // before signaling that Flush() has finished.
    kPostFlushing,
    kError,
  };

  bool InitializeMFT(ID3D11Device* shared_device);

  void QueueInput(scoped_refptr<media::VideoFrame> frame,
                  const VideoEncoder::EncodeOptions& options,
                  bool discard_output);
  void EncodeInternal(scoped_refptr<VideoFrame> frame,
                      const EncodeOptions& options,
                      bool discard_output);

  // Activates the asynchronous encoder instance |encoder_| according to codec
  // merit.
  bool ActivateAsyncEncoder(
      std::vector<Microsoft::WRL::ComPtr<IMFActivate>>& activates,
      bool is_constrained_h264);

  // Initializes and allocates memory for input and output parameters.
  bool InitializeInputOutputParameters(VideoCodecProfile output_profile,
                                       bool is_constrained_h264);

  // Sets the SW implementation of the BRC, if the encoder supports it.
  void SetSWRateControl();

  // Initializes encoder parameters for real-time use.
  bool SetEncoderModes();

  // Returns true when encoding CBR via AMD's HMFT without SW BRC, where
  // excessive CBR bitrates must be clamped.
  bool ShouldClampAmdCbrBitrate() const;

  // Computes the effective bitrate to configure on the HMFT after scaling for
  // dynamic framerate changes and applying any AMD CBR limits.
  uint32_t GetAdjustedBitrate(uint32_t bitrate_bps,
                              uint32_t configured_framerate) const;

  // Helper function to notify the client of an error status. This also sets
  // the state to kError.
  void NotifyErrorStatus(EncoderStatus status);

  // Set the encoder state to |state|.
  void SetState(State state);

  void SendOutputBuffer(const BitstreamBufferMetadata& metadata,
                        base::span<uint8_t> output_buffer_span);

  void MaybeSendDroppedFrames();
  void DropFrame(base::TimeDelta timestamp);

  // Processes the input video frame for the encoder.
  HRESULT ProcessInput(const PendingInput& input, bool& is_drop_frame);

  // Feed as many frames from |pending_input_queue_| to ProcessInput()
  // as possible.
  void FeedInputs();

  // Feeds pending inputs and drains the encoder if pre-flushing and none
  // remain.
  void FeedInputsAndMaybeDrain();

  // Populates input sample buffer with contents of a video frame
  HRESULT PopulateInputSampleBuffer(PendingInput& input,
                                    scoped_refptr<VideoFrame> frame);
  HRESULT PopulateInputSampleBufferGpu(scoped_refptr<VideoFrame> frame,
                                       PendingInput& input);
  HRESULT CopyInputSampleBufferFromGpu(scoped_refptr<VideoFrame> frame,
                                       PendingInput& input);

  bool IsTemporalScalabilityCoding() const { return num_temporal_layers_ > 1; }

  // Checks for and copies encoded output.
  void ProcessOutput();

  // Asynchronous event handler
  void MediaEventHandler(MediaEventType event_type, HRESULT status);

  // Sends MFT_MESSAGE_COMMAND_DRAIN to the encoder to make it
  // process all inputs, produce all outputs and tell us when it's done.
  void DrainEncoder();

  // Stops streaming (flushing first on Intel/Qualcomm) and clears input and
  // output media types on `encoder_` so they can be reconfigured. Returns an
  // error message on failure, or std::nullopt on success.
  std::optional<std::string> StopStreamingAndClearMediaTypes();

  // Notifies `encoder_` to begin streaming and start a new stream after
  // reconfiguring media types. Returns an error message on failure, or
  // std::nullopt on success.
  std::optional<std::string> StartStreaming();

  // Reports a fatal error during a color space drain/update and fails any
  // pending client Flush() callback.
  void FailColorSpaceChange(std::string message);

  // Sends MFT_MESSAGE_COMMAND_DRAIN before updating the MFT's color space to
  // `color_space` once all in-flight frames have been emitted.
  void DrainForColorSpaceChange(const gfx::ColorSpace& color_space);

  // Updates `imf_output_media_type_` and `imf_input_media_type_` with
  // `color_space` and restarts streaming on `encoder_`. Must only be called
  // when no frames are in flight in `encoder_`.
  bool SetEncoderColorSpace(const gfx::ColorSpace& color_space);

  // Check if |size| is supported.
  bool IsFrameSizeAllowed(gfx::Size size);
  // Update frame size without re-initializing the encoder.
  bool UpdateFrameSize(const gfx::Size& size);

  // Initialize video processing (for scaling).
  HRESULT InitializeD3DVideoProcessing(ID3D11Texture2D* input_texture);
  // Scales visible subrect of `input_texture` to size of
  // `scaled_d3d11_texture_`. On success, the result is stored in
  // `scaled_d3d11_texture_`.
  HRESULT PerformD3DScaling(ID3D11Texture2D* input_texture,
                            const gfx::Rect& visible_rect);

  // Initializes the video copying operation by making sure
  // `copied_d3d11_texture_` exists and that its size matches `input_texture`.
  HRESULT InitializeD3DCopying(ID3D11Texture2D* input_texture);
  // Copies `input_texture` to `copied_d3d11_texture_`.
  HRESULT PerformD3DCopy(ID3D11Texture2D* input_texture,
                         const gfx::Rect& visible_rect);

  // Called when CommandBufferHelper is available;
  void OnCommandBufferHelperAvailable(
      const GetCommandBufferHelperResult& result);

  // Called when a shared image backed resource is available.
  // See `ResourceAvailableCB` in mf_helpers.h for parameter details.
  void OnSharedImageResourceAvailable(
      scoped_refptr<VideoFrame> frame,
      Microsoft::WRL::ComPtr<IMFSample> sample,
      std::optional<base::win::ScopedHandle> texture_handle,
      Microsoft::WRL::ComPtr<SharedImageReadLock> si_lock,
      std::optional<bool> has_been_copied,
      HRESULT hr);

  bool InitMFVideoProcessor();

  // Used to post tasks from the IMFMediaEvent::Invoke() method.
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  // Used to post tasks to the gpu thread for shared image access
  scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner_;

  std::unique_ptr<MediaLog> media_log_;

  // Helper for accessing shared textures
  scoped_refptr<CommandBufferHelper> command_buffer_helper_;
  const raw_ptr<gpu::Scheduler> gpu_scheduler_;
  gpu::SequenceId wait_sequence_id_;

  // Bitstream buffers ready to be used to return encoded output as a FIFO.
  base::circular_deque<std::unique_ptr<BitstreamBufferRef>>
      bitstream_buffer_queue_;

  // Input frame queue for encoding on next METransformNeedInput event.
  base::circular_deque<PendingInput> pending_input_queue_;

  // EncodeOutput needs to be copied into a BitstreamBufferRef as a FIFO.
  base::circular_deque<std::unique_ptr<EncodeOutput>> encoder_output_queue_;

  // True if the last ProcessInput() returns MF_E_NOTACCEPTING.
  bool has_not_accepted_sample_ = false;

  // Counter of inputs which is used to assign temporal layer indexes
  // according to the corresponding layer pattern. Reset for every key frame.
  uint32_t input_since_keyframe_count_ = 0;

  // Each time we get a non-keyframe with temporal layer index equals to 0,
  // zero_layer_counter_ increases.
  uint32_t zero_layer_counter_ = 0;

  // Encoder state. Encode tasks will only run in kEncoding state.
  State state_ = kUninitialized;

  // True if keyframe was requested for the last frame.
  bool last_frame_was_keyframe_request_ = false;

  // This helper is used for parsing bitstream and assign SVC metadata.
  std::unique_ptr<TemporalScalabilityIdExtractor> svc_parser_;

  VideoPixelFormat input_format_;
  gfx::Size input_visible_size_;
  size_t bitstream_buffer_size_ = 0u;
  uint32_t frame_rate_ = 30;
  // For recording configured frame rate as we don't dynamically change it.
  // The default value here will be overridden during initialization.
  uint32_t configured_frame_rate_ = 30;
  // Bitrate allocation in bps.
  VideoBitrateAllocation bitrate_allocation_{Bitrate::Mode::kConstant};
  bool low_latency_mode_ = false;
  int num_temporal_layers_ = 1;

  // Codec type and profile used for encoding.
  VideoCodec codec_ = VideoCodec::kUnknown;
  VideoCodecProfile profile_ = VideoCodecProfile::VIDEO_CODEC_PROFILE_UNKNOWN;

  // Type of content being encoded.
  Config::ContentType content_type_ = Config::ContentType::kCamera;

  // Frame drop threshold percentage. When > 0, the SW BRC is allowed to drop
  // frames and has_trusted_rate_controller is set to true.
  uint8_t drop_frame_thresh_percentage_ = 0;

  // Vendor of the active video encoder.
  DriverVendor vendor_ = DriverVendor::kOther;
  std::string hardware_encoder_name_;

  // Group of picture length for encoded output stream, indicates the
  // distance between two key frames.
  uint32_t gop_length_ = 0u;

  // Video encoder info that includes accelerator name, QP validity, etc.
  VideoEncoderInfo encoder_info_;

  ComMFActivate activate_;
  ComMFTransform encoder_;
  ComCodecAPI codec_api_;
  ComMFMediaEventGenerator event_generator_;
  Microsoft::WRL::ComPtr<IMFAsyncCallback> proxy_callback_;

  DWORD input_stream_id_ = 0u;
  DWORD output_stream_id_ = 0u;

  ComMFMediaType imf_input_media_type_;
  ComMFMediaType imf_output_media_type_;

  // MF video processor used for color format conversion; only
  // created if needed.
  std::unique_ptr<MediaFoundationVideoProcessorAccelerator> mf_video_processor_;

  std::unique_ptr<VEAEncodingLatencyMetricsHelper> metrics_helper_;

  // Variables used by video processing for scaling.
  ComD3D11VideoProcessor video_processor_;
  ComD3D11VideoProcessorEnumerator video_processor_enumerator_;
  ComD3D11VideoDevice1 video_device_;
  ComD3D11VideoContext1 video_context_;
  D3D11_VIDEO_PROCESSOR_CONTENT_DESC vp_desc_ = {};
  ComD3D11Texture2D scaled_d3d11_texture_;
  D3D11_TEXTURE2D_DESC scaled_d3d11_texture_desc_ = {};
  ComD3D11VideoProcessorOutputView vp_output_view_;
  // Destination texture used by the copy operation.
  ComD3D11Texture2D copied_d3d11_texture_;

  // To expose client callbacks from VideoEncodeAccelerator.
  raw_ptr<Client> client_ = nullptr;
  SEQUENCE_CHECKER(sequence_checker_);

  // DXGI device manager for handling hardware input textures
  scoped_refptr<DXGIDeviceManager> dxgi_device_manager_;
  // Mapping of dxgi resource needed when HMFT rejects setting D3D11 manager.
  bool dxgi_resource_mapping_required_ = false;
  // Staging texture for copying from GPU memory if HMFT does not operate in
  // D3D11 mode.
  ComD3D11Texture2D staging_texture_;

  // Preferred adapter for DXGIDeviceManager.
  const CHROME_LUID luid_;

  // Used for frame format conversion.
  VideoFrameConverter frame_converter_;

  FlushCallback flush_callback_;

  // Bitrate controller for CBR encoding.
  std::unique_ptr<VideoRateControlWrapper> rate_ctrl_;

  // Queue of metadata whose meaning should be carried over from input to
  // output. Every input pushes back a new entry, and outputs consumes entries
  // from the front. Dropped frames are also included in the queue.
  base::circular_deque<OutOfBandMetadata> sample_metadata_queue_;
  gpu::GpuPreferences gpu_preferences_;
  gpu::GpuDriverBugWorkarounds workarounds_;

  // This counter starts from 0, used for managing the METransformNeedInput
  // events sent by MFT encoder.
  uint32_t encoder_needs_input_counter_ = 0;

  struct MediaTypeColorValues {
    static MediaTypeColorValues FromColorSpace(
        const gfx::ColorSpace& color_space);

    MFVideoPrimaries primaries = MFVideoPrimaries_Unknown;
    MFVideoTransferFunction transfer = MFVideoTransFunc_Unknown;
    MFVideoTransferMatrix matrix = MFVideoTransferMatrix_Unknown;
    MFNominalRange range = MFNominalRange_Unknown;

    bool operator==(const MediaTypeColorValues&) const = default;
  };

  // Last Media Foundation color space values attempted on the MFT's input and
  // output media types (including rejected values, to avoid retrying on
  // consecutive frames with the same mapping).
  std::optional<MediaTypeColorValues> encoder_color_values_;

  // Color space waiting to be applied once the MFT finishes draining.
  std::optional<gfx::ColorSpace> pending_color_space_;

  // True once at least one input frame has been submitted to `encoder_` since
  // the last stream start or drain.
  bool has_encoded_frames_ = false;

  // True immediately after SetEncoderColorSpace() restarts the MFT so
  // FeedInputs() skips stale `discard_output` padding frames queued before the
  // restart and forces a keyframe on the first real frame.
  bool force_keyframe_after_color_space_restart_ = false;

  // True until the first non-dropped frame is accepted by `encoder_` after
  // initialization or resize. Used strictly for read-only telemetry to exclude
  // implicit initial keyframes.
  bool expect_implicit_keyframe_ = true;

  // Per-session telemetry for Intel VP9 unsolicited keyframes (outputs with
  // MFSampleExtension_CleanPoint set when no keyframe was expected).
  bool has_intel_vp9_non_keyframe_output_ = false;
  int intel_vp9_unsolicited_keyframe_count_ = 0;

  // Max supported framerate and resolution combinations.
  std::vector<FramerateAndResolution> max_framerate_and_resolutions_;

  // Min supported resolution.
  gfx::Size min_resolution_;

  bool encoder_produces_svc_spec_compliant_bitstream_ = false;

  // Declared last to ensure that all weak pointers are invalidated before
  // other destructors run.
  base::WeakPtr<MediaFoundationVideoEncodeAccelerator> weak_ptr_;
  base::WeakPtrFactory<MediaFoundationVideoEncodeAccelerator> weak_factory_{
      this};
};

}  // namespace media

#endif  // MEDIA_GPU_WINDOWS_MEDIA_FOUNDATION_VIDEO_ENCODE_ACCELERATOR_WIN_H_
