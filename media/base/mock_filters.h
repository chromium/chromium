// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_MOCK_FILTERS_H_
#define MEDIA_BASE_MOCK_FILTERS_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "media/base/audio_decoder.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/audio_encoder.h"
#include "media/base/audio_parameters.h"
#include "media/base/audio_renderer.h"
#include "media/base/callback_registry.h"
#include "media/base/cdm_config.h"
#include "media/base/cdm_context.h"
#include "media/base/cdm_factory.h"
#include "media/base/cdm_key_information.h"
#include "media/base/cdm_promise.h"
#include "media/base/content_decryption_module.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decryptor.h"
#include "media/base/demuxer.h"
#include "media/base/media_client.h"
#include "media/base/media_track.h"
#include "media/base/pipeline.h"
#include "media/base/pipeline_status.h"
#include "media/base/renderer.h"
#include "media/base/renderer_client.h"
#include "media/base/renderer_factory.h"
#include "media/base/stream_parser.h"
#include "media/base/time_source.h"
#include "media/base/video_decoder.h"
#include "media/base/video_decoder_config.h"
#include "media/base/video_encoder.h"
#include "media/base/video_encoder_metrics_provider.h"
#include "media/base/video_frame.h"
#include "media/base/video_renderer.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace media {

class MockPipelineClient : public Pipeline::Client {
 public:
  MockPipelineClient();
  ~MockPipelineClient();

  MOCK_METHOD(void, OnError, (PipelineStatus), (override));
  MOCK_METHOD(void, OnFallback, (PipelineStatus), (override));
  MOCK_METHOD(void, OnEnded, (), (override));
  MOCK_METHOD(void, OnMetadata, (const PipelineMetadata&), (override));
  MOCK_METHOD(void,
              OnBufferingStateChange,
              (BufferingState, BufferingStateChangeReason),
              (override));
  MOCK_METHOD(void, OnDurationChange, (), (override));
  MOCK_METHOD(void, OnWaiting, (WaitingReason), (override));
  MOCK_METHOD(void,
              OnAudioConfigChange,
              (const AudioDecoderConfig&),
              (override));
  MOCK_METHOD(void,
              OnVideoConfigChange,
              (const VideoDecoderConfig&),
              (override));
  MOCK_METHOD(void, OnVideoNaturalSizeChange, (const gfx::Size&), (override));
  MOCK_METHOD(void, OnVideoOpacityChange, (bool), (override));
  MOCK_METHOD(void, OnVideoFrameRateChange, (std::optional<int>), (override));
  MOCK_METHOD(void, OnVideoAverageKeyframeDistanceUpdate, (), (override));
  MOCK_METHOD(void,
              OnAudioPipelineInfoChange,
              (const AudioPipelineInfo&),
              (override));
  MOCK_METHOD(void,
              OnVideoPipelineInfoChange,
              (const VideoPipelineInfo&),
              (override));
  MOCK_METHOD(void, OnRendererSwitchRequired, (), (override));
};

class MockPipeline : public Pipeline {
 public:
  MockPipeline();

  MockPipeline(const MockPipeline&) = delete;
  MockPipeline& operator=(const MockPipeline&) = delete;

  ~MockPipeline() override;

  void Start(StartType start_type,
             Demuxer* demuxer,
             Client* client,
             PipelineStatusCallback seek_cb) override {
    OnStart(start_type, demuxer, client, seek_cb);
  }
  MOCK_METHOD(void,
              OnStart,
              (StartType, Demuxer*, Client*, PipelineStatusCallback&));
  MOCK_METHOD(void, Stop, (), (override));
  void Seek(base::TimeDelta time, PipelineStatusCallback seek_cb) override {
    OnSeek(time, seek_cb);
  }
  MOCK_METHOD(void, OnSeek, (base::TimeDelta, PipelineStatusCallback&));
  void Suspend(PipelineStatusCallback cb) override { OnSuspend(cb); }
  MOCK_METHOD(void, OnSuspend, (PipelineStatusCallback&));
  void Resume(base::TimeDelta time, PipelineStatusCallback seek_cb) override {
    OnResume(time, seek_cb);
  }
  MOCK_METHOD(void, OnResume, (base::TimeDelta, PipelineStatusCallback&));
  MOCK_METHOD(void,
              OnEnabledAudioTracksChanged,
              (std::optional<MediaTrack::Id>, base::OnceClosure),
              (override));
  MOCK_METHOD(void,
              OnSelectedVideoTrackChanged,
              (std::optional<MediaTrack::Id>, base::OnceClosure),
              (override));
  MOCK_METHOD(void, OnExternalVideoFrameRequest, (), (override));

  // TODO(sandersd): This should automatically return true between Start() and
  // Stop(). (Or better, remove it from the interface entirely.)
  MOCK_METHOD(bool, IsRunning, (), (const, override));

