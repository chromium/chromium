// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/devtools_media_encoding_service/devtools_media_encoding_service_impl.h"

#include <algorithm>
#include <string_view>
#include <vector>

#include "base/run_loop.h"
#include "base/time/time.h"
#include "content/public/test/browser_task_environment.h"
#include "content/services/devtools_media_encoding_service/public/mojom/devtools_media_encoding_service.mojom.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/test_helpers.h"
#include "media/base/video_frame.h"
#include "media/media_buildflags.h"
#include "media/mojo/common/media_type_converters.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"

namespace content {

class DummyClient : public devtools_media_encoding_service::mojom::
                        DevToolsMediaEncodingServiceClient {
 public:
  DummyClient(
      mojo::PendingReceiver<devtools_media_encoding_service::mojom::
                                DevToolsMediaEncodingServiceClient> receiver)
      : receiver_(this, std::move(receiver)) {}

  void OnData(const std::vector<uint8_t>& data) override {
    data_received_ += data.size();
    raw_data_.insert(raw_data_.end(), data.begin(), data.end());
  }

  void OnEncodedVideoFrame(const std::vector<uint8_t>& data,
                           bool key_frame,
                           base::TimeDelta timestamp) override {
    encoded_frames_.push_back({data, key_frame, timestamp});
  }

  void OnClosed() override {
    is_closed_ = true;
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void WaitUntilClosed() {
    if (is_closed_) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  bool ContainsBox(std::string_view box_type) const {
    if (raw_data_.size() < 4) {
      return false;
    }
    std::string_view str(reinterpret_cast<const char*>(raw_data_.data()),
                         raw_data_.size());
    return str.find(box_type) != std::string_view::npos;
  }

  // Whether the data starts with the EBML header of a WebM file.
  bool IsWebm() const {
    static constexpr uint8_t kEbmlMagic[] = {0x1A, 0x45, 0xDF, 0xA3};
    return std::ranges::starts_with(raw_data_, kEbmlMagic) &&
           ContainsBox("webm");
  }

  // Whether the data has a WebM Cluster element, which holds the frames.
  bool ContainsCluster() const {
    static constexpr uint8_t kClusterId[] = {0x1F, 0x43, 0xB6, 0x75};
    return !std::ranges::search(raw_data_, kClusterId).empty();
  }

  struct EncodedFrame {
    std::vector<uint8_t> data;
    bool key_frame = false;
    base::TimeDelta timestamp;
  };

  size_t data_received() const { return data_received_; }
  bool is_closed() const { return is_closed_; }
  const std::vector<EncodedFrame>& encoded_frames() const {
    return encoded_frames_;
  }

 private:
  mojo::Receiver<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingServiceClient>
      receiver_;
  size_t data_received_ = 0;
  bool is_closed_ = false;
  std::vector<uint8_t> raw_data_;
  std::vector<EncodedFrame> encoded_frames_;
  base::OnceClosure quit_closure_;
};

class DevToolsMediaEncodingServiceImplTest : public testing::Test {
 public:
  DevToolsMediaEncodingServiceImplTest() = default;

 protected:
  devtools_media_encoding_service::mojom::RecordingOptionsPtr MakeOptions(
      devtools_media_encoding_service::mojom::Output output =
          devtools_media_encoding_service::mojom::Output::kMp4,
      uint32_t frame_rate = 30,
      bool record_audio = false,
      devtools_media_encoding_service::mojom::LatencyMode latency_mode =
          devtools_media_encoding_service::mojom::LatencyMode::kRealtime,
      uint32_t keyframe_interval = 0) {
    auto options =
        devtools_media_encoding_service::mojom::RecordingOptions::New();
    options->output = output;
    options->frame_rate = frame_rate;
    options->record_audio = record_audio;
    options->latency_mode = latency_mode;
    options->keyframe_interval = keyframe_interval;
    return options;
  }

  BrowserTaskEnvironment task_environment_;
};

#if BUILDFLAG(ENABLE_LIBAOM)

TEST_F(DevToolsMediaEncodingServiceImplTest, StartAndStopRecording) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(client_remote.Unbind(), MakeOptions());
  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
}

TEST_F(DevToolsMediaEncodingServiceImplTest, StartRecordingWhileActive_Rejects) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingServiceClient>
      client_remote1;
  DummyClient client1(client_remote1.BindNewPipeAndPassReceiver());

  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingServiceClient>
      client_remote2;
  DummyClient client2(client_remote2.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(client_remote1.Unbind(), MakeOptions());

  mojo::test::BadMessageObserver bad_message_observer;
  server_remote->StartRecording(client_remote2.Unbind(), MakeOptions());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Recording is already active");
}

TEST_F(DevToolsMediaEncodingServiceImplTest, RecordVideoFrame) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(client_remote.Unbind(), MakeOptions());

  gfx::Size size(800, 600);
  base::TimeTicks timestamp = base::TimeTicks::Now();

  for (int i = 0; i < 5; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(size);
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_GT(client.data_received(), 0u);
  EXPECT_TRUE(client.ContainsBox("ftyp"));
  EXPECT_TRUE(client.ContainsBox("mdat"));
  EXPECT_TRUE(client.ContainsBox("moov"));
}

TEST_F(DevToolsMediaEncodingServiceImplTest,
       RecordMultiSecondVideoWithPeriodicFragmentFlush) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(client_remote.Unbind(), MakeOptions());

  gfx::Size size(800, 600);
  base::TimeTicks timestamp = base::TimeTicks::Now();

  // Send 100 frames spanning > 3 seconds (33ms each) with 30fps.
  // At 60-frame keyframe interval and 2-second max_data_output_interval, this
  // triggers periodic fragment flushes during recording, which enters
  // live_mode_.
  for (int i = 0; i < 100; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(size);
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_GT(client.data_received(), 0u);
  EXPECT_TRUE(client.ContainsBox("ftyp"));
  EXPECT_TRUE(client.ContainsBox("mdat"));
  EXPECT_TRUE(client.ContainsBox("moov"));
}

TEST_F(DevToolsMediaEncodingServiceImplTest,
       DestroyServerDuringActiveRecording) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  auto server = std::make_unique<DevToolsMediaEncodingServiceImpl>(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(client_remote.Unbind(), MakeOptions());

  gfx::Size size(800, 600);
  base::TimeTicks timestamp = base::TimeTicks::Now();

  for (int i = 0; i < 100; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(size);
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  // Allow frames to be encoded and intermediate fragment flushes to occur.
  task_environment_.RunUntilIdle();

  // Destroying the server directly during active recording tests destructor
  // teardown.
  server.reset();
  task_environment_.RunUntilIdle();

  EXPECT_GT(client.data_received(), 0u);
  EXPECT_TRUE(client.ContainsBox("ftyp"));
  EXPECT_TRUE(client.ContainsBox("mdat"));
  EXPECT_TRUE(client.ContainsBox("moov"));
}

TEST_F(DevToolsMediaEncodingServiceImplTest,
       DestroyServerDuringShortActiveRecording) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  auto server = std::make_unique<DevToolsMediaEncodingServiceImpl>(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(client_remote.Unbind(), MakeOptions());

  gfx::Size size(800, 600);
  base::TimeTicks timestamp = base::TimeTicks::Now();

  for (int i = 0; i < 5; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(size);
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  // Allow frames to be encoded and buffered without triggering intermediate
  // fragment flushes.
  task_environment_.RunUntilIdle();

  // Destroying the server directly during active recording tests destructor
  // teardown when no prior fragment flush has occurred.
  server.reset();
  task_environment_.RunUntilIdle();

  EXPECT_GT(client.data_received(), 0u);
  EXPECT_TRUE(client.ContainsBox("ftyp"));
  EXPECT_TRUE(client.ContainsBox("mdat"));
  EXPECT_TRUE(client.ContainsBox("moov"));
}

TEST_F(DevToolsMediaEncodingServiceImplTest, RecordAudioBuffer) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(devtools_media_encoding_service::mojom::Output::kMp4, 30,
                  true));

  for (int i = 0; i < 5; ++i) {
    auto buffer = media::MakeAudioBuffer<float>(
        media::kSampleFormatF32, media::CHANNEL_LAYOUT_STEREO, 2, 48000, 0.0f,
        0.0f, 480,
        base::TimeTicks::Now() - base::TimeTicks() +
            base::Milliseconds(i * 10));
    server_remote->RecordAudioBuffer(media::mojom::AudioBuffer::From(*buffer));
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_GT(client.data_received(), 0u);
  EXPECT_TRUE(client.ContainsBox("ftyp"));
  EXPECT_TRUE(client.ContainsBox("mdat"));
  EXPECT_TRUE(client.ContainsBox("moov"));
}

TEST_F(DevToolsMediaEncodingServiceImplTest, RecordVideoAndAudio) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(devtools_media_encoding_service::mojom::Output::kMp4, 30,
                  true));

  gfx::Size size(800, 600);
  base::TimeTicks timestamp = base::TimeTicks::Now();

  for (int i = 0; i < 5; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(size);
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);

    auto buffer = media::MakeAudioBuffer<float>(
        media::kSampleFormatF32, media::CHANNEL_LAYOUT_STEREO, 2, 48000, 0.0f,
        0.0f, 480, timestamp - base::TimeTicks() + base::Milliseconds(i * 10));
    server_remote->RecordAudioBuffer(media::mojom::AudioBuffer::From(*buffer));
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_GT(client.data_received(), 0u);
  EXPECT_TRUE(client.ContainsBox("ftyp"));
  EXPECT_TRUE(client.ContainsBox("mdat"));
  EXPECT_TRUE(client.ContainsBox("moov"));
}

TEST_F(DevToolsMediaEncodingServiceImplTest, ChangeVideoSurfaceSize) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(client_remote.Unbind(), MakeOptions());

