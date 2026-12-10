// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/mojo/clients/mojo_renderer.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/unguessable_token.h"
#include "media/base/cdm_config.h"
#include "media/base/cdm_context.h"
#include "media/base/media_switches.h"
#include "media/base/mock_filters.h"
#include "media/base/test_helpers.h"
#include "media/base/wall_clock_time_source.h"
#include "media/cdm/clear_key_cdm_common.h"
#include "media/cdm/default_cdm_factory.h"
#include "media/gfx/video_overlay_factory.h"
#include "media/mojo/common/media_type_converters.h"
#include "media/mojo/mojom/content_decryption_module.mojom.h"
#include "media/mojo/mojom/demuxer_stream.mojom.h"
#include "media/mojo/mojom/renderer.mojom.h"
#include "media/mojo/services/mojo_cdm_service.h"
#include "media/mojo/services/mojo_cdm_service_context.h"
#include "media/mojo/services/mojo_renderer_service.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using ::base::test::RunCallback;
using ::base::test::RunOnceCallback;
using ::base::test::RunOnceClosure;
using ::testing::_;
using ::testing::DoAll;
using ::testing::InvokeWithoutArgs;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::StrictMock;

namespace media {

namespace {
const int64_t kStartPlayingTimeInMs = 100;

ACTION_P2(GetMediaTime, start_time, elapsed_timer) {
  return start_time + elapsed_timer->Elapsed();
}

class FakeMojomRenderer : public mojom::Renderer {
 public:
  explicit FakeMojomRenderer(mojo::PendingReceiver<mojom::Renderer> receiver,
                             bool hold_flush = false)
      : hold_flush_(hold_flush), receiver_(this, std::move(receiver)) {}

  ~FakeMojomRenderer() override = default;

  void Initialize(
      mojo::PendingAssociatedRemote<mojom::RendererClient> client,
      std::optional<std::vector<mojo::PendingRemote<mojom::DemuxerStream>>>
          streams,
      InitializeCallback callback) override {
    client_.Bind(std::move(client));
    if (streams.has_value()) {
      streams_ = std::move(*streams);
    }
    std::move(callback).Run(true);
  }

  void Flush(FlushCallback callback) override {
    if (hold_flush_) {
      flush_cb_ = std::move(callback);
      return;
    }
    std::move(callback).Run();
  }

  void StartPlayingFrom(base::TimeDelta time) override {
    ++start_playing_from_count_;
  }

  void SetPlaybackRate(double playback_rate) override {}
  void SetVolume(float volume) override {}
  void SetCdm(const std::optional<base::UnguessableToken>& cdm_id,
              SetCdmCallback callback) override {
    std::move(callback).Run(false);
  }
  void SetLatencyHint(std::optional<base::TimeDelta> latency_hint) override {}

  void CloseStream(size_t index) { streams_[index].reset(); }

  void CompleteFlush() {
    ASSERT_TRUE(flush_cb_);
    std::move(flush_cb_).Run();
  }

  bool has_pending_flush() const { return !flush_cb_.is_null(); }
  int start_playing_from_count() const { return start_playing_from_count_; }

 private:
  bool hold_flush_ = false;
  int start_playing_from_count_ = 0;
  mojo::AssociatedRemote<mojom::RendererClient> client_;
  std::vector<mojo::PendingRemote<mojom::DemuxerStream>> streams_;
  FlushCallback flush_cb_;
  // Declared after `flush_cb_` so the pipe is closed before dropping it.
  mojo::Receiver<mojom::Renderer> receiver_;
};
}  // namespace

class MojoRendererTest : public ::testing::Test {
 public:
  MojoRendererTest() {
    std::unique_ptr<StrictMock<MockRenderer>> mock_renderer(
        new StrictMock<MockRenderer>());
    mock_renderer_ = mock_renderer.get();

    mojo::PendingRemote<mojom::Renderer> remote_renderer_remote;
    renderer_receiver_ = MojoRendererService::Create(
        &mojo_cdm_service_context_, std::move(mock_renderer),
        remote_renderer_remote.InitWithNewPipeAndPassReceiver());

    mojo_renderer_ = std::make_unique<MojoRenderer>(
        task_environment_.GetMainThreadTaskRunner(),
        std::unique_ptr<VideoOverlayFactory>(nullptr), nullptr,
        std::move(remote_renderer_remote));

    // CreateAudioStream() and CreateVideoStream() overrides expectations for
    // expected non-NULL streams.
    EXPECT_CALL(demuxer_, GetAllStreams()).WillRepeatedly(Return(streams_));

    EXPECT_CALL(*mock_renderer_, GetMediaTime())
        .WillRepeatedly(Return(base::TimeDelta()));
  }

  MojoRendererTest(const MojoRendererTest&) = delete;
  MojoRendererTest& operator=(const MojoRendererTest&) = delete;

  ~MojoRendererTest() override {
    // Flush pending tasks so that the self-owned `MojoRendererService` is torn
    // down while the fixture members it references are still alive.
    Destroy();
  }

  void Destroy() {
    mojo_renderer_.reset();
    base::RunLoop().RunUntilIdle();
  }

