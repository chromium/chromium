// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/win/media_foundation_audio_decoder.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/circular_deque.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/win/scoped_com_initializer.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_codecs.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/channel_layout.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decoder_status.h"
#include "media/base/encryption_scheme.h"
#include "media/base/media_switches.h"
#include "media/base/sample_format.h"
#include "media/base/timestamp_constants.h"
#include "media/base/win/mf_initializer.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {
namespace {

constexpr int kSampleRate = 48000;
constexpr int kChannels = 2;
constexpr uint32_t kOutputFrames = 1024;

// Valid 48kHz stereo xHE-AAC AudioSpecificConfig (matching AACTest.XHE_AAC).
constexpr auto kXheAacExtraData = std::to_array<uint8_t>(
    {0xf9, 0x46, 0x43, 0x22, 0x2c, 0xc0, 0x4c, 0x00, 0x85, 0xa0, 0x01, 0x13,
     0x84, 0x00, 0x20, 0x00, 0x02, 0x50, 0x01, 0x19, 0x72, 0xc0, 0x00});

// AAC-LC (AOT 2) AudioSpecificConfig (not valid USAC).
constexpr auto kAacLcAsc = std::to_array<uint8_t>({0x12, 0x10});

// 48kHz stereo USAC ASC with ID_EXT_ELE_AUDIOPREROLL placed at element index 1.
constexpr auto kPreRollAtIndex1Asc = std::to_array<uint8_t>({
    0xf9, 0x46, 0x43, 0x62, 0x24, 0x1f, 0x93, 0xcc, 0xc0,
    0xc0, 0x08, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
    0x00, 0x27, 0xe4, 0x11, 0x9b, 0x2c, 0x00,
});

// Non-SBR 48kHz stereo USAC ASC carrying a 6-band ID_EXT_ELE_UNI_DRC block.
constexpr auto kInvalidUniDrcAsc = std::to_array<uint8_t>({
    0xf9, 0x46, 0x43, 0x22, 0x2c, 0xc0, 0xd3, 0x80, 0x01, 0x00, 0x10, 0x40,
    0x80, 0xd0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
});

// Malformed AudioPreRoll access unit: independency=1, extPayloadPresent=1,
// useDefaultLength=1 (invalid).
constexpr auto kBadPreRollAu = std::to_array<uint8_t>({0xe0, 0x00});

// USAC access unit with an in-band AudioPreRoll switching to a different valid
// 48kHz stereo UsacConfig (from media/test/data/noise-xhe-aac.mp4).
constexpr auto kInBandValid48kHzSwitchAu = std::to_array<uint8_t>({
    0xc3, 0x1e, 0xe3, 0x62, 0x2c, 0xc0, 0x41, 0xf9, 0x3c,
    0xc0, 0x08, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
    0x00, 0x27, 0xe4, 0x11, 0x9b, 0x2c, 0x00, 0x00,
});

// USAC access unit with an in-band AudioPreRoll switching to 48kHz mono.
constexpr auto kInBandMono48kHzSwitchAu =
    std::to_array<uint8_t>({0xc0, 0xca, 0x32, 0x11, 0xcc, 0x00, 0x00, 0x00});

// USAC access unit with an in-band AudioPreRoll switching to 44.1kHz stereo.
constexpr auto kInBandRate44kHzSwitchAu = std::to_array<uint8_t>({
    0xc3, 0xbf, 0x84, 0x62, 0x2c, 0xc0, 0x51, 0x54, 0x28, 0x66, 0xc0,
    0x0a, 0xe4, 0x00, 0x04, 0x5a, 0x00, 0x11, 0x38, 0x40, 0x02, 0x00,
    0x00, 0x28, 0x12, 0x11, 0x9b, 0x2c, 0x00, 0x00, 0x00,
});

// USAC access unit with an in-band AudioPreRoll carrying kInvalidUniDrcAsc's
// invalid 6-band non-SBR uniDrcConfig.
constexpr auto kInBandInvalidUniDrcSwitchAu = std::to_array<uint8_t>({
    0xc2, 0xfe, 0xc3, 0x22, 0x2c, 0xc0, 0xd3, 0x80, 0x01,
    0x00, 0x10, 0x40, 0x80, 0xd0, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
});

class FakeAudioMFTransform
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMFTransform> {
 public:
  enum class OutputAction {
    kNeedMoreInput,
    kOutputFrame,
    kStreamChange,
    kError,
  };

  explicit FakeAudioMFTransform(bool* destroyed_flag = nullptr)
      : destroyed_flag_(destroyed_flag) {}

  ~FakeAudioMFTransform() override {
    if (destroyed_flag_) {
      *destroyed_flag_ = true;
    }
  }

  // IMFTransform implementation.
  STDMETHODIMP GetStreamLimits(DWORD* input_minimum,
                               DWORD* input_maximum,
                               DWORD* output_minimum,
                               DWORD* output_maximum) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetStreamCount(DWORD* input_streams,
                              DWORD* output_streams) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetStreamIDs(DWORD input_ids_size,
                            DWORD* input_ids,
                            DWORD output_ids_size,
                            DWORD* output_ids) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetInputStreamInfo(DWORD input_stream_id,
                                  MFT_INPUT_STREAM_INFO* stream_info) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetOutputStreamInfo(
      DWORD output_stream_id,
      MFT_OUTPUT_STREAM_INFO* stream_info) override {
    stream_info->dwFlags = 0;
    stream_info->cbSize = kOutputFrames * kChannels * sizeof(float);
    stream_info->cbAlignment = 0;
    return S_OK;
  }
  STDMETHODIMP GetAttributes(IMFAttributes** attributes) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetInputStreamAttributes(DWORD input_stream_id,
                                        IMFAttributes** attributes) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetOutputStreamAttributes(DWORD output_stream_id,
                                         IMFAttributes** attributes) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP DeleteInputStream(DWORD stream_id) override { return E_NOTIMPL; }
  STDMETHODIMP AddInputStreams(DWORD streams_count,
                               DWORD* stream_ids) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetInputAvailableType(DWORD input_stream_index,
                                     DWORD type_index,
                                     IMFMediaType** type) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetOutputAvailableType(DWORD output_stream_index,
                                      DWORD type_index,
                                      IMFMediaType** type) override {
    if (type_index > 0) {
      return MF_E_NO_MORE_TYPES;
    }

    Microsoft::WRL::ComPtr<IMFMediaType> media_type;
    HRESULT hr = MFCreateMediaType(&media_type);
    if (FAILED(hr)) {
      return hr;
    }

    const UINT32 block_align = kChannels * sizeof(float);
    if (FAILED(media_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
        FAILED(media_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float)) ||
        FAILED(media_type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, kChannels)) ||
        FAILED(media_type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,
                                     kSampleRate)) ||
        FAILED(media_type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32)) ||
        FAILED(
            media_type->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, block_align)) ||
        FAILED(media_type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
                                     kSampleRate * block_align))) {
      return E_FAIL;
    }

    *type = media_type.Detach();
    return S_OK;
  }
  STDMETHODIMP SetInputType(DWORD input_stream_index,
                            IMFMediaType* type,
                            DWORD flags) override {
    return S_OK;
  }
  STDMETHODIMP SetOutputType(DWORD output_stream_index,
                             IMFMediaType* type,
                             DWORD flags) override {
    ++set_output_type_count;
    return set_output_type_hr;
  }
  STDMETHODIMP GetInputCurrentType(DWORD input_stream_index,
                                   IMFMediaType** type) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetOutputCurrentType(DWORD output_stream_index,
                                    IMFMediaType** type) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetInputStatus(DWORD input_stream_index, DWORD* flags) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetOutputStatus(DWORD* flags) override { return E_NOTIMPL; }
  STDMETHODIMP SetOutputBounds(LONGLONG lower_bound,
                               LONGLONG upper_bound) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP ProcessEvent(DWORD input_stream_id,
                            IMFMediaEvent* event) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP ProcessMessage(MFT_MESSAGE_TYPE message,
                              ULONG_PTR param) override {
    if (message == MFT_MESSAGE_COMMAND_DRAIN) {
      ++drain_count;
      return drain_hr;
    }
    if (message == MFT_MESSAGE_COMMAND_FLUSH) {
      ++flush_count;
      return flush_hr;
    }
    return S_OK;
  }
  STDMETHODIMP ProcessInput(DWORD input_stream_index,
                            IMFSample* sample,
                            DWORD flags) override {
    ++process_input_count;
    return process_input_hr;
  }
  STDMETHODIMP ProcessOutput(DWORD flags,
                             DWORD output_samples_count,
                             MFT_OUTPUT_DATA_BUFFER* output_samples,
                             DWORD* status) override {
    ++process_output_count;
    if (output_actions.empty()) {
      return MF_E_TRANSFORM_NEED_MORE_INPUT;
    }

    OutputAction action = output_actions.front();
    output_actions.pop_front();
    switch (action) {
      case OutputAction::kNeedMoreInput:
        return MF_E_TRANSFORM_NEED_MORE_INPUT;
      case OutputAction::kStreamChange:
        return MF_E_TRANSFORM_STREAM_CHANGE;
      case OutputAction::kError:
        return E_FAIL;
      case OutputAction::kOutputFrame: {
        if (output_samples_count < 1 || !output_samples ||
            !output_samples->pSample) {
          return E_INVALIDARG;
        }
        Microsoft::WRL::ComPtr<IMFMediaBuffer> buffer;
        HRESULT hr = output_samples->pSample->GetBufferByIndex(0, &buffer);
        if (FAILED(hr)) {
          return hr;
        }
        BYTE* data = nullptr;
        DWORD max_length = 0;
        hr = buffer->Lock(&data, &max_length, nullptr);
        if (FAILED(hr)) {
          return hr;
        }
        const DWORD output_bytes = kOutputFrames * kChannels * sizeof(float);
        if (output_bytes > max_length) {
          buffer->Unlock();
          return MF_E_BUFFERTOOSMALL;
        }
        // SAFETY: IMFMediaBuffer::Lock guarantees `data` points to at least
        // `max_length` bytes, and `output_bytes <= max_length`.
        std::ranges::fill(
            UNSAFE_BUFFERS(base::span<uint8_t>(data, output_bytes)), 0);
        hr = buffer->SetCurrentLength(output_bytes);
        buffer->Unlock();
        return hr;
      }
    }
  }

  int set_output_type_count = 0;
  int drain_count = 0;
  int flush_count = 0;
  int process_input_count = 0;
  int process_output_count = 0;

  HRESULT set_output_type_hr = S_OK;
  HRESULT drain_hr = S_OK;
  HRESULT flush_hr = S_OK;
  HRESULT process_input_hr = S_OK;

  base::circular_deque<OutputAction> output_actions;

 private:
  raw_ptr<bool> destroyed_flag_ = nullptr;
};