  MOCK_METHOD(bool, IsSuspended, (), (const, override));

  // TODO(sandersd): These should be regular getters/setters.
  MOCK_METHOD(double, GetPlaybackRate, (), (const, override));
  MOCK_METHOD(void, SetPlaybackRate, (double), (override));
  MOCK_METHOD(float, GetVolume, (), (const, override));
  MOCK_METHOD(void, SetVolume, (float), (override));
  MOCK_METHOD(void,
              SetLatencyHint,
              (std::optional<base::TimeDelta>),
              (override));
  MOCK_METHOD(void, SetPreservesPitch, (bool), (override));
  MOCK_METHOD(void,
              SetWasPlayedWithUserActivationAndHighMediaEngagement,
              (bool),
              (override));

  // TODO(sandersd): These should probably have setters too.
  MOCK_METHOD(base::TimeDelta, GetMediaTime, (), (const, override));
  MOCK_METHOD(Ranges<base::TimeDelta>,
              GetBufferedTimeRanges,
              (),
              (const, override));
  MOCK_METHOD(base::TimeDelta, GetMediaDuration, (), (const, override));
  MOCK_METHOD(bool, DidLoadingProgress, (), (override));
  MOCK_METHOD(PipelineStatistics, GetStatistics, (), (const, override));

  void SetCdm(CdmContext* cdm_context, CdmAttachedCB cdm_attached_cb) override {
    OnSetCdm(cdm_context, cdm_attached_cb);
  }
  MOCK_METHOD(void,
              OnSetCdm,
              (CdmContext * cdm_context, CdmAttachedCB& cdm_attached_cb));
};

class MockMediaResource : public MediaResource {
 public:
  MockMediaResource();
  ~MockMediaResource() override;

  // MediaResource implementation.
  MOCK_METHOD(std::vector<raw_ptr<DemuxerStream>>,
              GetAllStreams,
              (),
              (override));
};

class MockDemuxer : public Demuxer {
 public:
  MockDemuxer();

  MockDemuxer(const MockDemuxer&) = delete;
  MockDemuxer& operator=(const MockDemuxer&) = delete;

  ~MockDemuxer() override;

  // Demuxer implementation.
  std::string GetDisplayName() const override;
  DemuxerType GetDemuxerType() const override;

  void Initialize(DemuxerHost* host, PipelineStatusCallback cb) override {
    OnInitialize(host, cb);
  }
  MOCK_METHOD(void,
              OnInitialize,
              (DemuxerHost * host, PipelineStatusCallback& cb),
              ());
  MOCK_METHOD(void, StartWaitingForSeek, (base::TimeDelta), (override));
  MOCK_METHOD(void, CancelPendingSeek, (base::TimeDelta), (override));
  void Seek(base::TimeDelta time, PipelineStatusCallback cb) override {
    OnSeek(time, cb);
  }
  MOCK_METHOD(bool, IsSeekable, (), (const, override));
  MOCK_METHOD(void,
              OnSeek,
              (base::TimeDelta time, PipelineStatusCallback& cb),
              ());
  MOCK_METHOD(void, Stop, (), (override));
  MOCK_METHOD(void, AbortPendingReads, (), (override));
  MOCK_METHOD((std::vector<raw_ptr<DemuxerStream>>),
              GetAllStreams,
              (),
              (override));

  MOCK_METHOD(base::TimeDelta, GetStartTime, (), (const, override));
  MOCK_METHOD(base::Time, GetTimelineOffset, (), (const, override));
  MOCK_METHOD(int64_t, GetMemoryUsage, (), (const, override));
  MOCK_METHOD(std::optional<container_names::MediaContainerName>,
              GetContainerForMetrics,
              (),
              (const, override));
  MOCK_METHOD(void,
              OnTracksChanged,
              (DemuxerStream::Type,
               std::optional<MediaTrack::Id>,
               base::TimeDelta,
               TrackChangeCB),
              (override));

  MOCK_METHOD(void, SetPlaybackRate, (double), (override));
};

class MockDemuxerStream : public DemuxerStream {
 public:
  explicit MockDemuxerStream(DemuxerStream::Type type);

  MockDemuxerStream(const MockDemuxerStream&) = delete;
  MockDemuxerStream& operator=(const MockDemuxerStream&) = delete;

  ~MockDemuxerStream() override;

  // DemuxerStream implementation.
  Type type() const override;
  StreamLiveness liveness() const override;
  void Read(uint32_t count, ReadCB read_cb) override { OnRead(read_cb); }
  MOCK_METHOD(void, OnRead, (ReadCB & read_cb));
  AudioDecoderConfig audio_decoder_config() override;
  VideoDecoderConfig video_decoder_config() override;
  MOCK_METHOD(void, EnableBitstreamConverter, (), (override));
  MOCK_METHOD(bool, SupportsConfigChanges, (), (override));
  MOCK_METHOD(bool, ManagesTrackSwitchesInternally, (), (const, override));