  // Completion callbacks.
  MOCK_METHOD1(OnInitialized, void(PipelineStatus));
  MOCK_METHOD0(OnFlushed, void());
  MOCK_METHOD1(OnCdmAttached, void(bool));

  std::unique_ptr<StrictMock<MockDemuxerStream>> CreateStream(
      DemuxerStream::Type type) {
    std::unique_ptr<StrictMock<MockDemuxerStream>> stream(
        new StrictMock<MockDemuxerStream>(type));
    return stream;
  }

  void CreateAudioStream() {
    audio_stream_ = CreateStream(DemuxerStream::AUDIO);
    audio_stream_->set_audio_decoder_config(TestAudioConfig::Normal());
    streams_.push_back(audio_stream_.get());
    EXPECT_CALL(demuxer_, GetAllStreams()).WillRepeatedly(Return(streams_));
  }

  void CreateVideoStream(bool is_encrypted = false) {
    video_stream_ = CreateStream(DemuxerStream::VIDEO);
    video_stream_->set_video_decoder_config(
        is_encrypted ? TestVideoConfig::NormalEncrypted()
                     : TestVideoConfig::Normal());
    streams_.push_back(video_stream_.get());
    EXPECT_CALL(demuxer_, GetAllStreams()).WillRepeatedly(Return(streams_));
  }

  void InitializeAndExpect(PipelineStatus status) {
    DVLOG(1) << __func__ << ": " << status;
    EXPECT_CALL(*this, OnInitialized(SameStatusCode(status)));
    mojo_renderer_->Initialize(&demuxer_, &renderer_client_,
                               base::BindOnce(&MojoRendererTest::OnInitialized,
                                              base::Unretained(this)));
    base::RunLoop().RunUntilIdle();
  }

  void Initialize() {
    CreateAudioStream();
    EXPECT_CALL(*mock_renderer_, SetVolume(1));
    EXPECT_CALL(*mock_renderer_, OnInitialize(_, _, _))
        .WillOnce(DoAll(SaveArg<1>(&remote_renderer_client_),
                        RunOnceCallback<2>(PIPELINE_OK)));
    InitializeAndExpect(PIPELINE_OK);
  }

  void Flush() {
    DVLOG(1) << __func__;
    // Flush callback should always be fired.
    EXPECT_CALL(*this, OnFlushed());
    mojo_renderer_->Flush(
        base::BindOnce(&MojoRendererTest::OnFlushed, base::Unretained(this)));
    base::RunLoop().RunUntilIdle();
  }

  void SetCdmAndExpect(bool success) {
    DVLOG(1) << __func__;
    // Set CDM callback should always be fired.
    EXPECT_CALL(*this, OnCdmAttached(success));
    mojo_renderer_->SetCdm(&cdm_context_,
                           base::BindOnce(&MojoRendererTest::OnCdmAttached,
                                          base::Unretained(this)));
    base::RunLoop().RunUntilIdle();
  }

  // Simulates a connection error at the client side by killing the service.
  // Note that |mock_renderer_| will also be destroyed, do NOT expect anything
  // on it. Otherwise the test will crash.
  void ConnectionError() {
    DVLOG(1) << __func__;
    DCHECK(renderer_receiver_);
    renderer_receiver_->Close();
    base::RunLoop().RunUntilIdle();
  }

  void OnCdmServiceInitialized(mojom::CdmContextPtr cdm_context,
                               CreateCdmStatus status) {
    cdm_context_.set_cdm_id(cdm_context->cdm_id);
  }

  void CreateCdm() {
    mojo_cdm_service_ =
        std::make_unique<MojoCdmService>(&mojo_cdm_service_context_);
    mojo_cdm_service_->Initialize(
        &cdm_factory_, {kClearKeyKeySystem, false, false, false},
        base::BindOnce(&MojoRendererTest::OnCdmServiceInitialized,
                       base::Unretained(this)));
    base::RunLoop().RunUntilIdle();
  }

  void StartPlayingFrom(base::TimeDelta start_time) {
    EXPECT_CALL(*mock_renderer_, StartPlayingFrom(start_time));
    mojo_renderer_->StartPlayingFrom(start_time);
    EXPECT_EQ(start_time, mojo_renderer_->GetMediaTime());
    base::RunLoop().RunUntilIdle();
  }

  void Play() { StartPlayingFrom(base::Milliseconds(kStartPlayingTimeInMs)); }

  // Fixture members.
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  // The MojoRenderer that we are testing.
  std::unique_ptr<MojoRenderer> mojo_renderer_;

  // Client side mocks and helpers.
  StrictMock<MockRendererClient> renderer_client_;
  StrictMock<MockCdmContext> cdm_context_;
  mojo::Remote<mojom::ContentDecryptionModule> cdm_remote_;

  // Client side mock demuxer and demuxer streams.
  std::unique_ptr<StrictMock<MockDemuxerStream>> audio_stream_;
  std::unique_ptr<StrictMock<MockDemuxerStream>> video_stream_;
  std::vector<raw_ptr<DemuxerStream>> streams_;
  StrictMock<MockDemuxer> demuxer_;

  // Service side bindings (declaration order is critical).
  MojoCdmServiceContext mojo_cdm_service_context_;
  DefaultCdmFactory cdm_factory_;
  std::unique_ptr<MojoCdmService> mojo_cdm_service_;