  base::TimeTicks timestamp = base::TimeTicks::Now();

  for (int i = 0; i < 3; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(800, 600));
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  // Change size to trigger flush
  for (int i = 3; i < 6; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(400, 300));
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_GT(client.data_received(), 0u);
  EXPECT_TRUE(client.ContainsBox("ftyp"));
  EXPECT_TRUE(client.ContainsBox("mdat"));
  EXPECT_TRUE(client.ContainsBox("moov"));
}

TEST_F(DevToolsMediaEncodingServiceImplTest, StartRecordingEncodedFrames) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(
          devtools_media_encoding_service::mojom::Output::kEncodedFrames, 60,
          false, devtools_media_encoding_service::mojom::LatencyMode::kQuality,
          60));

  for (int i = 0; i < 3; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(320, 240));
    frame->set_timestamp(base::Milliseconds(i * 16));
    server_remote->RecordVideoFrame(frame);
  }
  for (int i = 3; i < 5; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(160, 120));
    frame->set_timestamp(base::Milliseconds(i * 16));
    server_remote->RecordVideoFrame(frame);
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_EQ(client.data_received(), 0u);
  ASSERT_EQ(client.encoded_frames().size(), 5u);
  EXPECT_TRUE(client.encoded_frames()[0].key_frame);
  EXPECT_FALSE(client.encoded_frames()[1].key_frame);
  EXPECT_TRUE(client.encoded_frames()[3].key_frame);
  for (int i = 0; i < 5; ++i) {
    EXPECT_FALSE(client.encoded_frames()[i].data.empty());
    EXPECT_EQ(client.encoded_frames()[i].timestamp, base::Milliseconds(i * 16));
  }
}