  void set_audio_decoder_config(const AudioDecoderConfig& config);
  void set_video_decoder_config(const VideoDecoderConfig& config);
  void set_liveness(StreamLiveness liveness);

 private:
  Type type_ = DemuxerStream::Type::UNKNOWN;
  StreamLiveness liveness_ = StreamLiveness::kUnknown;
  AudioDecoderConfig audio_decoder_config_;
  VideoDecoderConfig video_decoder_config_;
};

class MockVideoDecoder : public VideoDecoder {
 public:
  MockVideoDecoder();
  // Give a decoder a specific ID, like 42, so that different decoders in unit
  // tests can be differentiated from one another. All of these decoders have
  // a decoder type of kTesting, so that can't be used to differentiate them.
  explicit MockVideoDecoder(int decoder_id);
  MockVideoDecoder(bool is_platform_decoder,
                   bool supports_decryption,
                   int decoder_id);

  MockVideoDecoder(const MockVideoDecoder&) = delete;
  MockVideoDecoder& operator=(const MockVideoDecoder&) = delete;

  ~MockVideoDecoder() override;

  // Decoder implementation
  bool IsPlatformDecoder() const override;
  bool SupportsDecryption() const override;
  VideoDecoderType GetDecoderType() const override {
    return VideoDecoderType::kTesting;
  }

  // Allows getting the unique ID from a mock decoder so that they can be
  // identified during tests without having to add unique VideoDecoderTypes.
  int GetDecoderId() const { return decoder_id_; }

  // VideoDecoder implementation.
  void Initialize(const VideoDecoderConfig& config,
                  bool low_delay,
                  CdmContext* cdm_context,
                  InitCB init_cb,
                  const OutputCB& output_cb,
                  const WaitingCB& waiting_cb) override {
    Initialize_(config, low_delay, cdm_context, init_cb, output_cb, waiting_cb);
  }
  MOCK_METHOD(void,
              Initialize_,
              (const VideoDecoderConfig& config,
               bool low_delay,
               CdmContext* cdm_context,
               InitCB& init_cb,
               const OutputCB& output_cb,
               const WaitingCB& waiting_cb));
  void Decode(scoped_refptr<DecoderBuffer> buffer, DecodeCB cb) override {
    Decode_(std::move(buffer), cb);
  }
  MOCK_METHOD(void, Decode_, (scoped_refptr<DecoderBuffer> buffer, DecodeCB&));
  void Reset(base::OnceClosure cb) override { Reset_(cb); }
  MOCK_METHOD(void, Reset_, (base::OnceClosure&));
  MOCK_METHOD(int, GetMaxDecodeRequests, (), (const, override));
  MOCK_METHOD(bool, CanReadWithoutStalling, (), (const, override));
  MOCK_METHOD(bool, NeedsBitstreamConversion, (), (const, override));

 private:
  const bool is_platform_decoder_;
  const bool supports_decryption_;
  const int decoder_id_ = 0;
};

class MockAudioEncoder : public AudioEncoder {
 public:
  MockAudioEncoder();

  MockAudioEncoder(const MockAudioEncoder&) = delete;
  MockAudioEncoder& operator=(const MockAudioEncoder&) = delete;

  ~MockAudioEncoder() override;

  // AudioEncoder implementation.
  MOCK_METHOD(void,
              Initialize,
              (const Options& options,
               OutputCB output_cb,
               EncoderStatusCB done_cb),
              (override));

  MOCK_METHOD(void,
              Encode,
              (std::unique_ptr<AudioBus> audio_bus,
               base::TimeTicks capture_time,
               EncoderStatusCB done_cb),
              (override));

  MOCK_METHOD(void, Flush, (EncoderStatusCB done_cb), (override));
  MOCK_METHOD(void, DisablePostedCallbacks, (), (override));

  // A function for mocking destructor calls
  MOCK_METHOD(void, OnDestruct, ());
};

class MockVideoEncoder : public VideoEncoder {
 public:
  MockVideoEncoder();

  MockVideoEncoder(const MockVideoEncoder&) = delete;
  MockVideoEncoder& operator=(const MockVideoEncoder&) = delete;

  ~MockVideoEncoder() override;

  // VideoEncoder implementation.
  MOCK_METHOD(void,
              Initialize,
              (VideoCodecProfile profile,
               const Options& options,
               EncoderInfoCB info_cb,
               OutputCB output_cb,
               EncoderStatusCB done_cb),
              (override));

  MOCK_METHOD(void,
              Encode,
              (scoped_refptr<VideoFrame> frame,
               const EncodeOptions& encode_options,
               EncoderStatusCB done_cb),
              (override));