  // Service side mocks and helpers.
  raw_ptr<StrictMock<MockRenderer>, AcrossTasksDanglingUntriaged>
      mock_renderer_;
  raw_ptr<RendererClient, DanglingUntriaged> remote_renderer_client_;

  mojo::SelfOwnedReceiverRef<mojom::Renderer> renderer_receiver_;
};

TEST_F(MojoRendererTest, Initialize_Success) {
  Initialize();
}

// Regression test for crbug.com/503617302.
TEST_F(MojoRendererTest, Initialize_Twice) {
  // Create a service directly to bypass client-side checks in MojoRenderer.
  auto mock_renderer = std::make_unique<StrictMock<MockRenderer>>();
  mojo::Remote<mojom::Renderer> remote;
  auto receiver_ref = MojoRendererService::Create(
      &mojo_cdm_service_context_, std::move(mock_renderer),
      remote.BindNewPipeAndPassReceiver());

  mojo::PendingAssociatedRemote<mojom::RendererClient> client_remote_1;
  auto client_receiver_1 = client_remote_1.InitWithNewEndpointAndPassReceiver();
  std::vector<mojo::PendingRemote<mojom::DemuxerStream>> streams;
  mojo::PendingRemote<mojom::DemuxerStream> stream_remote;
  auto stream_receiver = stream_remote.InitWithNewPipeAndPassReceiver();
  streams.push_back(std::move(stream_remote));
  remote->Initialize(std::move(client_remote_1), std::move(streams),
                     base::DoNothing());

  mojo::PendingAssociatedRemote<mojom::RendererClient> client_remote_2;
  auto client_receiver_2 = client_remote_2.InitWithNewEndpointAndPassReceiver();

  mojo::test::BadMessageObserver bad_message_observer;
  remote->Initialize(std::move(client_remote_2), std::nullopt,
                     base::DoNothing());

  EXPECT_EQ("MojoRendererService is already initialized",
            bad_message_observer.WaitForBadMessage());
}
TEST_F(MojoRendererTest, Initialize_Failure) {
  CreateAudioStream();
  // Mojo Renderer only expects a boolean result, which will be translated
  // to PIPELINE_OK or PIPELINE_ERROR_INITIALIZATION_FAILED.
  EXPECT_CALL(*mock_renderer_, OnInitialize(_, _, _))
      .WillOnce(RunOnceCallback<2>(PIPELINE_ERROR_ABORT));
  InitializeAndExpect(PIPELINE_ERROR_INITIALIZATION_FAILED);
}

TEST_F(MojoRendererTest, Initialize_BeforeConnectionError) {
  CreateAudioStream();
  EXPECT_CALL(*mock_renderer_, OnInitialize(_, _, _))
      .WillOnce(InvokeWithoutArgs(this, &MojoRendererTest::ConnectionError));
  InitializeAndExpect(PIPELINE_ERROR_INITIALIZATION_FAILED);
}

TEST_F(MojoRendererTest, Initialize_AfterConnectionError) {
  ConnectionError();
  CreateAudioStream();
  InitializeAndExpect(PIPELINE_ERROR_INITIALIZATION_FAILED);
}

TEST_F(MojoRendererTest, Flush_Success) {
  Initialize();

  EXPECT_CALL(*mock_renderer_, OnFlush(_)).WillOnce(RunOnceClosure<0>());
  Flush();
}

TEST_F(MojoRendererTest, Flush_ConnectionError) {
  Initialize();

  // Upon connection error, OnError() should be called once and only once.
  EXPECT_CALL(renderer_client_,
              OnError(HasStatusCode(PIPELINE_ERROR_DISCONNECTED)))
      .Times(1);
  EXPECT_CALL(*mock_renderer_, OnFlush(_))
      .WillOnce(InvokeWithoutArgs(this, &MojoRendererTest::ConnectionError));
  Flush();
}

TEST_F(MojoRendererTest, Flush_AfterConnectionError) {
  Initialize();

  // Upon connection error, OnError() should be called once and only once.
  EXPECT_CALL(renderer_client_,
              OnError(HasStatusCode(PIPELINE_ERROR_DISCONNECTED)))
      .Times(1);
  ConnectionError();

  Flush();
}

TEST_F(MojoRendererTest, SetCdm_Success) {
  Initialize();
  CreateCdm();
  EXPECT_CALL(*mock_renderer_, OnSetCdm(_, _))
      .WillOnce(RunOnceCallback<1>(true));
  SetCdmAndExpect(true);
}

TEST_F(MojoRendererTest, SetCdm_Failure) {
  Initialize();
  CreateCdm();
  EXPECT_CALL(*mock_renderer_, OnSetCdm(_, _))
      .WillOnce(RunOnceCallback<1>(false));
  SetCdmAndExpect(false);
}

TEST_F(MojoRendererTest, SetCdm_InvalidCdmId) {
  Initialize();
  SetCdmAndExpect(false);
}

TEST_F(MojoRendererTest, SetCdm_NonExistCdmId) {
  Initialize();
  cdm_context_.set_cdm_id(base::UnguessableToken::Create());
  SetCdmAndExpect(false);
}

TEST_F(MojoRendererTest, SetCdm_ReleasedCdmId) {
  // The CdmContext set on |mock_renderer_|.
  CdmContext* mock_renderer_cdm_context = nullptr;

  Initialize();
  CreateCdm();
  EXPECT_CALL(*mock_renderer_, OnSetCdm(_, _))
      .WillOnce(DoAll(SaveArg<0>(&mock_renderer_cdm_context),
                      RunOnceCallback<1>(true)));
  SetCdmAndExpect(true);
  EXPECT_TRUE(mock_renderer_cdm_context);

  // Release the CDM.
  mojo_cdm_service_.reset();
  base::RunLoop().RunUntilIdle();

  // SetCdm() on |mock_renderer_| should not be called.
  SetCdmAndExpect(false);

  // The CDM should still be around since it's set on the |mock_renderer_|. It
  // should have a Decryptor since we use kClearKeyKeySystem.
  EXPECT_TRUE(mock_renderer_cdm_context->GetDecryptor());
}

TEST_F(MojoRendererTest, SetCdm_BeforeInitialize) {
  CreateCdm();
  EXPECT_CALL(*mock_renderer_, OnSetCdm(_, _))
      .WillOnce(RunOnceCallback<1>(true));
  SetCdmAndExpect(true);
}

TEST_F(MojoRendererTest, SetCdm_AfterInitializeAndConnectionError) {
  CreateCdm();
  Initialize();
  EXPECT_CALL(renderer_client_,
              OnError(HasStatusCode(PIPELINE_ERROR_DISCONNECTED)))
      .Times(1);
  ConnectionError();
  SetCdmAndExpect(false);
}

TEST_F(MojoRendererTest, SetCdm_AfterConnectionErrorAndBeforeInitialize) {
  CreateCdm();
  // Initialize() is not called so RendererClient::OnError() is not expected.
  ConnectionError();
  SetCdmAndExpect(false);
  InitializeAndExpect(PIPELINE_ERROR_INITIALIZATION_FAILED);
}

TEST_F(MojoRendererTest, SetCdm_BeforeInitializeAndConnectionError) {
  CreateCdm();
  EXPECT_CALL(*mock_renderer_, OnSetCdm(_, _))
      .WillOnce(RunOnceCallback<1>(true));
  SetCdmAndExpect(true);
  // Initialize() is not called so RendererClient::OnError() is not expected.
  ConnectionError();
  CreateAudioStream();
  InitializeAndExpect(PIPELINE_ERROR_INITIALIZATION_FAILED);
}

TEST_F(MojoRendererTest, StartPlayingFrom) {
  Initialize();
  Play();
}

TEST_F(MojoRendererTest, GetMediaTime) {
  Initialize();
  EXPECT_EQ(base::TimeDelta(), mojo_renderer_->GetMediaTime());

  constexpr base::TimeDelta kAdvanceTime = base::Milliseconds(500);
  const base::TimeDelta kStartTime = base::Milliseconds(kStartPlayingTimeInMs);

  // Media time should not advance since playback rate is 0.
  EXPECT_CALL(*mock_renderer_, SetPlaybackRate(0));
  EXPECT_CALL(*mock_renderer_, StartPlayingFrom(kStartTime));
  EXPECT_CALL(*mock_renderer_, GetMediaTime())
      .WillRepeatedly(Return(kStartTime));
  mojo_renderer_->SetPlaybackRate(0);
  mojo_renderer_->StartPlayingFrom(kStartTime);
  task_environment_.FastForwardBy(kAdvanceTime);
  EXPECT_EQ(kStartTime, mojo_renderer_->GetMediaTime());

  // Media time should now advance since playback rate is > 0.
  std::unique_ptr<base::ElapsedTimer> elapsed_timer(new base::ElapsedTimer);
  EXPECT_CALL(*mock_renderer_, SetPlaybackRate(1.0));
  EXPECT_CALL(*mock_renderer_, GetMediaTime())
      .WillRepeatedly(GetMediaTime(kStartTime, elapsed_timer.get()));
  mojo_renderer_->SetPlaybackRate(1.0);
  task_environment_.FastForwardBy(kAdvanceTime);
  EXPECT_GT(mojo_renderer_->GetMediaTime(), kStartTime);

  // Flushing should pause media-time updates.
  EXPECT_CALL(*mock_renderer_, OnFlush(_)).WillOnce(RunOnceClosure<0>());
  Flush();
  base::TimeDelta pause_time = mojo_renderer_->GetMediaTime();
  EXPECT_GT(pause_time, kStartTime);
  task_environment_.FastForwardBy(kAdvanceTime);
  EXPECT_EQ(pause_time, mojo_renderer_->GetMediaTime());
  Destroy();
}

// Media time interpolated by MojoRenderer should keep up with the remote
// renderer between periodic time updates at playback rates above 2x, rather
// than being clamped to the upper bound of the last time update.
TEST_F(MojoRendererTest, GetMediaTime_HighPlaybackRate) {
  Initialize();

  // Must match `kTimeUpdateInterval` in mojo_renderer_service.cc.
  constexpr base::TimeDelta kTimeUpdateInterval = base::Milliseconds(125);
  constexpr double kPlaybackRate = 4.0;
  const base::TimeDelta kStartTime = base::Milliseconds(kStartPlayingTimeInMs);

  // The remote renderer's media time advances at `kPlaybackRate`.
  base::ElapsedTimer elapsed_timer;
  auto remote_media_time = [&]() {
    return kStartTime + elapsed_timer.Elapsed() * kPlaybackRate;
  };
  EXPECT_CALL(*mock_renderer_, SetPlaybackRate(kPlaybackRate));
  EXPECT_CALL(*mock_renderer_, StartPlayingFrom(kStartTime));
  EXPECT_CALL(*mock_renderer_, GetMediaTime())
      .WillRepeatedly(remote_media_time);
  mojo_renderer_->SetPlaybackRate(kPlaybackRate);
  mojo_renderer_->StartPlayingFrom(kStartTime);

  // Wait for the first periodic time update.
  task_environment_.FastForwardBy(kTimeUpdateInterval);
  EXPECT_EQ(remote_media_time(), mojo_renderer_->GetMediaTime());

  // Sample the media time throughout the next few update intervals. At 4x,
  // more than `2 * kTimeUpdateInterval` of media time elapses within a single
  // update interval, so an upper bound that is not scaled by the playback rate
  // would stall the interpolated media time until the next time update.
  constexpr int kSamplesPerInterval = 5;
  for (int i = 0; i < 3 * kSamplesPerInterval; ++i) {
    task_environment_.FastForwardBy(kTimeUpdateInterval / kSamplesPerInterval);
    EXPECT_EQ(remote_media_time(), mojo_renderer_->GetMediaTime());
  }

  Destroy();
}

// Regression test for crbug.com/583180909: MojoRenderer::GetMediaTime() should
// coarsen interpolated media time to WallClockTimeSource::kCoarseResolution
// (100 us) so it cannot be used as a high-resolution clock.
TEST_F(MojoRendererTest, GetMediaTime_CoarsenedWhenPlaying) {
  Initialize();

  constexpr base::TimeDelta kTimeUpdateInterval = base::Milliseconds(125);
  base::ElapsedTimer elapsed_timer;
  EXPECT_CALL(*mock_renderer_, SetPlaybackRate(1.0));
  EXPECT_CALL(*mock_renderer_, StartPlayingFrom(base::TimeDelta()));
  EXPECT_CALL(*mock_renderer_, GetMediaTime()).WillRepeatedly([&]() {
    return elapsed_timer.Elapsed();
  });
  mojo_renderer_->SetPlaybackRate(1.0);
  mojo_renderer_->StartPlayingFrom(base::TimeDelta());

  // Advance to the first periodic OnTimeUpdate so the upper bound is extended
  // and client-side interpolation is active.
  task_environment_.FastForwardBy(kTimeUpdateInterval);
  EXPECT_EQ(kTimeUpdateInterval, mojo_renderer_->GetMediaTime());

  // Sub-100us advances must remain floored to the 100us boundary.
  task_environment_.FastForwardBy(base::Microseconds(1));
  EXPECT_EQ(kTimeUpdateInterval, mojo_renderer_->GetMediaTime());

  task_environment_.FastForwardBy(base::Microseconds(49));
  EXPECT_EQ(kTimeUpdateInterval, mojo_renderer_->GetMediaTime());

  task_environment_.FastForwardBy(base::Microseconds(49));
  EXPECT_EQ(kTimeUpdateInterval, mojo_renderer_->GetMediaTime());

  // Reaching +100us steps to the next coarse boundary.
  task_environment_.FastForwardBy(base::Microseconds(1));
  EXPECT_EQ(kTimeUpdateInterval + WallClockTimeSource::kCoarseResolution,
            mojo_renderer_->GetMediaTime());

  // +199us stays at +100us; +200us steps to +200us.
  task_environment_.FastForwardBy(base::Microseconds(99));
  EXPECT_EQ(kTimeUpdateInterval + WallClockTimeSource::kCoarseResolution,
            mojo_renderer_->GetMediaTime());

  task_environment_.FastForwardBy(base::Microseconds(1));
  EXPECT_EQ(kTimeUpdateInterval + WallClockTimeSource::kCoarseResolution * 2,
            mojo_renderer_->GetMediaTime());

  // Flushing at an unaligned timestamp (+250us) keeps the reported time
  // coarsened rather than leaking the exact stop timestamp.
  task_environment_.FastForwardBy(base::Microseconds(50));
  EXPECT_CALL(*mock_renderer_, OnFlush(_)).WillOnce(RunOnceClosure<0>());
  Flush();
  EXPECT_EQ(kTimeUpdateInterval + WallClockTimeSource::kCoarseResolution * 2,
            mojo_renderer_->GetMediaTime());

  Destroy();
}

TEST_F(MojoRendererTest, GetMediaTime_CoarseSeekOffset) {
  Initialize();

  // Seek / start playing from an unaligned timestamp (150 us).
  constexpr base::TimeDelta kTimeUpdateInterval = base::Milliseconds(125);
  constexpr base::TimeDelta kSeekTime = base::Microseconds(150);
  base::TimeDelta remote_time = kSeekTime;
  EXPECT_CALL(*mock_renderer_, SetPlaybackRate(1.0));
  EXPECT_CALL(*mock_renderer_, StartPlayingFrom(kSeekTime));
  EXPECT_CALL(*mock_renderer_, GetMediaTime()).WillRepeatedly([&]() {
    return remote_time;
  });
  mojo_renderer_->SetPlaybackRate(1.0);
  mojo_renderer_->StartPlayingFrom(kSeekTime);
  task_environment_.FastForwardBy(base::TimeDelta());

  // GetMediaTime() must not jump backwards below the StartPlayingFrom target.
  EXPECT_EQ(kSeekTime, mojo_renderer_->GetMediaTime());

  // Simulate startup buffering completing shortly before the first periodic
  // OnTimeUpdate (remote_time advanced by 10 us to 160 us), extending
  // upper_bound_ by 2 * kTimeUpdateInterval while still below the next 100 us
  // coarse boundary (200 us).
  remote_time = kSeekTime + base::Microseconds(10);
  task_environment_.FastForwardBy(kTimeUpdateInterval);
  EXPECT_EQ(kSeekTime, mojo_renderer_->GetMediaTime());

  // Elapsed 30 us (media time 190 us): still clamped to kSeekTime (150 us).
  task_environment_.FastForwardBy(base::Microseconds(30));
  EXPECT_EQ(kSeekTime, mojo_renderer_->GetMediaTime());

  // Elapsed 40 us (media time 200 us): reaches the next 100 us boundary.
  task_environment_.FastForwardBy(base::Microseconds(10));
  EXPECT_EQ(base::Microseconds(200), mojo_renderer_->GetMediaTime());

  // Elapsed 139 us (media time 299 us): stays at 200 us.
  task_environment_.FastForwardBy(base::Microseconds(99));
  EXPECT_EQ(base::Microseconds(200), mojo_renderer_->GetMediaTime());

  // Elapsed 140 us (media time 300 us): steps to 300 us.
  task_environment_.FastForwardBy(base::Microseconds(1));
  EXPECT_EQ(base::Microseconds(300), mojo_renderer_->GetMediaTime());

  // Pausing at 350 us keeps the paused timestamp coarsened to 300 us.
  task_environment_.FastForwardBy(base::Microseconds(50));
  EXPECT_CALL(*mock_renderer_, SetPlaybackRate(0.0));
  mojo_renderer_->SetPlaybackRate(0.0);
  EXPECT_EQ(base::Microseconds(300), mojo_renderer_->GetMediaTime());

  Destroy();
}

TEST_F(MojoRendererTest, GetMediaTime_CoarseKillSwitch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kCoarseWallClockTimeSource);