TEST_F(DevToolsMediaEncodingServiceImplTest,
       StartRecordingEncodedFramesWithAudio_Rejects) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  mojo::test::BadMessageObserver bad_message_observer;
  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(
          devtools_media_encoding_service::mojom::Output::kEncodedFrames, 60,
          true, devtools_media_encoding_service::mojom::LatencyMode::kQuality,
          60));

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Audio is not supported with kEncodedFrames");
}

#else

TEST_F(DevToolsMediaEncodingServiceImplTest, VideoEncodingNotSupported) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  mojo::test::BadMessageObserver bad_message_observer;
  server_remote->StartRecording(client_remote.Unbind(), MakeOptions());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Video encoding is not supported");
}

#endif

#if BUILDFLAG(ENABLE_LIBVPX)

TEST_F(DevToolsMediaEncodingServiceImplTest, RecordWebmVideoFrame) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(devtools_media_encoding_service::mojom::Output::kWebm));

  base::TimeTicks timestamp = base::TimeTicks::Now();
  for (int i = 0; i < 5; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(800, 600));
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_TRUE(client.encoded_frames().empty());
  EXPECT_TRUE(client.IsWebm());
  EXPECT_TRUE(client.ContainsBox("V_VP9"));
  EXPECT_FALSE(client.ContainsBox("A_OPUS"));
  EXPECT_FALSE(client.ContainsBox("ftyp"));
}