  MOCK_METHOD(void,
              ChangeOptions,
              (const Options& options,
               OutputCB output_cb,
               EncoderStatusCB done_cb),
              (override));

  MOCK_METHOD(void, Flush, (EncoderStatusCB done_cb), (override));
  MOCK_METHOD(void, DisablePostedCallbacks, (), (override));

  // A function for mocking destructor calls
  MOCK_METHOD(void, Dtor, ());
};

class MockAudioDecoder : public AudioDecoder {
 public:
  MockAudioDecoder();
  explicit MockAudioDecoder(int decoder_id);
  explicit MockAudioDecoder(bool is_platform_decoder,
                            bool supports_decryption,
                            int decoder_id);

  MockAudioDecoder(const MockAudioDecoder&) = delete;
  MockAudioDecoder& operator=(const MockAudioDecoder&) = delete;

  ~MockAudioDecoder() override;

  // Decoder implementation
  bool IsPlatformDecoder() const override;
  bool SupportsDecryption() const override;
  AudioDecoderType GetDecoderType() const override {
    return AudioDecoderType::kTesting;
  }

  // Allows getting the unique ID from a mock decoder so that they can be
  // identified during tests without having to add unique VideoDecoderTypes.
  int GetDecoderId() const { return decoder_id_; }

  // AudioDecoder implementation.
  void Initialize(const AudioDecoderConfig& config,
                  CdmContext* cdm_context,
                  InitCB init_cb,
                  const OutputCB& output_cb,
                  const WaitingCB& waiting_cb) override {
    Initialize_(config, cdm_context, init_cb, output_cb, waiting_cb);
  }
  MOCK_METHOD(void,
              Initialize_,
              (const AudioDecoderConfig& config,
               CdmContext* cdm_context,
               InitCB& init_cb,
               const OutputCB& output_cb,
               const WaitingCB& waiting_cb));
  MOCK_METHOD(void,
              Decode,
              (scoped_refptr<DecoderBuffer> buffer, DecodeCB),
              (override));
  void Reset(base::OnceClosure cb) override { Reset_(cb); }
  MOCK_METHOD(void, Reset_, (base::OnceClosure&));

 private:
  const bool is_platform_decoder_;
  const bool supports_decryption_;
  const int decoder_id_ = 0;
};

class MockRendererClient : public RendererClient {
 public:
  MockRendererClient();
  ~MockRendererClient();

  // RendererClient implementation.
  MOCK_METHOD(void, OnError, (PipelineStatus), (override));
  MOCK_METHOD(void, OnFallback, (PipelineStatus), (override));
  MOCK_METHOD(void, OnEnded, (), (override));
  MOCK_METHOD(void,
              OnStatisticsUpdate,
              (const PipelineStatistics&),
              (override));
  MOCK_METHOD(void,
              OnBufferingStateChange,
              (BufferingState, BufferingStateChangeReason),
              (override));
  MOCK_METHOD(void, OnWaiting, (WaitingReason), (override));
  MOCK_METHOD(void,
              OnAudioConfigChange,
              (const AudioDecoderConfig&),
              (override));
  MOCK_METHOD(void,
              OnVideoConfigChange,
              (const VideoDecoderConfig&),
              (override));
  MOCK_METHOD(void, OnVideoNaturalSizeChange, (const gfx::Size&), (override));
  MOCK_METHOD(void, OnVideoOpacityChange, (bool), (override));
  MOCK_METHOD(void, OnVideoFrameRateChange, (std::optional<int>), (override));
  MOCK_METHOD(bool, IsVideoStreamAvailable, (), (override));
};

class MockVideoRenderer : public VideoRenderer {
 public:
  MockVideoRenderer();

  MockVideoRenderer(const MockVideoRenderer&) = delete;
  MockVideoRenderer& operator=(const MockVideoRenderer&) = delete;

  ~MockVideoRenderer() override;

  // VideoRenderer implementation.
  void Initialize(DemuxerStream* stream,
                  CdmContext* cdm_context,
                  RendererClient* client,
                  const TimeSource::WallClockTimeCB& wall_clock_time_cb,
                  PipelineStatusCallback init_cb) override {
    OnInitialize(stream, cdm_context, client, wall_clock_time_cb, init_cb);
  }
  MOCK_METHOD(void,
              OnInitialize,
              (DemuxerStream * stream,
               CdmContext* cdm_context,
               RendererClient* client,
               const TimeSource::WallClockTimeCB& wall_clock_time_cb,
               PipelineStatusCallback& init_cb));
  MOCK_METHOD(void, Flush, (base::OnceClosure flush_cb), (override));
  MOCK_METHOD(void, StartPlayingFrom, (base::TimeDelta), (override));
  MOCK_METHOD(void, OnTimeProgressing, (), (override));
  MOCK_METHOD(void, OnTimeStopped, (), (override));
  MOCK_METHOD(void,
              SetLatencyHint,
              (std::optional<base::TimeDelta> latency_hint),
              (override));
};