  Initialize();

  constexpr base::TimeDelta kTimeUpdateInterval = base::Milliseconds(125);
  base::ElapsedTimer elapsed_timer;
  EXPECT_CALL(*mock_renderer_, SetPlaybackRate(1.0));
  EXPECT_CALL(*mock_renderer_, StartPlayingFrom(base::TimeDelta()));
  EXPECT_CALL(*mock_renderer_, GetMediaTime()).WillRepeatedly([&]() {
    return elapsed_timer.Elapsed();
  });
  mojo_renderer_->SetPlaybackRate(1.0);
  mojo_renderer_->StartPlayingFrom(base::TimeDelta());

  task_environment_.FastForwardBy(kTimeUpdateInterval);
  task_environment_.FastForwardBy(base::Microseconds(50));
  EXPECT_EQ(kTimeUpdateInterval + base::Microseconds(50),
            mojo_renderer_->GetMediaTime());

  Destroy();
}

TEST_F(MojoRendererTest, OnBufferingStateChange) {
  Initialize();
  Play();

  EXPECT_CALL(renderer_client_,
              OnBufferingStateChange(BUFFERING_HAVE_ENOUGH,
                                     BUFFERING_CHANGE_REASON_UNKNOWN))
      .Times(1);
  remote_renderer_client_->OnBufferingStateChange(
      BUFFERING_HAVE_ENOUGH, BUFFERING_CHANGE_REASON_UNKNOWN);

  EXPECT_CALL(renderer_client_,
              OnBufferingStateChange(BUFFERING_HAVE_NOTHING, DECODER_UNDERFLOW))
      .Times(1);
  remote_renderer_client_->OnBufferingStateChange(BUFFERING_HAVE_NOTHING,
                                                  DECODER_UNDERFLOW);

  base::RunLoop().RunUntilIdle();
}