AudioDecoderConfig CreateXheAacConfig(
    base::span<const uint8_t> extra_data = kXheAacExtraData) {
  AudioDecoderConfig config(
      AudioCodec::kAAC, kSampleFormatF32, ChannelLayoutConfig::Stereo(),
      kSampleRate, std::vector<uint8_t>(extra_data.begin(), extra_data.end()),
      EncryptionScheme::kUnencrypted);
  config.set_profile(AudioCodecProfile::kXHE_AAC);
  return config;
}

// AAC config with kUnknown profile passes ConfigureOutput() float checks but
// fails CreateDecoder() via GetTypeInfo() (which only accepts kXHE_AAC).
AudioDecoderConfig CreateNonXheAacConfig() {
  return AudioDecoderConfig(
      AudioCodec::kAAC, kSampleFormatF32, ChannelLayoutConfig::Stereo(),
      kSampleRate,
      std::vector<uint8_t>(kXheAacExtraData.begin(), kXheAacExtraData.end()),
      EncryptionScheme::kUnencrypted);
}

scoped_refptr<DecoderBuffer> CreateTestBuffer(int timestamp_ms,
                                              base::span<const uint8_t> data) {
  auto buffer = DecoderBuffer::CopyFrom(data);
  buffer->set_timestamp(base::Milliseconds(timestamp_ms));
  buffer->set_duration(base::Milliseconds(20));
  return buffer;
}