class MockAudioRenderer : public AudioRenderer {
 public:
  MockAudioRenderer();

  MockAudioRenderer(const MockAudioRenderer&) = delete;
  MockAudioRenderer& operator=(const MockAudioRenderer&) = delete;

  ~MockAudioRenderer() override;

  // AudioRenderer implementation.
  void Initialize(DemuxerStream* stream,
                  CdmContext* cdm_context,
                  RendererClient* client,
                  PipelineStatusCallback init_cb) override {
    OnInitialize(stream, cdm_context, client, init_cb);
  }
  MOCK_METHOD(void,
              OnInitialize,
              (DemuxerStream * stream,
               CdmContext* cdm_context,
               RendererClient* client,
               PipelineStatusCallback& init_cb));
  MOCK_METHOD(TimeSource*, GetTimeSource, (), (override));
  MOCK_METHOD(void, Flush, (base::OnceClosure flush_cb), (override));
  MOCK_METHOD(void, StartPlaying, (), (override));
  MOCK_METHOD(void, SetVolume, (float volume), (override));
  MOCK_METHOD(void,
              SetLatencyHint,
              (std::optional<base::TimeDelta> latency_hint),
              (override));
  MOCK_METHOD(void, SetPreservesPitch, (bool), (override));
  MOCK_METHOD(void,
              SetWasPlayedWithUserActivationAndHighMediaEngagement,
              (bool),
              (override));
};

class MockRenderer : public Renderer {
 public:
  MockRenderer();

  MockRenderer(const MockRenderer&) = delete;
  MockRenderer& operator=(const MockRenderer&) = delete;
  explicit MockRenderer(RendererType renderer_type);

  ~MockRenderer() override;

  // Renderer implementation.
  void Initialize(MediaResource* media_resource,
                  RendererClient* client,
                  PipelineStatusCallback init_cb) override {
    OnInitialize(media_resource, client, init_cb);
  }
  MOCK_METHOD(void,
              OnInitialize,
              (MediaResource * media_resource,
               RendererClient* client,
               PipelineStatusCallback& init_cb));
  MOCK_METHOD(void,
              SetLatencyHint,
              (std::optional<base::TimeDelta>),
              (override));
  MOCK_METHOD(void, SetPreservesPitch, (bool), (override));
  MOCK_METHOD(void,
              SetWasPlayedWithUserActivationAndHighMediaEngagement,
              (bool),
              (override));
  void Flush(base::OnceClosure flush_cb) override { OnFlush(flush_cb); }
  MOCK_METHOD(void, OnFlush, (base::OnceClosure & flush_cb));
  MOCK_METHOD(void, StartPlayingFrom, (base::TimeDelta timestamp), (override));
  MOCK_METHOD(void, SetPlaybackRate, (double playback_rate), (override));
  MOCK_METHOD(void, SetVolume, (float volume), (override));
  MOCK_METHOD(base::TimeDelta, GetMediaTime, (), (override));
  void SetCdm(CdmContext* cdm_context, CdmAttachedCB cdm_attached_cb) override {
    OnSetCdm(cdm_context, cdm_attached_cb);
  }
  MOCK_METHOD(void,
              OnSetCdm,
              (CdmContext * cdm_context, CdmAttachedCB& cdm_attached_cb));
  RendererType GetRendererType() override { return renderer_type_; }
  void SetRendererType(RendererType renderer_type) {
    renderer_type_ = renderer_type;
  }

  base::WeakPtr<MockRenderer> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  RendererType renderer_type_ = RendererType::kTest;
  base::WeakPtrFactory<MockRenderer> weak_ptr_factory_{this};
};

class MockRendererFactory : public RendererFactory {
 public:
  MockRendererFactory();

  MockRendererFactory(const MockRendererFactory&) = delete;
  MockRendererFactory& operator=(const MockRendererFactory&) = delete;

  ~MockRendererFactory() override;

  // RendererFactory implementation.
  MOCK_METHOD(std::unique_ptr<Renderer>,
              CreateRenderer,
              (const scoped_refptr<base::SequencedTaskRunner>&,
               const scoped_refptr<base::TaskRunner>&,
               AudioRendererSink*,
               VideoRendererSink*,
               RequestOverlayInfoCB,
               const gfx::ColorSpace&),
              (override));
};

class MockTimeSource : public TimeSource {
 public:
  MockTimeSource();

  MockTimeSource(const MockTimeSource&) = delete;
  MockTimeSource& operator=(const MockTimeSource&) = delete;

  ~MockTimeSource() override;