TEST_F(MojoRendererTest, OnEnded) {
  Initialize();
  Play();

  EXPECT_CALL(renderer_client_, OnEnded()).Times(1);
  remote_renderer_client_->OnEnded();
  base::RunLoop().RunUntilIdle();
}

// TODO(xhwang): Add tests for all RendererClient methods.

TEST_F(MojoRendererTest, Destroy_PendingInitialize) {
  CreateAudioStream();
  EXPECT_CALL(*mock_renderer_, OnInitialize(_, _, _))
      .WillRepeatedly(
          base::test::RunOnceCallbackRepeatedly<2>(PIPELINE_ERROR_ABORT));
  EXPECT_CALL(*this, OnInitialized(
                         HasStatusCode(PIPELINE_ERROR_INITIALIZATION_FAILED)));
  mojo_renderer_->Initialize(
      &demuxer_, &renderer_client_,
      base::BindOnce(&MojoRendererTest::OnInitialized, base::Unretained(this)));
  Destroy();
}

TEST_F(MojoRendererTest, Destroy_PendingFlush) {
  EXPECT_CALL(*mock_renderer_, OnSetCdm(_, _))
      .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<1>(true));
  EXPECT_CALL(*this, OnCdmAttached(false));
  mojo_renderer_->SetCdm(
      &cdm_context_,
      base::BindOnce(&MojoRendererTest::OnCdmAttached, base::Unretained(this)));
  Destroy();
}