scoped_refptr<DecoderBuffer> CreateTestBuffer(int timestamp_ms) {
  // Leading 0x00 has usacIndependencyFlag=0 and usacExtElementPresent=0 so it
  // represents a regular USAC access unit without an AudioPreRoll payload.
  static constexpr uint8_t kPayload[] = {0x00, 0xAD, 0xBE, 0xEF};
  return CreateTestBuffer(timestamp_ms, kPayload);
}

class MediaFoundationAudioDecoderTest : public testing::Test {
 protected:
  void SetUp() override {
    if (!InitializeMediaFoundation()) {
      GTEST_SKIP() << "Media Foundation is not available.";
    }
    decoder_ = MediaFoundationAudioDecoder::Create();
    ASSERT_TRUE(decoder_);
  }

  Microsoft::WRL::ComPtr<FakeAudioMFTransform> InstallFakeTransform(
      const AudioDecoderConfig& config = CreateXheAacConfig()) {
    transform_destroyed_ = false;
    auto transform =
        Microsoft::WRL::Make<FakeAudioMFTransform>(&transform_destroyed_);
    EXPECT_TRUE(decoder_->InitializeForTesting(
        config,
        base::BindRepeating(&MediaFoundationAudioDecoderTest::OnOutput,
                            base::Unretained(this)),
        transform));
    return transform;
  }