  // TimeSource implementation.
  MOCK_METHOD(void, StartTicking, (), (override));
  MOCK_METHOD(void, StopTicking, (), (override));
  MOCK_METHOD(void, SetPlaybackRate, (double), (override));
  MOCK_METHOD(void, SetMediaTime, (base::TimeDelta), (override));
  MOCK_METHOD(base::TimeDelta, CurrentMediaTime, (), (override));
  MOCK_METHOD(bool,
              GetWallClockTimes,
              (const std::vector<base::TimeDelta>&,
               std::vector<base::TimeTicks>*),
              (override));
};

// Mock CDM callbacks.
// TODO(xhwang): This could be a subclass of CdmClient if we plan to add one.
// See http://crbug.com/657940
class MockCdmClient {
 public:
  MockCdmClient();
  virtual ~MockCdmClient();

  MOCK_METHOD(void,
              OnSessionMessage,
              (const std::string& session_id,
               CdmMessageType message_type,
               const std::vector<uint8_t>& message));
  MOCK_METHOD(void,
              OnSessionClosed,
              (const std::string& session_id, CdmSessionClosedReason reason));

  // Add OnSessionKeysChangeCalled() function so we can store |keys_info|.
  MOCK_METHOD(void,
              OnSessionKeysChangeCalled,
              (const std::string& session_id, bool has_additional_usable_key));
  void OnSessionKeysChange(const std::string& session_id,
                           bool has_additional_usable_key,
                           CdmKeysInfo keys_info) {
    keys_info_.swap(keys_info);
    OnSessionKeysChangeCalled(session_id, has_additional_usable_key);
  }

  MOCK_METHOD(void,
              OnSessionExpirationUpdate,
              (const std::string& session_id, base::Time new_expiry_time));

  const CdmKeysInfo& keys_info() const { return keys_info_; }

 private:
  CdmKeysInfo keys_info_;
};

class MockDecryptor : public Decryptor {
 public:
  MockDecryptor();

  MockDecryptor(const MockDecryptor&) = delete;
  MockDecryptor& operator=(const MockDecryptor&) = delete;

  ~MockDecryptor() override;

  MOCK_METHOD(void,
              Decrypt,
              (StreamType stream_type,
               scoped_refptr<DecoderBuffer> encrypted,
               DecryptCB decrypt_cb),
              (override));
  MOCK_METHOD(void, CancelDecrypt, (StreamType stream_type), (override));
  MOCK_METHOD(void,
              InitializeAudioDecoder,
              (const AudioDecoderConfig& config, DecoderInitCB init_cb),
              (override));
  MOCK_METHOD(void,
              InitializeVideoDecoder,
              (const VideoDecoderConfig& config, DecoderInitCB init_cb),
              (override));
  MOCK_METHOD(void,
              DecryptAndDecodeAudio,
              (scoped_refptr<DecoderBuffer> encrypted,
               AudioDecodeCB audio_decode_cb),
              (override));
  MOCK_METHOD(void,
              DecryptAndDecodeVideo,
              (scoped_refptr<DecoderBuffer> encrypted,
               VideoDecodeCB video_decode_cb),
              (override));
  MOCK_METHOD(void, ResetDecoder, (StreamType stream_type), (override));
  MOCK_METHOD(void, DeinitializeDecoder, (StreamType stream_type), (override));
  MOCK_METHOD(bool, CanAlwaysDecrypt, (), (override));
};

class MockCdmContext : public CdmContext {
 public:
  MockCdmContext();

  MockCdmContext(const MockCdmContext&) = delete;
  MockCdmContext& operator=(const MockCdmContext&) = delete;

  ~MockCdmContext() override;

  MOCK_METHOD(std::unique_ptr<CallbackRegistration>,
              RegisterEventCB,
              (EventCB event_cb),
              (override));
  MOCK_METHOD(Decryptor*, GetDecryptor, (), (override));
  MOCK_METHOD(std::optional<RendererType>,
              GetRequiredRendererType,
              (),
              (const, override));

#if BUILDFLAG(IS_WIN)
  MOCK_METHOD(scoped_refptr<MediaFoundationCdmProxy>,
              GetMediaFoundationCdmProxy,
              (),
              (override));
#endif
#if BUILDFLAG(IS_CHROMEOS)
  MOCK_METHOD(chromeos::ChromeOsCdmContext*,
              GetChromeOsCdmContext,
              (),
              (override));
#endif  // BUILDFLAG(IS_CHROMEOS)
  std::optional<base::UnguessableToken> GetCdmId() const override;

  void set_cdm_id(const base::UnguessableToken& cdm_id);

 private:
  std::optional<base::UnguessableToken> cdm_id_;
};

class MockCdmPromise : public SimpleCdmPromise {
 public:
  // |expect_success| is true if resolve() should be called, false if reject()
  // is expected.
  explicit MockCdmPromise(bool expect_success);

  MockCdmPromise(const MockCdmPromise&) = delete;
  MockCdmPromise& operator=(const MockCdmPromise&) = delete;