TEST_F(MojoRendererTest, Destroy_PendingSetCdm) {
  Initialize();

  EXPECT_CALL(*mock_renderer_, OnFlush(_)).WillRepeatedly(RunOnceClosure<0>());
  EXPECT_CALL(*this, OnFlushed());
  mojo_renderer_->Flush(
      base::BindOnce(&MojoRendererTest::OnFlushed, base::Unretained(this)));
  Destroy();
}

TEST_F(MojoRendererTest, ErrorDuringPlayback) {
  Initialize();

  EXPECT_CALL(renderer_client_, OnError(HasStatusCode(PIPELINE_ERROR_DECODE)))
      .Times(1);

  Play();
  remote_renderer_client_->OnError(PIPELINE_ERROR_DECODE);
  base::RunLoop().RunUntilIdle();

  EXPECT_CALL(*mock_renderer_, SetPlaybackRate(0.0)).Times(1);
  mojo_renderer_->SetPlaybackRate(0.0);
  Flush();
}

TEST_F(MojoRendererTest, ErrorBeforeFlush) {
  Initialize();
  Play();

  EXPECT_CALL(renderer_client_, OnError(HasStatusCode(PIPELINE_ERROR_DECODE)))
      .Times(1);
  remote_renderer_client_->OnError(PIPELINE_ERROR_DECODE);
  Flush();
}