  DecoderStatus InitializeDecoder(const AudioDecoderConfig& config) {
    base::test::TestFuture<DecoderStatus> init_future;
    decoder_->Initialize(
        config, /*cdm_context=*/nullptr, init_future.GetCallback(),
        base::BindRepeating(&MediaFoundationAudioDecoderTest::OnOutput,
                            base::Unretained(this)),
        base::DoNothing());
    return init_future.Take();
  }

  DecoderStatus DecodeBuffer(scoped_refptr<DecoderBuffer> buffer) {
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder_->Decode(std::move(buffer), decode_future.GetCallback());
    return decode_future.Take();
  }

  void ResetDecoder() {
    base::test::TestFuture<void> reset_future;
    decoder_->Reset(reset_future.GetCallback());
    EXPECT_TRUE(reset_future.Wait());
  }

  void OnOutput(scoped_refptr<AudioBuffer> buffer) {
    decoded_outputs_.push_back(std::move(buffer));
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  base::win::ScopedCOMInitializer com_initializer_;
  // Declared before `decoder_` so it outlives any installed fake transform.
  bool transform_destroyed_ = false;
  std::unique_ptr<MediaFoundationAudioDecoder> decoder_;
  std::vector<scoped_refptr<AudioBuffer>> decoded_outputs_;
};

TEST_F(MediaFoundationAudioDecoderTest, DecodeAfterEOSDoesNotTouchMFT) {
  auto mft = InstallFakeTransform();

  EXPECT_TRUE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
  EXPECT_EQ(mft->process_input_count, 1);

  EXPECT_TRUE(DecodeBuffer(DecoderBuffer::CreateEOSBuffer()).is_ok());
  EXPECT_EQ(mft->drain_count, 1);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  // Releasing our reference should destroy the MFT because the decoder
  // released it upon entering kDecodeFinished.
  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);

  // Subsequent Decode() calls after EOS must be no-ops.
  EXPECT_TRUE(DecodeBuffer(CreateTestBuffer(20)).is_ok());
  EXPECT_FALSE(decoder_->has_decoder_for_testing());
}

TEST_F(MediaFoundationAudioDecoderTest,
       DoubleStreamChangeFailsAndTransitionsToError) {
  auto mft = InstallFakeTransform();

  mft->output_actions.push_back(
      FakeAudioMFTransform::OutputAction::kStreamChange);
  mft->output_actions.push_back(
      FakeAudioMFTransform::OutputAction::kStreamChange);

  // A second consecutive MF_E_TRANSFORM_STREAM_CHANGE must fail rather than
  // returning kOk with a stale stream-change state.
  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
  EXPECT_EQ(mft->process_input_count, 1);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  // The failed MFT must have been released and subsequent Decode() calls must
  // return an error without touching any MFT.
  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);
  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(20)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest,
       SingleStreamChangeReconfiguresAndPumpsAllOutputs) {
  auto mft = InstallFakeTransform();
  EXPECT_EQ(mft->set_output_type_count, 1);

  mft->output_actions.push_back(
      FakeAudioMFTransform::OutputAction::kStreamChange);
  mft->output_actions.push_back(
      FakeAudioMFTransform::OutputAction::kOutputFrame);
  mft->output_actions.push_back(
      FakeAudioMFTransform::OutputAction::kOutputFrame);
  mft->output_actions.push_back(
      FakeAudioMFTransform::OutputAction::kNeedMoreInput);

  EXPECT_TRUE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
  EXPECT_EQ(mft->set_output_type_count, 2);
  EXPECT_EQ(decoded_outputs_.size(), 2u);
  EXPECT_TRUE(decoder_->has_decoder_for_testing());
}