  ~MockCdmPromise() override;

  MOCK_METHOD(void, resolve, (), (override));
  MOCK_METHOD(void,
              reject,
              (CdmPromise::Exception, uint32_t, const std::string&),
              (override));
};

class MockCdmSessionPromise : public NewSessionCdmPromise {
 public:
  // |expect_success| is true if resolve() should be called, false if reject()
  // is expected. |new_session_id| is updated with the new session's ID on
  // resolve().
  MockCdmSessionPromise(bool expect_success, std::string* new_session_id);

  MockCdmSessionPromise(const MockCdmSessionPromise&) = delete;
  MockCdmSessionPromise& operator=(const MockCdmSessionPromise&) = delete;

  ~MockCdmSessionPromise() override;

  MOCK_METHOD(void, resolve, (const std::string&), (override));
  MOCK_METHOD(void,
              reject,
              (CdmPromise::Exception, uint32_t, const std::string&),
              (override));
};

class MockCdmKeyStatusPromise : public KeyStatusCdmPromise {
 public:
  // |expect_success| is true if resolve() should be called, false if reject()
  // is expected. |key_status| is updated with the key status on resolve(),
  // |exception| is updated with the exception on reject() if |exception| is
  // set.
  MockCdmKeyStatusPromise(bool expect_success,
                          CdmKeyInformation::KeyStatus* key_status,
                          CdmPromise::Exception* exception = nullptr);

  MockCdmKeyStatusPromise(const MockCdmKeyStatusPromise&) = delete;
  MockCdmKeyStatusPromise& operator=(const MockCdmKeyStatusPromise&) = delete;

  ~MockCdmKeyStatusPromise() override;

  MOCK_METHOD(void, resolve, (const CdmKeyInformation::KeyStatus&), (override));
  MOCK_METHOD(void,
              reject,
              (CdmPromise::Exception, uint32_t, const std::string&),
              (override));
};

class MockCdm : public ContentDecryptionModule {
 public:
  MockCdm();
  MockCdm(const CdmConfig& cdm_config,
          const SessionMessageCB& session_message_cb,
          const SessionClosedCB& session_closed_cb,
          const SessionKeysChangeCB& session_keys_change_cb,
          const SessionExpirationUpdateCB& session_expiration_update_cb);

  MockCdm(const MockCdm&) = delete;
  MockCdm& operator=(const MockCdm&) = delete;

  void Initialize(
      const CdmConfig& cdm_config,
      const SessionMessageCB& session_message_cb,
      const SessionClosedCB& session_closed_cb,
      const SessionKeysChangeCB& session_keys_change_cb,
      const SessionExpirationUpdateCB& session_expiration_update_cb);

  // ContentDecryptionModule implementation.
  MOCK_METHOD(void,
              SetServerCertificate,
              (const std::vector<uint8_t>& certificate,
               std::unique_ptr<SimpleCdmPromise> promise),
              (override));
  MOCK_METHOD(void,
              CreateSessionAndGenerateRequest,
              (CdmSessionType session_type,
               EmeInitDataType init_data_type,
               const std::vector<uint8_t>& init_data,
               std::unique_ptr<NewSessionCdmPromise> promise),
              (override));
  MOCK_METHOD(void,
              LoadSession,
              (CdmSessionType session_type,
               const std::string& session_id,
               std::unique_ptr<NewSessionCdmPromise> promise),
              (override));
  MOCK_METHOD(void,
              UpdateSession,
              (const std::string& session_id,
               const std::vector<uint8_t>& response,
               std::unique_ptr<SimpleCdmPromise> promise),
              (override));
  MOCK_METHOD(void,
              CloseSession,
              (const std::string& session_id,
               std::unique_ptr<SimpleCdmPromise> promise),
              (override));
  MOCK_METHOD(void,
              RemoveSession,
              (const std::string& session_id,
               std::unique_ptr<SimpleCdmPromise> promise),
              (override));

  MOCK_METHOD(CdmContext*, GetCdmContext, (), (override));

  void CallSessionMessageCB(const std::string& session_id,
                            CdmMessageType message_type,
                            const std::vector<uint8_t>& message);
  void CallSessionClosedCB(const std::string& session_id,
                           CdmSessionClosedReason reason);
  void CallSessionKeysChangeCB(const std::string& session_id,
                               bool has_additional_usable_key,
                               CdmKeysInfo keys_info);
  void CallSessionExpirationUpdateCB(const std::string& session_id,
                                     base::Time new_expiry_time);

  const std::string& GetKeySystem() const { return key_system_; }

 protected:
  ~MockCdm() override;

 private:
  std::string key_system_;
  SessionMessageCB session_message_cb_;
  SessionClosedCB session_closed_cb_;
  SessionKeysChangeCB session_keys_change_cb_;
  SessionExpirationUpdateCB session_expiration_update_cb_;
};