TEST_F(MojoRendererTest, ErrorDuringFlush) {
  Initialize();
  Play();

  EXPECT_CALL(renderer_client_, OnError(HasStatusCode(PIPELINE_ERROR_DECODE)))
      .Times(1);
  EXPECT_CALL(*mock_renderer_, OnFlush(_))
      .WillOnce(DoAll(
          [&]() { remote_renderer_client_->OnError(PIPELINE_ERROR_DECODE); },
          RunOnceClosure<0>()));
  Flush();
}

TEST_F(MojoRendererTest, OnTracksChanged) {
  Initialize();
  Play();

  // Create a second audio stream to switch to.
  std::unique_ptr<StrictMock<MockDemuxerStream>> audio_stream_2 =
      CreateStream(DemuxerStream::AUDIO);
  audio_stream_2->set_audio_decoder_config(TestAudioConfig::Normal());
  EXPECT_CALL(*audio_stream_2, ManagesTrackSwitchesInternally())
      .WillOnce(Return(false));

  // Switching to a new stream that does not manage track switches internally
  // should flush and restart playback at the current media time.
  EXPECT_CALL(*mock_renderer_, OnFlush(_)).WillOnce(RunOnceClosure<0>());
  EXPECT_CALL(*mock_renderer_, StartPlayingFrom(_)).Times(1);

  bool track_change_completed = false;
  mojo_renderer_->OnTracksChanged(
      DemuxerStream::AUDIO, audio_stream_2.get(),
      base::BindOnce([](bool* completed) { *completed = true; },
                     &track_change_completed));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(track_change_completed);

  // Switching between active streams where the stream manages track switches
  // internally (e.g., HLS/MSE) should complete immediately without flushing.
  EXPECT_CALL(*audio_stream_, ManagesTrackSwitchesInternally())
      .WillOnce(Return(true));
  track_change_completed = false;
  mojo_renderer_->OnTracksChanged(
      DemuxerStream::AUDIO, audio_stream_.get(),
      base::BindOnce([](bool* completed) { *completed = true; },
                     &track_change_completed));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(track_change_completed);

  // Disabling the track (nullptr) should complete immediately without flushing.
  track_change_completed = false;
  mojo_renderer_->OnTracksChanged(
      DemuxerStream::AUDIO, nullptr,
      base::BindOnce([](bool* completed) { *completed = true; },
                     &track_change_completed));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(track_change_completed);
}