TEST_F(MediaFoundationAudioDecoderTest, DecodeErrorTransitionsToError) {
  auto mft = InstallFakeTransform();
  mft->process_input_hr = E_FAIL;

  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
  EXPECT_EQ(mft->process_input_count, 1);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);

  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(20)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest, ProcessOutputErrorTransitionsToError) {
  auto mft = InstallFakeTransform();
  mft->output_actions.push_back(FakeAudioMFTransform::OutputAction::kError);

  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
  EXPECT_EQ(mft->process_output_count, 1);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);

  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(20)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest,
       StreamChangeConfigureOutputFailureTransitionsToError) {
  auto mft = InstallFakeTransform();
  EXPECT_EQ(mft->set_output_type_count, 1);

  mft->set_output_type_hr = E_FAIL;
  mft->output_actions.push_back(
      FakeAudioMFTransform::OutputAction::kStreamChange);

  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
  EXPECT_EQ(mft->set_output_type_count, 2);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);

  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(20)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest, DrainErrorTransitionsToError) {
  auto mft = InstallFakeTransform();
  mft->drain_hr = E_FAIL;

  EXPECT_FALSE(DecodeBuffer(DecoderBuffer::CreateEOSBuffer()).is_ok());
  EXPECT_EQ(mft->drain_count, 1);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);

  // Subsequent Decode() must fail (kError), not return kOk (kDecodeFinished).
  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest,
       DrainPumpOutputErrorTransitionsToError) {
  auto mft = InstallFakeTransform();
  mft->output_actions.push_back(FakeAudioMFTransform::OutputAction::kError);

  EXPECT_FALSE(DecodeBuffer(DecoderBuffer::CreateEOSBuffer()).is_ok());
  EXPECT_EQ(mft->drain_count, 1);
  EXPECT_EQ(mft->process_output_count, 1);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);

  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest,
       ResetInNormalStateFlushesWithoutRecreating) {
  auto mft = InstallFakeTransform();

  ResetDecoder();
  EXPECT_EQ(mft->flush_count, 1);
  EXPECT_TRUE(decoder_->has_decoder_for_testing());

  EXPECT_TRUE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
  EXPECT_EQ(mft->process_input_count, 1);

  // Dropping our reference should not destroy the MFT because the decoder
  // retained the same instance across the flush.
  mft.Reset();
  EXPECT_FALSE(transform_destroyed_);
}

TEST_F(MediaFoundationAudioDecoderTest, ResetWhenFlushFailsDropsOldMFT) {
  auto mft = InstallFakeTransform(CreateNonXheAacConfig());
  mft->flush_hr = E_FAIL;

  ResetDecoder();
  EXPECT_EQ(mft->flush_count, 1);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);
  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest,
       ResetRecreationFailureTransitionsToError) {
  auto mft = InstallFakeTransform(CreateNonXheAacConfig());
  EXPECT_TRUE(DecodeBuffer(DecoderBuffer::CreateEOSBuffer()).is_ok());
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  // CreateDecoder() fails for non-xHE-AAC, leaving the decoder in kError
  // rather than crashing on subsequent Decode() calls.
  ResetDecoder();
  EXPECT_FALSE(decoder_->has_decoder_for_testing());
  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(0)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest, ResetAfterEOSRecreatesRealMFT) {
  if (!InitializeDecoder(CreateXheAacConfig()).is_ok()) {
    GTEST_SKIP() << "System xHE-AAC MFT is not available.";
  }

  ASSERT_TRUE(decoder_->has_decoder_for_testing());

  EXPECT_TRUE(DecodeBuffer(DecoderBuffer::CreateEOSBuffer()).is_ok());
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  ResetDecoder();
  EXPECT_TRUE(decoder_->has_decoder_for_testing());
}

TEST_F(MediaFoundationAudioDecoderTest, ResetAfterErrorRecreatesRealMFT) {
  if (!InitializeDecoder(CreateXheAacConfig()).is_ok()) {
    GTEST_SKIP() << "System xHE-AAC MFT is not available.";
  }

  ASSERT_TRUE(decoder_->has_decoder_for_testing());
  auto bad_buffer = base::MakeRefCounted<DecoderBuffer>(0);
  bad_buffer->set_timestamp(kNoTimestamp);
  EXPECT_FALSE(DecodeBuffer(std::move(bad_buffer)).is_ok());
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  ResetDecoder();
  EXPECT_TRUE(decoder_->has_decoder_for_testing());
}