class MockCdmFactory : public CdmFactory {
 public:
  explicit MockCdmFactory(scoped_refptr<MockCdm> cdm);

  MockCdmFactory(const MockCdmFactory&) = delete;
  MockCdmFactory& operator=(const MockCdmFactory&) = delete;

  ~MockCdmFactory() override;

  // CdmFactory implementation.
  // This creates a StrictMock<MockCdm> when called. Although ownership of the
  // created CDM is passed to |cdm_created_cb|, a copy is kept (and available
  // using Cdm()). If |key_system| is empty, no CDM will be created.
  void Create(const CdmConfig& cdm_config,
              const SessionMessageCB& session_message_cb,
              const SessionClosedCB& session_closed_cb,
              const SessionKeysChangeCB& session_keys_change_cb,
              const SessionExpirationUpdateCB& session_expiration_update_cb,
              CdmCreatedCB cdm_created_cb) override;

  // Provide a callback to be called before the CDM is created and returned.
  void SetBeforeCreationCB(base::RepeatingClosure before_creation_cb);

 private:
  // Reference to the created CDM.
  scoped_refptr<MockCdm> mock_cdm_;

  // Callback to be used before Create() successfully calls |cdm_created_cb|.
  base::RepeatingClosure before_creation_cb_;
};

class MockStreamParser : public StreamParser {
 public:
  MockStreamParser();

  MockStreamParser(const MockStreamParser&) = delete;
  MockStreamParser& operator=(const MockStreamParser&) = delete;

  ~MockStreamParser() override;

  // StreamParser interface
  MOCK_METHOD(void,
              Init,
              (InitCB init_cb,
               NewConfigCB config_cb,
               NewBuffersCB new_buffers_cb,
               EncryptedMediaInitDataCB encrypted_media_init_data_cb,
               NewMediaSegmentCB new_segment_cb,
               EndMediaSegmentCB end_of_segment_cb,
               MediaLog* media_log),
              (override));
  MOCK_METHOD(void, Flush, (), (override));
  MOCK_METHOD(bool, MarkEndOfStream, (), (override));
  MOCK_METHOD(bool, GetGenerateTimestampsFlag, (), (const, override));
  MOCK_METHOD(bool,
              AppendToParseBuffer,
              (base::span<const uint8_t>),
              (override));
  MOCK_METHOD(ParseStatus, Parse, (int), (override));
};

class MockMediaClient : public media::MediaClient {
 public:
  MockMediaClient();

  MockMediaClient(const MockMediaClient&) = delete;
  MockMediaClient& operator=(const MockMediaClient&) = delete;

  ~MockMediaClient() override;

  // MediaClient implementation.
  MOCK_METHOD(bool,
              IsDecoderSupportedAudioType,
              (const media::AudioType& type),
              (override));
  MOCK_METHOD(bool,
              IsDecoderSupportedVideoType,
              (const media::VideoType& type),
              (override));
  MOCK_METHOD(bool,
              IsEncoderSupportedVideoType,
              (const media::VideoType& type),
              (override));
  MOCK_METHOD(bool,
              IsSupportedBitstreamAudioCodec,
              (media::AudioCodec codec),
              (override));
  MOCK_METHOD(bool, ShouldSuppressAudioTracks, (), (override));
  MOCK_METHOD(std::optional<::media::AudioRendererAlgorithmParameters>,
              GetAudioRendererAlgorithmParameters,
              (media::AudioParameters audio_parameters),
              (override));
  MOCK_METHOD(media::ExternalMemoryAllocator*,
              GetMediaAllocator,
              (),
              (override));
};

class MockVideoEncoderMetricsProvider : public VideoEncoderMetricsProvider {
 public:
  MockVideoEncoderMetricsProvider();
  ~MockVideoEncoderMetricsProvider() override;

  void Initialize(VideoCodecProfile codec_profile,
                  const gfx::Size& encode_size,
                  bool is_hardware_encoder,
                  SVCScalabilityMode svc_mode) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    MockInitialize(codec_profile, encode_size, is_hardware_encoder, svc_mode);
  }
  void IncrementEncodedFrameCount() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    MockIncrementEncodedFrameCount();
  }
  void SetError(const media::EncoderStatus& status) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    MockSetError(status);
  }

  MOCK_METHOD(
      void,
      MockInitialize,
      (VideoCodecProfile, (const gfx::Size&), bool, SVCScalabilityMode));
  MOCK_METHOD(void, MockIncrementEncodedFrameCount, ());
  MOCK_METHOD(void, MockSetError, (const media::EncoderStatus&));
  MOCK_METHOD(void, MockDestroy, ());

 private:
  SEQUENCE_CHECKER(sequence_checker_);
};
}  // namespace media

#endif  // MEDIA_BASE_MOCK_FILTERS_H_