TEST_F(MojoRendererTest, OnTracksChanged_AfterDemuxerStreamConnectionError) {
  CreateAudioStream();
  CreateVideoStream();

  mojo::PendingRemote<mojom::Renderer> remote;
  FakeMojomRenderer fake_renderer(remote.InitWithNewPipeAndPassReceiver());
  auto renderer = std::make_unique<MojoRenderer>(
      task_environment_.GetMainThreadTaskRunner(), nullptr, nullptr,
      std::move(remote));

  EXPECT_CALL(*this, OnInitialized(HasStatusCode(PIPELINE_OK)));
  renderer->Initialize(
      &demuxer_, &renderer_client_,
      base::BindOnce(&MojoRendererTest::OnInitialized, base::Unretained(this)));
  base::RunLoop().RunUntilIdle();

  fake_renderer.CloseStream(0);
  base::RunLoop().RunUntilIdle();

  std::unique_ptr<StrictMock<MockDemuxerStream>> audio_stream_2 =
      CreateStream(DemuxerStream::AUDIO);
  audio_stream_2->set_audio_decoder_config(TestAudioConfig::Normal());
  bool track_change_completed = false;
  renderer->OnTracksChanged(
      DemuxerStream::AUDIO, audio_stream_2.get(),
      base::BindOnce([](bool* completed) { *completed = true; },
                     &track_change_completed));
  EXPECT_TRUE(track_change_completed);

  std::unique_ptr<StrictMock<MockDemuxerStream>> video_stream_2 =
      CreateStream(DemuxerStream::VIDEO);
  video_stream_2->set_video_decoder_config(TestVideoConfig::Normal());
  EXPECT_CALL(*video_stream_2, ManagesTrackSwitchesInternally())
      .WillOnce(Return(false));

  track_change_completed = false;
  renderer->OnTracksChanged(
      DemuxerStream::VIDEO, video_stream_2.get(),
      base::BindOnce([](bool* completed) { *completed = true; },
                     &track_change_completed));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(track_change_completed);
  EXPECT_EQ(fake_renderer.start_playing_from_count(), 1);

  renderer.reset();
  base::RunLoop().RunUntilIdle();
}

TEST_F(MojoRendererTest,
       OnFlushedForTrackChange_AfterDemuxerStreamConnectionError) {
  CreateAudioStream();

  mojo::PendingRemote<mojom::Renderer> remote;
  FakeMojomRenderer fake_renderer(remote.InitWithNewPipeAndPassReceiver(),
                                  /*hold_flush=*/true);
  auto renderer = std::make_unique<MojoRenderer>(
      task_environment_.GetMainThreadTaskRunner(), nullptr, nullptr,
      std::move(remote));

  EXPECT_CALL(*this, OnInitialized(HasStatusCode(PIPELINE_OK)));
  renderer->Initialize(
      &demuxer_, &renderer_client_,
      base::BindOnce(&MojoRendererTest::OnInitialized, base::Unretained(this)));
  base::RunLoop().RunUntilIdle();

  std::unique_ptr<StrictMock<MockDemuxerStream>> audio_stream_2 =
      CreateStream(DemuxerStream::AUDIO);
  audio_stream_2->set_audio_decoder_config(TestAudioConfig::Normal());
  EXPECT_CALL(*audio_stream_2, ManagesTrackSwitchesInternally())
      .WillOnce(Return(false));

  bool track_change_completed = false;
  renderer->OnTracksChanged(
      DemuxerStream::AUDIO, audio_stream_2.get(),
      base::BindOnce([](bool* completed) { *completed = true; },
                     &track_change_completed));
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(fake_renderer.has_pending_flush());
  EXPECT_FALSE(track_change_completed);

  fake_renderer.CloseStream(0);
  base::RunLoop().RunUntilIdle();

  fake_renderer.CompleteFlush();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(track_change_completed);

  renderer.reset();
  base::RunLoop().RunUntilIdle();
}

TEST_F(MojoRendererTest, Destroy_PendingTrackChange) {
  Initialize();
  Play();

  std::unique_ptr<StrictMock<MockDemuxerStream>> audio_stream_2 =
      CreateStream(DemuxerStream::AUDIO);
  audio_stream_2->set_audio_decoder_config(TestAudioConfig::Normal());
  EXPECT_CALL(*audio_stream_2, ManagesTrackSwitchesInternally())
      .WillOnce(Return(false));

  base::OnceClosure flush_cb;
  EXPECT_CALL(*mock_renderer_, OnFlush(_)).WillOnce([&](base::OnceClosure& cb) {
    flush_cb = std::move(cb);
  });

  bool track_change_completed = false;
  mojo_renderer_->OnTracksChanged(
      DemuxerStream::AUDIO, audio_stream_2.get(),
      base::BindOnce([](bool* completed) { *completed = true; },
                     &track_change_completed));
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(flush_cb);
  EXPECT_FALSE(track_change_completed);

  Destroy();
  EXPECT_TRUE(track_change_completed);
}

TEST_F(MojoRendererTest, OnTracksChanged_AfterErrorAndDestroy) {
  Initialize();
  Play();

  EXPECT_CALL(renderer_client_, OnError(HasStatusCode(PIPELINE_ERROR_DECODE)))
      .Times(1);
  remote_renderer_client_->OnError(PIPELINE_ERROR_DECODE);
  base::RunLoop().RunUntilIdle();

  std::unique_ptr<StrictMock<MockDemuxerStream>> audio_stream_2 =
      CreateStream(DemuxerStream::AUDIO);
  audio_stream_2->set_audio_decoder_config(TestAudioConfig::Normal());

  bool track_change_completed = false;
  mojo_renderer_->OnTracksChanged(
      DemuxerStream::AUDIO, audio_stream_2.get(),
      base::BindOnce([](bool* completed) { *completed = true; },
                     &track_change_completed));
  EXPECT_TRUE(track_change_completed);

  Destroy();
}

}  // namespace media