TEST_F(DevToolsMediaEncodingServiceImplTest, RecordWebmVideoAndAudio) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(devtools_media_encoding_service::mojom::Output::kWebm, 30,
                  true));

  base::TimeTicks timestamp = base::TimeTicks::Now();
  for (int i = 0; i < 5; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(800, 600));
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);

    auto buffer = media::MakeAudioBuffer<float>(
        media::kSampleFormatF32, media::CHANNEL_LAYOUT_STEREO, 2, 48000, 0.0f,
        0.0f, 480, timestamp - base::TimeTicks() + base::Milliseconds(i * 10));
    server_remote->RecordAudioBuffer(media::mojom::AudioBuffer::From(*buffer));
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_TRUE(client.IsWebm());
  EXPECT_TRUE(client.ContainsBox("V_VP9"));
  EXPECT_TRUE(client.ContainsBox("A_OPUS"));
}

// WebmMuxer holds the video until it has an audio frame. Checks that the video
// is still recorded when audio was requested and none arrived.
TEST_F(DevToolsMediaEncodingServiceImplTest,
       RecordWebmWithAudioThatNeverArrives) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(devtools_media_encoding_service::mojom::Output::kWebm, 30,
                  true));

  base::TimeTicks timestamp = base::TimeTicks::Now();
  for (int i = 0; i < 5; ++i) {
    auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(800, 600));
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_TRUE(client.IsWebm());
  EXPECT_TRUE(client.ContainsBox("V_VP9"));
  EXPECT_TRUE(client.ContainsBox("A_OPUS"));
  // The data has the frames, and not only the headers.
  EXPECT_TRUE(client.ContainsCluster());
}

TEST_F(DevToolsMediaEncodingServiceImplTest, ChangeWebmVideoSurfaceSize) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(devtools_media_encoding_service::mojom::Output::kWebm));

  base::TimeTicks timestamp = base::TimeTicks::Now();
  for (int i = 0; i < 6; ++i) {
    // The size changes after the third frame, which recreates the encoder.
    auto frame = media::VideoFrame::CreateBlackFrame(
        i < 3 ? gfx::Size(800, 600) : gfx::Size(400, 300));
    frame->set_timestamp(timestamp - base::TimeTicks() +
                         base::Milliseconds(i * 33));
    server_remote->RecordVideoFrame(frame);
  }

  server_remote->StopRecording();

  client.WaitUntilClosed();
  EXPECT_TRUE(client.is_closed());
  EXPECT_TRUE(client.IsWebm());
  EXPECT_TRUE(client.ContainsBox("V_VP9"));
}

#else

TEST_F(DevToolsMediaEncodingServiceImplTest, WebmEncodingNotSupported) {
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      server_remote;
  DevToolsMediaEncodingServiceImpl server(
      server_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<devtools_media_encoding_service::mojom::
                   DevToolsMediaEncodingServiceClient>
      client_remote;
  DummyClient client(client_remote.BindNewPipeAndPassReceiver());

  mojo::test::BadMessageObserver bad_message_observer;
  server_remote->StartRecording(
      client_remote.Unbind(),
      MakeOptions(devtools_media_encoding_service::mojom::Output::kWebm));

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Video encoding is not supported");
}

#endif  // BUILDFLAG(ENABLE_LIBVPX)

}  // namespace content