TEST_F(MediaFoundationAudioDecoderTest, RejectsInvalidUsacExtraData) {
  const std::array<base::span<const uint8_t>, 4> invalid_configs = {
      base::span<const uint8_t>(),
      kAacLcAsc,
      kPreRollAtIndex1Asc,
      kInvalidUniDrcAsc,
  };

  for (const auto& extra_data : invalid_configs) {
    transform_destroyed_ = false;
    auto mft =
        Microsoft::WRL::Make<FakeAudioMFTransform>(&transform_destroyed_);
    EXPECT_FALSE(decoder_->InitializeForTesting(CreateXheAacConfig(extra_data),
                                                base::DoNothing(), mft));
    EXPECT_EQ(mft->set_output_type_count, 0);
    EXPECT_FALSE(decoder_->has_decoder_for_testing());
    mft.Reset();
    EXPECT_TRUE(transform_destroyed_);

    EXPECT_EQ(InitializeDecoder(CreateXheAacConfig(extra_data)),
              DecoderStatus::Codes::kUnsupportedCodec);
    EXPECT_FALSE(decoder_->has_decoder_for_testing());
  }
}

TEST_F(MediaFoundationAudioDecoderTest, RejectsMalformedInBandAudioPreRoll) {
  auto mft = InstallFakeTransform();

  EXPECT_EQ(DecodeBuffer(CreateTestBuffer(0, kBadPreRollAu)),
            DecoderStatus::Codes::kPlatformDecodeFailure);
  EXPECT_EQ(mft->process_input_count, 0);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());

  mft.Reset();
  EXPECT_TRUE(transform_destroyed_);

  // Subsequent Decode() must fail in kError without touching any MFT.
  EXPECT_FALSE(DecodeBuffer(CreateTestBuffer(20)).is_ok());
}

TEST_F(MediaFoundationAudioDecoderTest, RejectsInvalidInBandConfigSwitches) {
  const std::array<base::span<const uint8_t>, 3> invalid_switches = {
      kInBandMono48kHzSwitchAu,
      kInBandRate44kHzSwitchAu,
      kInBandInvalidUniDrcSwitchAu,
  };

  for (const auto& access_unit : invalid_switches) {
    auto mft = InstallFakeTransform();
    EXPECT_EQ(DecodeBuffer(CreateTestBuffer(0, access_unit)),
              DecoderStatus::Codes::kPlatformDecodeFailure);
    EXPECT_EQ(mft->process_input_count, 0);
    EXPECT_FALSE(decoder_->has_decoder_for_testing());
    mft.Reset();
    EXPECT_TRUE(transform_destroyed_);
  }
}

TEST_F(MediaFoundationAudioDecoderTest, AcceptsValidInBandConfigSwitch) {
  auto mft = InstallFakeTransform();

  // Valid 48kHz stereo in-band switch passes through without recreating MFT.
  EXPECT_TRUE(
      DecodeBuffer(CreateTestBuffer(0, kInBandValid48kHzSwitchAu)).is_ok());
  EXPECT_EQ(mft->process_input_count, 1);
  EXPECT_TRUE(decoder_->has_decoder_for_testing());

  // Repeating the same config hits the unchanged fast path.
  EXPECT_TRUE(
      DecodeBuffer(CreateTestBuffer(20, kInBandValid48kHzSwitchAu)).is_ok());
  EXPECT_EQ(mft->process_input_count, 2);

  // Reset flushes in place and keeps USAC validation active.
  ResetDecoder();
  EXPECT_EQ(mft->flush_count, 1);
  EXPECT_TRUE(DecodeBuffer(CreateTestBuffer(40)).is_ok());
  EXPECT_EQ(mft->process_input_count, 3);

  // Subsequent invalid in-band switch is still rejected before ProcessInput().
  EXPECT_EQ(DecodeBuffer(CreateTestBuffer(60, kInBandInvalidUniDrcSwitchAu)),
            DecoderStatus::Codes::kPlatformDecodeFailure);
  EXPECT_EQ(mft->process_input_count, 3);
  EXPECT_FALSE(decoder_->has_decoder_for_testing());
}

TEST_F(MediaFoundationAudioDecoderTest, KillSwitchDisablesUsacValidation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kExtendedAudioBitstreamValidation);

  auto mft = InstallFakeTransform(CreateXheAacConfig(kInvalidUniDrcAsc));
  EXPECT_EQ(mft->set_output_type_count, 1);
  EXPECT_TRUE(decoder_->has_decoder_for_testing());

  EXPECT_TRUE(DecodeBuffer(CreateTestBuffer(0, kBadPreRollAu)).is_ok());
  EXPECT_EQ(mft->process_input_count, 1);
}

}  // namespace
}  // namespace media
